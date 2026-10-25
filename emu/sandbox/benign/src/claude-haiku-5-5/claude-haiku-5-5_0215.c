/*
 * iot_latency_monitor.c - periodic network latency sampler for an OpenWrt device.
 *
 * Build with the OpenWrt toolchain (musl):
 *   $(TARGET_CC) -std=c99 -Wall -Os -o iot_latency_monitor iot_latency_monitor.c
 */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define DEVICE_SEED        0x762d79f63a4cULL
#define RUN_SECONDS        120
#define ITER_SLEEP_SEC     5
#define CONNECT_TIMEOUT_MS 1500
#define IO_TIMEOUT_MS      2000
#define UDP_PORT           9999
#define HTTP_PORT          80
#define RESP_BUF           2048
#define LOG_MAX_BYTES      4096
#define ROTATE_EVERY       5

#define LOG_PATH      "/tmp/iot_latency.log"
#define LOG_ROT_PATH  "/tmp/iot_latency.log.1"
#define READINGS_PATH "/tmp/iot_readings.csv"
#define STATE_PATH    "/tmp/iot_latency.state"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

enum { S_TCP, S_HTTP_INT, S_DNS, S_HTTP_EXT, S_COUNT };
static const char *stat_names[S_COUNT] = { "tcp_connect", "http_internal", "dns", "http_external" };

typedef struct {
    long count;
    double min_ms, max_ms, sum_ms, sumsq_ms;
} stats_t;

static stats_t stats[S_COUNT];

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static void stats_add(stats_t *s, double v)
{
    if (s->count == 0 || v < s->min_ms) s->min_ms = v;
    if (s->count == 0 || v > s->max_ms) s->max_ms = v;
    s->sum_ms += v;
    s->sumsq_ms += v * v;
    s->count++;
}

static double stat_mean(const stats_t *s)
{
    return s->count ? s->sum_ms / s->count : 0.0;
}

static double stat_var(const stats_t *s)
{
    if (s->count < 2) return 0.0;
    double m = stat_mean(s);
    double v = s->sumsq_ms / s->count - m * m;
    return v > 0.0 ? v : 0.0;
}

/* Adler-32 checksum used as simple CPU work over received data. */
static uint32_t adler32(const unsigned char *data, size_t len)
{
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < len; i++) {
        a = (a + data[i]) % 65521;
        b = (b + a) % 65521;
    }
    return (b << 16) | a;
}

/* Non-blocking connect bounded by timeout_ms. Returns fd or -1. */
static int tcp_connect_timeout(int family, const struct sockaddr *sa, socklen_t salen, int timeout_ms)
{
    int fd = socket(family, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    int fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);

    if (connect(fd, sa, salen) < 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        struct pollfd p = { fd, POLLOUT, 0 };
        if (poll(&p, 1, timeout_ms) <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t el = sizeof(err);
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) {
            close(fd);
            return -1;
        }
    }
    return fd;
}

static int send_all(int fd, const char *buf, size_t len, int timeout_ms)
{
    size_t off = 0;
    while (off < len) {
        struct pollfd p = { fd, POLLOUT, 0 };
        if (poll(&p, 1, timeout_ms) <= 0) return -1;
        ssize_t n = send(fd, buf + off, len - off, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EAGAIN || errno == EINTR) continue;
            return -1;
        }
        off += (size_t)n;
    }
    return 0;
}

/*
 * Simple HTTP/1.0 GET. Returns the HTTP status code, or -1 on failure.
 * *lat receives the time from connect start to first response byte.
 */
static int http_get(const struct sockaddr *sa, socklen_t salen, int family,
                    const char *host, const char *path,
                    double *lat, size_t *bytes, uint32_t *csum)
{
    double t0 = now_ms();
    int fd = tcp_connect_timeout(family, sa, salen, CONNECT_TIMEOUT_MS);
    if (fd < 0) return -1;

    char req[512];
    int rl = snprintf(req, sizeof req,
                      "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-latency/1.0\r\n"
                      "Connection: close\r\n\r\n", path, host);
    if (rl < 0 || send_all(fd, req, (size_t)rl, IO_TIMEOUT_MS) < 0) {
        close(fd);
        return -1;
    }

    char resp[RESP_BUF];
    size_t total = 0;
    double t_first = -1.0;
    for (;;) {
        if (total >= sizeof resp) break;
        struct pollfd p = { fd, POLLIN, 0 };
        if (poll(&p, 1, IO_TIMEOUT_MS) <= 0) break;
        ssize_t n = recv(fd, resp + total, sizeof resp - total, 0);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
        if (n <= 0) break;
        if (t_first < 0) t_first = now_ms();
        total += (size_t)n;
    }
    close(fd);

    if (t_first < 0) return -1;

    *lat = t_first - t0;
    *bytes = total;
    *csum = adler32((const unsigned char *)resp, total);

    /* Parse "HTTP/x.y NNN" */
    if (total >= 12 && memcmp(resp, "HTTP/", 5) == 0 && resp[8] == ' ' &&
        resp[9] >= '0' && resp[9] <= '9' &&
        resp[10] >= '0' && resp[10] <= '9' &&
        resp[11] >= '0' && resp[11] <= '9') {
        return (resp[9] - '0') * 100 + (resp[10] - '0') * 10 + (resp[11] - '0');
    }
    return -1;
}

/* Fire-and-forget UDP telemetry datagram. */
static int udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(UDP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) return -1;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;

    ssize_t n = sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return n < 0 ? -1 : 0;
}

