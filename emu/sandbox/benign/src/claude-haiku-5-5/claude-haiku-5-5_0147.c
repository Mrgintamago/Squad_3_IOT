#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS     120
#define LOOP_SLEEP_SEC  5
#define NET_TIMEOUT_SEC 2
#define SAMPLES         64
#define LOG_MAX_BYTES   4096
#define LOG_PATH        "/tmp/sensor_node.log"
#define STATE_PATH      "/tmp/sensor_node.state"
#define BUILD_SEED      "4b421436accd"

static const char *const internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *const external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    double mean, var, min, max;
} stats_t;

/* xorshift32 PRNG for simulated sensor readings */
static uint32_t prng_next(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *s = x;
}

/* bitwise CRC-32 (IEEE polynomial) */
static uint32_t crc32_buf(const unsigned char *buf, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
    }
    return ~crc;
}

static stats_t compute_stats(const double *v, size_t n) {
    stats_t s;
    double sum = 0.0, acc = 0.0;
    s.min = s.max = v[0];
    for (size_t i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < s.min) s.min = v[i];
        if (v[i] > s.max) s.max = v[i];
    }
    s.mean = sum / (double)n;
    for (size_t i = 0; i < n; i++) {
        double d = v[i] - s.mean;
        acc += d * d;
    }
    s.var = acc / (double)n;
    return s;
}

static void set_socket_timeouts(int fd) {
    struct timeval tv = { NET_TIMEOUT_SEC, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* non-blocking connect bounded by NET_TIMEOUT_SEC; returns fd or -1 */
static int tcp_connect_timeout(const char *ip, unsigned short port) {
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &addr.sin_addr) != 1)
        return -1;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, (struct sockaddr *)&addr, sizeof addr);
    if (rc != 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { NET_TIMEOUT_SEC, 0 };
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t elen = sizeof err;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) != 0 || err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    set_socket_timeouts(fd);
    return fd;
}

static void udp_telemetry(const char *ip, unsigned short port, const char *payload) {
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &addr.sin_addr) != 1)
        return;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    set_socket_timeouts(fd);
    (void)sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&addr, sizeof addr);
    close(fd);
}

/* returns 0 if an HTTP response line was received, -1 otherwise */
static int http_get(const char *ip, const char *host, const char *path) {
    int fd = tcp_connect_timeout(ip, 80);
    if (fd < 0)
        return -1;

    char req[512];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: sensor-node/1.0\r\nConnection: close\r\n\r\n",
                     path, host);
    if (n < 0 || (size_t)n >= sizeof req) {
        close(fd);
        return -1;
    }
    if (send(fd, req, (size_t)n, 0) < 0) {
        close(fd);
        return -1;
    }

    char resp[256];
    ssize_t got = recv(fd, resp, sizeof resp - 1, 0);
    close(fd);
    if (got <= 0)
        return -1;
    resp[got] = '\0';
    return strncmp(resp, "HTTP/", 5) == 0 ? 0 : -1;
}

static int dns_resolve(const char *host, char *out, size_t outlen) {
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return -1;
    struct sockaddr_in *sin = (struct sockaddr_in *)res->ai_addr;
    const char *p = inet_ntop(AF_INET, &sin->sin_addr, out, (socklen_t)outlen);
    freeaddrinfo(res);
    return p ? 0 : -1;
}

static void rotate_log_if_needed(void) {
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_MAX_BYTES)
        rename(LOG_PATH, LOG_PATH ".1");
}

static void log_line(const char *line) {
    rotate_log_if_needed();
    int fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0)
        return;
    (void)write(fd, line, strlen(line));
    close(fd);
}

static void state_write(unsigned iter, uint32_t crc) {
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iter=%u last_crc=%08lx\n", iter, (unsigned long)crc);
    fclose(f);
}

static long state_read_crc(uint32_t *crc_out) {
    FILE *f = fopen(STATE_PATH, "rb");
    if (!f)
        return -1;
    unsigned char buf[256];
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    *crc_out = crc32_buf(buf, n);
    return (long)n;
}

int main(void) {
    uint32_t rng = (uint32_t)strtoull(BUILD_SEED, NULL, 16) ^ 0x9E3779B9u;
    if (rng == 0)
        rng = 1;

    time_t start = time(NULL);
    unsigned iter = 0;

    for (;;) {
        if (time(NULL) - start >= RUN_SECONDS)
            break;
        iter++;

        /* simulated sensor readings and their statistics */
        double samples[SAMPLES];
        for (size_t i = 0; i < SAMPLES; i++)
            samples[i] = 21.5 + ((double)(prng_next(&rng) % 1000u) / 100.0 - 5.0);

        stats_t st = compute_stats(samples, SAMPLES);
        uint32_t crc = crc32_buf((const unsigned char *)samples, sizeof samples);

        char line[256];
        snprintf(line, sizeof line,
                 "iter=%u mean=%.3f var=%.3f min=%.3f max=%.3f crc=%08lx\n",
                 iter, st.mean, st.var, st.min, st.max, (unsigned long)crc);
        log_line(line);
        state_write(iter, crc);

        /* internal endpoints: UDP telemetry, TCP probe, HTTP GET */
        for (size_t i = 0; i < N_INTERNAL; i++) {
            char payload[128];
            snprintf(payload, sizeof payload,
                     "telemetry node=sensor-a iter=%u crc=%08lx",
                     iter, (unsigned long)crc);
            udp_telemetry(internal_hosts[i], 9000, payload);

            int fd = tcp_connect_timeout(internal_hosts[i], 80);
            if (fd >= 0)
                close(fd);

            int rc = http_get(internal_hosts[i], internal_hosts[i], "/status");
            snprintf(line, sizeof line, "internal ip=%s http=%s\n",
                     internal_hosts[i], rc == 0 ? "ok" : "fail");
            log_line(line);
        }

        /* external endpoints: DNS lookup, then HTTP GET on port 80 */
        for (size_t i = 0; i < N_EXTERNAL; i++) {
            char ip[INET_ADDRSTRLEN];
            if (dns_resolve(external_hosts[i], ip, sizeof ip) == 0) {
                int rc = http_get(ip, external_hosts[i], "/");
                snprintf(line, sizeof line, "external host=%s ip=%s http=%s\n",
                         external_hosts[i], ip, rc == 0 ? "ok" : "fail");
            } else {
                snprintf(line, sizeof line, "external host=%s dns=fail\n",
                         external_hosts[i]);
            }
            log_line(line);
        }

        /* periodic read-back and cleanup of the rotated log */
        if (iter % 10 == 0) {
            uint32_t back = 0;
            long n = state_read_crc(&back);
            snprintf(line, sizeof line, "readback iter=%u bytes=%ld crc=%08lx\n",
                     iter, n < 0 ? 0L : n, (unsigned long)back);
            log_line(line);
            unlink(LOG_PATH ".1");
        }

        time_t elapsed = time(NULL) - start;
        if (elapsed >= RUN_SECONDS)
            break;
        unsigned left = (unsigned)(RUN_SECONDS - elapsed);
        sleep(left < LOOP_SLEEP_SEC ? left : LOOP_SLEEP_SEC);
    }

    return 0;
}
