/*
 * iot_latency_monitor.c - periodic network latency probe for an OpenWrt device.
 * Build (OpenWrt SDK / musl): $(CC) -std=c99 -O2 -o iot_latency_monitor iot_latency_monitor.c
 */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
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

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#define RUN_SECONDS         120
#define LOOP_INTERVAL_SEC   10
#define CONNECT_TIMEOUT_MS  1000
#define IO_TIMEOUT_SEC      2
#define HTTP_PORT           80
#define TELEMETRY_PORT      5514
#define MAX_SAMPLES         256
#define LOG_MAX_BYTES       32768
#define DEVICE_ID           "owrt-node-07"

#define LOG_PATH            "/tmp/iot_latency.log"
#define READINGS_PATH       "/tmp/iot_readings.csv"
#define STATE_PATH          "/tmp/iot_state.dat"

static const char *internal_targets[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[]   = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    double values[MAX_SAMPLES];
    unsigned long total;
} sample_set;

typedef struct {
    double min, max, mean, stddev;
    int count;
} stats_t;

/* ---------- small math / time helpers ---------- */

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1000000.0;
}

static void sleep_ms(double ms) {
    if (ms <= 0) return;
    struct timespec req;
    req.tv_sec = (time_t)(ms / 1000.0);
    req.tv_nsec = (long)((ms - req.tv_sec * 1000.0) * 1000000.0);
    while (nanosleep(&req, &req) == -1 && errno == EINTR) { }
}

static double dsqrt(double x) {
    if (x <= 0.0) return 0.0;
    double g = x;
    for (int i = 0; i < 30; i++) g = 0.5 * (g + x / g);
    return g;
}

static uint32_t adler32_update(uint32_t adler, const unsigned char *data, size_t len) {
    uint32_t a = adler & 0xffffu;
    uint32_t b = (adler >> 16) & 0xffffu;
    for (size_t i = 0; i < len; i++) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

/* ---------- sample statistics ---------- */

static void sample_add(sample_set *s, double v) {
    s->values[s->total % MAX_SAMPLES] = v;
    s->total++;
}

static stats_t sample_stats(const sample_set *s) {
    stats_t st;
    memset(&st, 0, sizeof st);
    size_t n = s->total < MAX_SAMPLES ? (size_t)s->total : MAX_SAMPLES;
    st.count = (int)n;
    if (n == 0) return st;

    st.min = st.max = s->values[0];
    double sum = 0.0;
    for (size_t i = 0; i < n; i++) {
        double v = s->values[i];
        if (v < st.min) st.min = v;
        if (v > st.max) st.max = v;
        sum += v;
    }
    st.mean = sum / (double)n;

    double var = 0.0;
    for (size_t i = 0; i < n; i++) {
        double d = s->values[i] - st.mean;
        var += d * d;
    }
    st.stddev = dsqrt(var / (double)n);
    return st;
}

/* ---------- file helpers (all paths are under /tmp) ---------- */

static void append_line(const char *path, const char *line) {
    FILE *f = fopen(path, "a");
    if (!f) return;
    fputs(line, f);
    fputc('\n', f);
    fclose(f);
}

static long file_size(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return 0;
    return (long)st.st_size;
}

static void rotate_if_large(const char *path) {
    if (file_size(path) < LOG_MAX_BYTES) return;
    char rotated[256];
    snprintf(rotated, sizeof rotated, "%s.1", path);
    remove(rotated);
    rename(path, rotated);
}

/* Reads the file back, returning the number of lines and an Adler-32 of its content. */
static int count_lines_and_checksum(const char *path, uint32_t *checksum) {
    FILE *f = fopen(path, "r");
    unsigned char buf[512];
    uint32_t sum = 1;
    int lines = 0;
    size_t n;

    if (!f) {
        *checksum = 0;
        return 0;
    }
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        sum = adler32_update(sum, buf, n);
        for (size_t i = 0; i < n; i++) {
            if (buf[i] == '\n') lines++;
        }
    }
    fclose(f);
    *checksum = sum;
    return lines;
}

static unsigned long state_load(const char *path) {
    unsigned long it = 0;
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    if (fscanf(f, "iteration=%lu", &it) != 1) it = 0;
    fclose(f);
    return it;
}