static void log_sample(const char *kind, const char *target, double value_ms,
                       int status, size_t bytes, uint32_t csum)
{
    FILE *f = fopen(READINGS_PATH, "a");
    if (!f) return;
    fprintf(f, "%ld,%s,%s,%.3f,%d,%lu,%08lx\n", (long)time(NULL), kind, target,
            value_ms, status, (unsigned long)bytes, (unsigned long)csum);
    fclose(f);
}

static long count_lines(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[256];
    long n = 0;
    while (fgets(line, sizeof line, f)) n++;
    fclose(f);
    return n;
}

static void maybe_rotate(const char *path, const char *rot)
{
    struct stat st;
    if (stat(path, &st) == 0 && st.st_size > LOG_MAX_BYTES) {
        remove(rot);
        rename(path, rot);
    }
}

static unsigned long load_state_iter(void)
{
    unsigned long it = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (!f) return 0;
    char line[128];
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "iter=%lu", &it) == 1) break;
    }
    fclose(f);
    return it;
}

static void write_state(unsigned long iter, double elapsed_s)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) return;
    fprintf(f, "iter=%lu\nelapsed_s=%.1f\n", iter, elapsed_s);
    for (int i = 0; i < S_COUNT; i++) {
        fprintf(f, "%s_n=%ld\n%s_mean_ms=%.2f\n%s_var=%.2f\n",
                stat_names[i], stats[i].count,
                stat_names[i], stat_mean(&stats[i]),
                stat_names[i], stat_var(&stats[i]));
    }
    fclose(f);
}

int main(void)
{
    double start = now_ms();
    unsigned long iter = load_state_iter();
    unsigned long seq = 0;

    while ((now_ms() - start) / 1000.0 < RUN_SECONDS) {
        double iter_start = now_ms();
        iter++;

        /* Internal targets: TCP connect, UDP telemetry, simple HTTP GET */
        for (size_t i = 0; i < N_INTERNAL; i++) {
            struct sockaddr_in sa;
            memset(&sa, 0, sizeof sa);
            sa.sin_family = AF_INET;
            sa.sin_port = htons(HTTP_PORT);
            if (inet_pton(AF_INET, internal_hosts[i], &sa.sin_addr) != 1) continue;

            double t0 = now_ms();
            int fd = tcp_connect_timeout(AF_INET, (struct sockaddr *)&sa, sizeof sa,
                                         CONNECT_TIMEOUT_MS);
            if (fd >= 0) {
                double rtt = now_ms() - t0;
                close(fd);
                stats_add(&stats[S_TCP], rtt);
                log_sample("tcp", internal_hosts[i], rtt, 0, 0, 0);
            }

            char payload[160];
            snprintf(payload, sizeof payload,
                     "{\"dev\":\"%012llx\",\"seq\":%lu,\"t\":%ld}",
                     (unsigned long long)DEVICE_SEED, ++seq, (long)time(NULL));
            udp_telemetry(internal_hosts[i], payload);

            double lat = 0.0;
            size_t bytes = 0;
            uint32_t csum = 0;
            int code = http_get((struct sockaddr *)&sa, sizeof sa, AF_INET,
                                internal_hosts[i], "/", &lat, &bytes, &csum);
            if (code > 0) {
                stats_add(&stats[S_HTTP_INT], lat);
                log_sample("http_int", internal_hosts[i], lat, code, bytes, csum);
            }
        }

        /* External targets: DNS lookup, then HTTP GET on port 80 */
        for (size_t i = 0; i < N_EXTERNAL; i++) {
            struct addrinfo hints, *res = NULL;
            memset(&hints, 0, sizeof hints);
            hints.ai_family = AF_INET;
            hints.ai_socktype = SOCK_STREAM;

            double t0 = now_ms();
            int rc = getaddrinfo(external_hosts[i], "80", &hints, &res);
            if (rc != 0 || res == NULL) {
                if (res) freeaddrinfo(res);
                continue;
            }
            double dns_ms = now_ms() - t0;
            stats_add(&stats[S_DNS], dns_ms);
            log_sample("dns", external_hosts[i], dns_ms, 0, 0, 0);

            double lat = 0.0;
            size_t bytes = 0;
            uint32_t csum = 0;
            int code = http_get(res->ai_addr, res->ai_addrlen, res->ai_family,
                                external_hosts[i], "/", &lat, &bytes, &csum);
            if (code > 0) {
                stats_add(&stats[S_HTTP_EXT], lat);
                log_sample("http_ext", external_hosts[i], lat, code, bytes, csum);
            }
            freeaddrinfo(res);
        }

        /* Disk activity: read back readings, log summary, rotate, occasionally delete */
        long nlines = count_lines(READINGS_PATH);
        FILE *lf = fopen(LOG_PATH, "a");
        if (lf) {
            fprintf(lf, "iter=%lu readings=%ld iter_ms=%.1f\n",
                    iter, nlines, now_ms() - iter_start);
            fclose(lf);
        }
        maybe_rotate(LOG_PATH, LOG_ROT_PATH);
        if (iter % ROTATE_EVERY == 0) remove(READINGS_PATH);

        double elapsed = (now_ms() - start) / 1000.0;
        write_state(iter, elapsed);

        if (elapsed >= RUN_SECONDS) break;
        sleep(ITER_SLEEP_SEC);
    }

    printf("iot_latency_monitor: done after %lu iterations\n", iter);
    for (int i = 0; i < S_COUNT; i++) {
        printf("%-14s n=%ld mean=%.2f ms var=%.2f\n",
               stat_names[i], stats[i].count, stat_mean(&stats[i]), stat_var(&stats[i]));
    }
    return 0;
}
