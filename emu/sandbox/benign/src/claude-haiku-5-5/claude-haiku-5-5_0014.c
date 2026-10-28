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

#define RUN_SECONDS       120
#define IO_TIMEOUT_SEC    2
#define CONNECT_TIMEOUT   2
#define COAP_PORT         5683
#define TELEMETRY_PORT    9000
#define STATUS_PORT       "8080"
#define LOG_PATH          "/tmp/gw_readings.log"
#define LOG_ROTATED       "/tmp/gw_readings.log.1"
#define STATE_PATH        "/tmp/gw_state.dat"
#define LOG_ROTATE_BYTES  4096
#define RESP_BUF          512
#define N_SAMPLES         16

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

/* Seeded from the variation seed so runs differ only in data, not structure. */
static uint32_t rng_state = 0x3875B996u;

static uint32_t rng_next(void)
{
    rng_state = rng_state * 1103515245u + 12345u;
    return (rng_state >> 16) & 0x7fffu;
}

/* CRC-16/CCITT-FALSE over a buffer. */
static uint16_t crc16_ccitt(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFFu;
    size_t i;
    int b;

    for (i = 0; i < len; i++) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (b = 0; b < 8; b++) {
            if (crc & 0x8000u)
                crc = (uint16_t)((crc << 1) ^ 0x1021u);
            else
                crc = (uint16_t)(crc << 1);
        }
    }
    return crc;
}

/* Mean and variance of a sample set. */
static void stats(const double *v, size_t n, double *mean, double *var)
{
    double sum = 0.0, sq = 0.0;
    size_t i;

    for (i = 0; i < n; i++) {
        sum += v[i];
        sq += v[i] * v[i];
    }
    *mean = sum / (double)n;
    *var = sq / (double)n - (*mean) * (*mean);
    if (*var < 0.0)
        *var = 0.0;
}

static double sample_sensor(void)
{
    return 20.0 + (double)(rng_next() % 1000u) / 100.0;
}

/* Non-blocking connect with a bounded wait. Returns a blocking socket or -1. */
static int connect_timeout(const char *host, const char *port, int timeout_sec)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai != NULL && fd < 0; ai = ai->ai_next) {
        int s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        int flags;
        int rc;

        if (s < 0)
            continue;

        flags = fcntl(s, F_GETFL, 0);
        fcntl(s, F_SETFL, flags | O_NONBLOCK);

        rc = connect(s, ai->ai_addr, ai->ai_addrlen);
        if (rc < 0 && errno == EINPROGRESS) {
            fd_set wfds;
            struct timeval wait = { timeout_sec, 0 };
            int err = 0;
            socklen_t errlen = sizeof err;

            FD_ZERO(&wfds);
            FD_SET(s, &wfds);
            if (select(s + 1, NULL, &wfds, NULL, &wait) == 1 &&
                getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &errlen) == 0 &&
                err == 0)
                rc = 0;
        }

        if (rc == 0) {
            struct timeval io = { IO_TIMEOUT_SEC, 0 };

            fcntl(s, F_SETFL, flags);
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
            setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
            fd = s;
        } else {
            close(s);
        }
    }

    freeaddrinfo(res);
    return fd;
}

/* Builds a minimal CoAP GET for the "status" resource. */
static size_t build_coap_get(uint8_t *out, uint16_t mid)
{
    static const char path[] = "status";
    size_t n = 0;

    out[n++] = 0x40;                          /* ver=1, CON, token length 0 */
    out[n++] = 0x01;                          /* code 0.01 (GET) */
    out[n++] = (uint8_t)(mid >> 8);
    out[n++] = (uint8_t)(mid & 0xffu);
    out[n++] = (uint8_t)(0xB0u | strlen(path)); /* option 11 (Uri-Path) */
    memcpy(out + n, path, strlen(path));
    n += strlen(path);

    return n;
}

static void udp_send(const char *ip, int port, const uint8_t *buf, size_t len)
{
    struct sockaddr_in sa;
    struct timeval io = { IO_TIMEOUT_SEC, 0 };
    int s = socket(AF_INET, SOCK_DGRAM, 0);

    if (s < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);

    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
        sendto(s, buf, len, 0, (struct sockaddr *)&sa, sizeof sa);
    }
    close(s);
}

static void poll_children(void)
{
    uint8_t pkt[32];
    size_t n;
    size_t i;
    uint16_t mid = (uint16_t)rng_next();

    for (i = 0; i < N_INTERNAL; i++) {
        n = build_coap_get(pkt, mid++);
        udp_send(internal_hosts[i], COAP_PORT, pkt, n);
    }
}

