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

#define RUN_SECONDS      120
#define LOOP_SLEEP_SECS  3
#define SAMPLES          32
#define VARIATION_SEED   0x86e5f6039622ULL
#define IO_TIMEOUT_SECS  2
#define CONNECT_SECS     2
#define ROTATE_LIMIT     4096L

#define LOG_PATH       "/tmp/iot_telemetry.log"
#define READINGS_PATH  "/tmp/iot_readings.txt"
#define STATE_PATH     "/tmp/iot_state.dat"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

static uint64_t rng_state = VARIATION_SEED;

static uint64_t rng_next(void) {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static uint32_t crc32_update(uint32_t crc, const unsigned char *buf, size_t len) {
    size_t i;
    int k;
    for (i = 0; i < len; i++) {
        crc ^= buf[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
    }
    return crc;
}

static uint32_t crc32_buf(const unsigned char *buf, size_t len) {
    return crc32_update(0xFFFFFFFFu, buf, len) ^ 0xFFFFFFFFu;
}

static int sample_temperature(void) {
    /* tenths of degrees Celsius, 15.0 .. 35.0 */
    return 150 + (int)(rng_next() % 201);
}

static void compute_stats(const int *v, size_t n, double *mean, double *var) {
    double sum = 0.0, sq = 0.0;
    size_t i;
    for (i = 0; i < n; i++) {
        sum += v[i];
        sq += (double)v[i] * (double)v[i];
    }
    *mean = sum / (double)n;
    *var = sq / (double)n - (*mean) * (*mean);
}

static void append_text(const char *path, const char *s) {
    FILE *f = fopen(path, "a");
    if (!f) return;
    fputs(s, f);
    fclose(f);
}

static void append_readings(const int *v, size_t n) {
    FILE *f = fopen(READINGS_PATH, "a");
    size_t i;
    if (!f) return;
    for (i = 0; i < n; i++)
        fprintf(f, "%d\n", v[i]);
    fclose(f);
}

static uint32_t readback_readings(long *count, long *sum) {
    FILE *f = fopen(READINGS_PATH, "r");
    char line[64];
    uint32_t crc = 0xFFFFFFFFu;

    *count = 0;
    *sum = 0;
    if (!f) return 0;

    while (fgets(line, sizeof line, f)) {
        char *end = NULL;
        long v;
        crc = crc32_update(crc, (const unsigned char *)line, strlen(line));
        v = strtol(line, &end, 10);
        if (end != line) {
            *sum += v;
            (*count)++;
        }
    }
    fclose(f);
    return crc ^ 0xFFFFFFFFu;
}

static void maybe_rotate(const char *path) {
    struct stat st;
    char old[256];

    if (stat(path, &st) != 0 || st.st_size < ROTATE_LIMIT)
        return;
    snprintf(old, sizeof old, "%s.1", path);
    unlink(old);
    rename(path, old);
}

static void load_state(unsigned *iter) {
    FILE *f = fopen(STATE_PATH, "r");
    unsigned it = 0, crc = 0;
    if (!f) return;
    if (fscanf(f, "iter=%u crc=%x", &it, &crc) == 2)
        *iter = it;
    fclose(f);
}

static void save_state(unsigned iter, uint32_t crc) {
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) return;
    fprintf(f, "iter=%u crc=%08x\n", iter, (unsigned)crc);
    fclose(f);
}

/* ---- networking ---- */

static void set_timeouts(int fd) {
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SECS;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs) {
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t el = sizeof err;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return rc == 0 ? 0 : -1;
}

static int open_tcp(const struct sockaddr *sa, socklen_t len) {
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    set_timeouts(fd);
    if (connect_timeout(fd, sa, len, CONNECT_SECS) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static int open_tcp_ip(const char *ip, uint16_t port) {
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;
    return open_tcp((struct sockaddr *)&sa, sizeof sa);
}

static void send_udp(const char *ip, uint16_t port, const char *payload) {
    struct sockaddr_in sa;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;
    set_timeouts(fd);
    sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static void http_get(int fd, const char *host) {
    char req[256];
    char resp[256];
    int n = snprintf(req, sizeof req,
                     "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
                     "Connection: close\r\n\r\n", host);
    if (n <= 0 || (size_t)n >= sizeof req)
        return;
    if (send(fd, req, (size_t)n, 0) < 0)
        return;
    (void)recv(fd, resp, sizeof resp, 0);
}

static void http_get_ip(const char *ip) {
    int fd = open_tcp_ip(ip, 80);
    if (fd < 0) return;
    http_get(fd, ip);
    close(fd);
}

static void tcp_probe(const char *ip, uint16_t port) {
    int fd = open_tcp_ip(ip, port);
    if (fd >= 0)
        close(fd);
}

static void fetch_host(const char *host) {
    struct addrinfo hints, *res = NULL, *p;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return;

    for (p = res; p; p = p->ai_next) {
        int fd = open_tcp(p->ai_addr, p->ai_addrlen);
        if (fd >= 0) {
            http_get(fd, host);
            close(fd);
            break;
        }
    }
    freeaddrinfo(res);
}

static void network_round(const char *payload) {
    size_t i;

    for (i = 0; i < N_INTERNAL; i++) {
        send_udp(internal_hosts[i], 9999, payload);
        tcp_probe(internal_hosts[i], 8080);
        http_get_ip(internal_hosts[i]);
    }
    for (i = 0; i < N_EXTERNAL; i++)
        fetch_host(external_hosts[i]);
}

/* ---- main ---- */

int main(void) {
    time_t start = time(NULL);
    unsigned iter = 0;

    load_state(&iter);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        int samples[SAMPLES];
        char payload[256];
        double mean, var;
        long count, sum;
        uint32_t sample_crc, file_crc;
        size_t i;

        iter++;

        for (i = 0; i < SAMPLES; i++)
            samples[i] = sample_temperature();

        compute_stats(samples, SAMPLES, &mean, &var);
        sample_crc = crc32_buf((const unsigned char *)samples, sizeof samples);

        append_readings(samples, SAMPLES);
        file_crc = readback_readings(&count, &sum);

        snprintf(payload, sizeof payload,
                 "iter=%u mean=%.2f var=%.2f n=%ld sum=%ld scrc=%08x fcrc=%08x\n",
                 iter, mean / 10.0, var / 100.0, count, sum,
                 (unsigned)sample_crc, (unsigned)file_crc);

        append_text(LOG_PATH, payload);

        maybe_rotate(READINGS_PATH);
        maybe_rotate(LOG_PATH);
        if (iter % 10 == 0) {
            unlink(READINGS_PATH ".1");
            unlink(LOG_PATH ".1");
        }

        network_round(payload);

        save_state(iter, file_crc);
        sleep(LOOP_SLEEP_SECS);
    }

    return 0;
}