static void state_save(const char *path, unsigned long it, int ok, int fail) {
    FILE *f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "iteration=%lu\nok=%d\nfail=%d\n", it, ok, fail);
    fclose(f);
}

/* ---------- networking helpers ---------- */

static int make_ipv4_addr(const char *ip, uint16_t port, struct sockaddr_in *out) {
    memset(out, 0, sizeof *out);
    out->sin_family = AF_INET;
    out->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &out->sin_addr) == 1 ? 0 : -1;
}

static int resolve_ipv4(const char *host, struct sockaddr_in *out) {
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL) return -1;
    size_t copy = res->ai_addrlen < sizeof *out ? res->ai_addrlen : sizeof *out;
    memset(out, 0, sizeof *out);
    memcpy(out, res->ai_addr, copy);
    freeaddrinfo(res);
    return 0;
}

/* Non-blocking connect bounded by timeout_ms; returns a blocking socket with I/O timeouts set. */
static int connect_with_timeout(const struct sockaddr *sa, socklen_t salen, int timeout_ms) {
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        return -1;
    }

    int rc = connect(fd, sa, salen);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);

        struct timeval tv;
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;

        int sel = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (sel > 0) {
            int err = 0;
            socklen_t elen = sizeof err;
            if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) == 0 && err == 0) rc = 0;
        }
    }

    if (rc != 0) {
        close(fd);
        return -1;
    }

    fcntl(fd, F_SETFL, flags);

    struct timeval io;
    io.tv_sec = IO_TIMEOUT_SEC;
    io.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
    return fd;
}

static int send_udp_telemetry(const char *ip, const char *payload) {
    struct sockaddr_in dst;
    if (make_ipv4_addr(ip, TELEMETRY_PORT, &dst) != 0) return -1;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;

    ssize_t n = sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&dst, sizeof dst);
    close(fd);
    return n < 0 ? -1 : 0;
}

/* Simple HTTP/1.0 GET; returns 0 if any response bytes were received. */
static int http_get(const struct sockaddr *sa, socklen_t salen,
                    const char *host, const char *path, int *status_code) {
    *status_code = -1;

    int fd = connect_with_timeout(sa, salen, CONNECT_TIMEOUT_MS);
    if (fd < 0) return -1;

    char req[512];
    int len = snprintf(req, sizeof req,
        "GET %s HTTP/1.0\r\n"
        "Host: %s\r\n"
        "User-Agent: iot-latency-probe/1.0\r\n"
        "Connection: close\r\n\r\n",
        path, host);
    if (len < 0 || len >= (int)sizeof req) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)len, MSG_NOSIGNAL) != len) {
        close(fd);
        return -1;
    }

    char resp[1024];
    size_t total = 0;
    ssize_t n;
    while (total < sizeof resp - 1 &&
           (n = recv(fd, resp + total, sizeof resp - 1 - total, 0)) > 0) {
        total += (size_t)n;
    }
    close(fd);
    resp[total] = '\0';

    if (total >= 12 && strncmp(resp, "HTTP/", 5) == 0) {
        *status_code = atoi(resp + 9);
    }
    return total > 0 ? 0 : -1;
}

/* ---------- main loop ---------- */