static void send_telemetry(unsigned iter)
{
    char msg[96];
    int n = snprintf(msg, sizeof msg, "GW telemetry iter=%u seq=%u\n",
                     iter, (unsigned)rng_next());

    if (n > 0)
        udp_send("192.168.1.1", TELEMETRY_PORT, (const uint8_t *)msg, (size_t)n);
}

static void tcp_probe(const char *ip)
{
    int fd = connect_timeout(ip, STATUS_PORT, CONNECT_TIMEOUT);

    if (fd >= 0)
        close(fd);
}

/* Returns the HTTP status code, or -1 on any failure. */
static int http_get(const char *host, const char *path)
{
    char req[256];
    char resp[RESP_BUF];
    int code = -1;
    int n;
    int fd = connect_timeout(host, "80", CONNECT_TIMEOUT);

    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: gw-poll/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);

    if (n > 0 && send(fd, req, (size_t)n, 0) == n) {
        ssize_t r = recv(fd, resp, sizeof resp - 1, 0);

        if (r > 0) {
            resp[r] = '\0';
            if (sscanf(resp, "HTTP/%*d.%*d %d", &code) != 1)
                code = -1;
        }
    }

    close(fd);
    return code;
}

static void poll_internal_http(void)
{
    size_t i;

    for (i = 0; i < N_INTERNAL; i++) {
        tcp_probe(internal_hosts[i]);
        http_get(internal_hosts[i], "/status");
    }
}

static int poll_external(void)
{
    size_t i;
    int ok = 0;

    for (i = 0; i < N_EXTERNAL; i++) {
        if (http_get(external_hosts[i], "/") >= 0)
            ok++;
    }
    return ok;
}

static void rotate_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_ROTATED);
        rename(LOG_PATH, LOG_ROTATED);
    }
}

static void append_reading(unsigned iter, double mean, double var, uint16_t crc)
{
    FILE *f = fopen(LOG_PATH, "a");

    if (!f)
        return;
    fprintf(f, "%u,%.2f,%.4f,%04x\n", iter, mean, var, crc);
    fclose(f);
}

/* Writes the state file, then reads it back to confirm it persisted. */
static unsigned save_and_reload_state(unsigned iter, uint16_t crc)
{
    unsigned saved = 0;
    FILE *f = fopen(STATE_PATH, "w");

    if (f) {
        fprintf(f, "iter=%u\ncrc=%04x\n", iter, (unsigned)crc);
        fclose(f);
    }

    f = fopen(STATE_PATH, "r");
    if (f) {
        if (fscanf(f, "iter=%u", &saved) != 1)
            saved = 0;
        fclose(f);
    }
    return saved;
}

static double read_log_mean(void)
{
    FILE *f = fopen(LOG_PATH, "r");
    char line[128];
    double sum = 0.0;
    unsigned cnt = 0;
    unsigned it;
    double v;

    if (!f)
        return 0.0;

    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "%u,%lf", &it, &v) == 2) {
            sum += v;
            cnt++;
        }
    }
    fclose(f);

    return cnt ? sum / (double)cnt : 0.0;
}

int main(void)
{
    time_t start = time(NULL);
    unsigned iter = 0;
    double window[N_SAMPLES];
    size_t i;

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        double mean, var, log_mean;
        uint16_t crc;
        unsigned saved;
        int ext_ok;
        double left;

        iter++;

        poll_children();
        send_telemetry(iter);
        poll_internal_http();
        ext_ok = poll_external();

        /* CPU work: sample, checksum, statistics. */
        for (i = 0; i < N_SAMPLES; i++)
            window[i] = sample_sensor();

        crc = crc16_ccitt((const uint8_t *)window, sizeof window);
        stats(window, N_SAMPLES, &mean, &var);

        /* Disk work: append, rotate, persist state, read back. */
        rotate_if_needed();
        append_reading(iter, mean, var, crc);
        saved = save_and_reload_state(iter, crc);
        log_mean = read_log_mean();

        printf("iter %u mean %.2f var %.4f crc %04x state %u log_mean %.2f ext_ok %d\n",
               iter, mean, var, (unsigned)crc, saved, log_mean, ext_ok);
        fflush(stdout);

        left = RUN_SECONDS - difftime(time(NULL), start);
        if (left < 1.0)
            break;
        sleep(left < 5.0 ? (unsigned)left : 5u);
    }

    return 0;
}