int main(void) {
    signal(SIGPIPE, SIG_IGN);

    const double deadline = now_ms() + RUN_SECONDS * 1000.0;
    unsigned long iteration = state_load(STATE_PATH);
    int ok = 0;
    int fail = 0;

    sample_set internal_lat, external_lat, dns_lat;
    memset(&internal_lat, 0, sizeof internal_lat);
    memset(&external_lat, 0, sizeof external_lat);
    memset(&dns_lat, 0, sizeof dns_lat);

    const size_t n_internal = sizeof internal_targets / sizeof internal_targets[0];
    const size_t n_external = sizeof external_hosts / sizeof external_hosts[0];

    while (now_ms() < deadline) {
        iteration++;
        char line[512];

        /* Internal devices: UDP telemetry, TCP connect, HTTP GET */
        for (size_t i = 0; i < n_internal; i++) {
            const char *ip = internal_targets[i];
            char payload[160];
            snprintf(payload, sizeof payload, "dev=%s seq=%lu ts=%ld target=%s\n",
                     DEVICE_ID, iteration, (long)time(NULL), ip);
            if (send_udp_telemetry(ip, payload) == 0) ok++; else fail++;

            struct sockaddr_in dst;
            if (make_ipv4_addr(ip, HTTP_PORT, &dst) != 0) {
                fail++;
                continue;
            }

            double t0 = now_ms();
            int fd = connect_with_timeout((struct sockaddr *)&dst, sizeof dst, CONNECT_TIMEOUT_MS);
            double conn_ms = now_ms() - t0;
            if (fd >= 0) close(fd);

            snprintf(line, sizeof line, "iter=%lu kind=tcp target=%s rc=%d connect_ms=%.2f",
                     iteration, ip, fd >= 0 ? 0 : -1, conn_ms);
            append_line(LOG_PATH, line);

            int status = -1;
            t0 = now_ms();
            int rc = http_get((struct sockaddr *)&dst, sizeof dst, ip, "/status", &status);
            double http_ms = now_ms() - t0;

            snprintf(line, sizeof line, "iter=%lu kind=http target=%s rc=%d status=%d latency_ms=%.2f",
                     iteration, ip, rc, status, http_ms);
            append_line(LOG_PATH, line);

            if (rc == 0) {
                sample_add(&internal_lat, http_ms);
                ok++;
            } else {
                fail++;
            }
        }

        /* External hosts: DNS lookup, then HTTP GET on port 80 */
        for (size_t i = 0; i < n_external; i++) {
            const char *host = external_hosts[i];
            struct sockaddr_in addr;

            double t0 = now_ms();
            int rc = resolve_ipv4(host, &addr);
            double dns_ms = now_ms() - t0;

            if (rc != 0) {
                snprintf(line, sizeof line, "iter=%lu kind=dns host=%s rc=-1 dns_ms=%.2f",
                         iteration, host, dns_ms);
                append_line(LOG_PATH, line);
                fail++;
                continue;
            }
            sample_add(&dns_lat, dns_ms);

            int status = -1;
            t0 = now_ms();
            rc = http_get((struct sockaddr *)&addr, sizeof addr, host, "/", &status);
            double http_ms = now_ms() - t0;

            snprintf(line, sizeof line, "iter=%lu kind=http host=%s rc=%d status=%d dns_ms=%.2f latency_ms=%.2f",
                     iteration, host, rc, status, dns_ms, http_ms);
            append_line(LOG_PATH, line);

            if (rc == 0) {
                sample_add(&external_lat, http_ms);
                ok++;
            } else {
                fail++;
            }
        }

        /* Statistics and CSV record */
        stats_t si = sample_stats(&internal_lat);
        stats_t se = sample_stats(&external_lat);
        stats_t sd = sample_stats(&dns_lat);

        char csv[256];
        snprintf(csv, sizeof csv, "%lu,%.2f,%.2f,%.2f,%.2f,%.2f,%d,%d",
                 iteration, si.mean, si.stddev, se.mean, se.stddev, sd.mean, ok, fail);

        if (file_size(READINGS_PATH) == 0) {
            append_line(READINGS_PATH, "iter,int_mean_ms,int_sd_ms,ext_mean_ms,ext_sd_ms,dns_mean_ms,ok,fail");
        }
        rotate_if_large(READINGS_PATH);
        append_line(READINGS_PATH, csv);

        /* Read the readings file back and checksum it */
        uint32_t cks = 0;
        int nlines = count_lines_and_checksum(READINGS_PATH, &cks);
        snprintf(line, sizeof line, "iter=%lu readback lines=%d adler32=%08lx",
                 iteration, nlines, (unsigned long)cks);
        append_line(LOG_PATH, line);
        rotate_if_large(LOG_PATH);

        /* Occasionally discard the readings file once it has been summarized */
        if (iteration % 10 == 0) {
            remove(READINGS_PATH);
        }

        state_save(STATE_PATH, iteration, ok, fail);

        /* Sleep until the next iteration, but never past the overall deadline */
        double remaining = deadline - now_ms();
        if (remaining <= 0) break;
        double nap = remaining < LOOP_INTERVAL_SEC * 1000.0 ? remaining : LOOP_INTERVAL_SEC * 1000.0;
        sleep_ms(nap);
    }

    state_save(STATE_PATH, iteration, ok, fail);
    append_line(LOG_PATH, "run complete");
    return 0;
}
