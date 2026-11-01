/* iot_telemetry.c - benign OpenWrt IoT telemetry and update-check agent (C99, POSIX, musl) */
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
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS        120
#define CONNECT_TIMEOUT    2
#define IO_TIMEOUT_SEC     2
#define DEVICE_SEED        "0fdd342bb2b3"
#define STATE_FILE         "/tmp/iot_state.dat"
#define READING_FILE       "/tmp/iot_readings.csv"
#define READING_BACKUP     "/tmp/iot_readings.csv.1"
#define LOG_FILE           "/tmp/iot_telemetry.log"
#define LOG_BACKUP         "/tmp/iot_telemetry.log.1"
#define MAX_FILE_BYTES     (64L * 1024L)
#define READINGS_PER_ITER  32
#define HTTP_BUF           1024
#define UDP_PORT           5005
#define TCP_PORT           8080

static const char *INTERNAL_HOSTS[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *EXTERNAL_HOSTS[] = {"www.google.com", "www.bing.com", "example.com"};
static const char *MANIFEST_HOST   = "example.com";
static const char *MANIFEST_PATH   = "/firmware/manifest.json";

static uint32_t rng_state;

typedef struct {
    double sum;
    double sumsq;
    double min;
    double max;
    long n;
} stats_t;

/* ---------- small utilities ---------- */

static uint32_t rng_next(void) {
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void sleep_sec(double s) {
    struct timespec ts;
    ts.tv_sec = (time_t)s;
    ts.tv_nsec = (long)((s - (double)ts.tv_sec) * 1e9);
    nanosleep(&ts, NULL);
}

static uint32_t crc32_buf(const void *data, size_t len) {
    const unsigned char *p = (const unsigned char *)data;
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

static void stats_add(stats_t *s, double v) {
    if (s->n == 0) {
        s->min = v;
        s->max = v;
    } else {
        if (v < s->min) s->min = v;
        if (v > s->max) s->max = v;
    }
    s->sum += v;
    s->sumsq += v * v;
    s->n++;
}

static double stats_mean(const stats_t *s) {
    return s->n ? s->sum / (double)s->n : 0.0;
}

static double stats_variance(const stats_t *s) {
    if (s->n < 2) return 0.0;
    double m = stats_mean(s);
    double var = s->sumsq / (double)s->n - m * m;
    return var > 0.0 ? var : 0.0;
}

/* ---------- file helpers (only /tmp paths are touched) ---------- */

static void append_file(const char *path, const char *text) {
    FILE *f = fopen(path, "a");
    if (!f) return;
    fputs(text, f);
    fclose(f);
}

static void log_event(const char *msg) {
    char out[256];
    snprintf(out, sizeof out, "%ld %s\n", (long)time(NULL), msg);
    append_file(LOG_FILE, out);
}

static long file_size(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return 0;
    return (long)st.st_size;
}

static void rotate_if_big(const char *path, const char *backup) {
    if (file_size(path) > MAX_FILE_BYTES) {
        rename(path, backup);  /* replaces previous backup, both inside /tmp */
    }
}

static char *read_file(const char *path, size_t *len_out) {
    FILE *f = fopen(path, "r");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz <= 0 || sz > MAX_FILE_BYTES) { fclose(f); return NULL; }
    rewind(f);
    char *buf = malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[got] = '\0';
    *len_out = got;
    return buf;
}

/* ---------- networking helpers ---------- */

static int make_v4(const char *ip, int port, struct sockaddr_in *sa) {
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons((uint16_t)port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static int resolve_ipv4(const char *host, struct sockaddr_in *out) {
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL) {
        return -1;
    }
    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

/* Non-blocking connect bounded by timeout_s; returns blocking fd or -1. */
static int connect_fd(const struct sockaddr *sa, socklen_t len, int timeout_s) {
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        return -1;
    }

    int rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv;
        tv.tv_sec = timeout_s;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t el = sizeof err;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) != 0 || err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);  /* back to blocking, with I/O timeouts below */
    struct timeval io;
    io.tv_sec = IO_TIMEOUT_SEC;
    io.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
    return fd;
}

/* Minimal HTTP/1.0 GET; returns bytes received (buf NUL-terminated) or -1. */
static long http_get(const char *host, const struct sockaddr_in *sa,
                     const char *path, char *buf, size_t cap) {
    int fd = connect_fd((const struct sockaddr *)sa, sizeof *sa, CONNECT_TIMEOUT);
    if (fd < 0) return -1;

    char req[512];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                     path, host);
    long total = -1;
    if (n > 0 && send(fd, req, (size_t)n, MSG_NOSIGNAL) == n) {
        total = 0;
        while ((size_t)total < cap - 1) {
            ssize_t r = recv(fd, buf + total, cap - 1 - (size_t)total, 0);
            if (r <= 0) break;
            total += r;
        }
        buf[total] = '\0';
    }
    close(fd);
    return total;
}

static void do_udp_telemetry(const char *ip, int seq, const stats_t *st, uint32_t crc) {
    struct sockaddr_in sa;
    if (make_v4(ip, UDP_PORT, &sa) != 0) return;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;

    char msg[192];
    int n = snprintf(msg, sizeof msg,
                     "{\"dev\":\"gw-%s\",\"seq\":%d,\"mean\":%.3f,\"var\":%.3f,\"crc\":\"%08lx\"}",
                     DEVICE_SEED, seq, stats_mean(st), stats_variance(st),
                     (unsigned long)crc);
    if (n > 0) {
        sendto(fd, msg, (size_t)n, 0, (const struct sockaddr *)&sa, sizeof sa);
    }
    close(fd);
}

static void do_tcp_probe(const char *ip) {
    struct sockaddr_in sa;
    if (make_v4(ip, TCP_PORT, &sa) != 0) return;
    int fd = connect_fd((const struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT);
    if (fd >= 0) close(fd);
}

/* ---------- workload pieces ---------- */

static void check_firmware_manifest(void) {
    struct sockaddr_in sa;
    char buf[HTTP_BUF];
    char line[192];

    if (resolve_ipv4(MANIFEST_HOST, &sa) != 0) {
        log_event("manifest: dns unavailable");
        return;
    }
    long n = http_get(MANIFEST_HOST, &sa, MANIFEST_PATH, buf, sizeof buf);
    if (n <= 0) {
        log_event("manifest: no response");
        return;
    }

    const char *body = strstr(buf, "\r\n\r\n");
    body = body ? body + 4 : buf;
    const char *v = strstr(body, "\"version\"");
    if (v) {
        const char *q1 = strchr(v + 9, '"');
        const char *q2 = q1 ? strchr(q1 + 1, '"') : NULL;
        if (q1 && q2 && (q2 - q1 - 1) < 32) {
            snprintf(line, sizeof line, "manifest: latest version %.*s (metadata only)",
                     (int)(q2 - q1 - 1), q1 + 1);
            log_event(line);
            return;
        }
    }
    log_event("manifest: checked, no version field");
}

static void contact_external_hosts(void) {
    char buf[HTTP_BUF];
    char line[160];
    for (size_t i = 0; i < sizeof EXTERNAL_HOSTS / sizeof EXTERNAL_HOSTS[0]; i++) {
        struct sockaddr_in sa;
        if (resolve_ipv4(EXTERNAL_HOSTS[i], &sa) != 0) {
            continue;  /* quiet failure: no network may be available */
        }
        long n = http_get(EXTERNAL_HOSTS[i], &sa, "/", buf, sizeof buf);
        if (n > 0) {
            snprintf(line, sizeof line, "ext %s: %ld bytes", EXTERNAL_HOSTS[i], n);
            log_event(line);
        }
    }
}

static void contact_internal_hosts(int seq, const stats_t *st, uint32_t crc) {
    char buf[HTTP_BUF];
    for (size_t i = 0; i < sizeof INTERNAL_HOSTS / sizeof INTERNAL_HOSTS[0]; i++) {
        const char *ip = INTERNAL_HOSTS[i];
        do_udp_telemetry(ip, seq, st, crc);
        do_tcp_probe(ip);

        struct sockaddr_in sa;
        if (make_v4(ip, 80, &sa) == 0) {
            http_get(ip, &sa, "/status", buf, sizeof buf);
        }
    }
}

/* Generate a batch of simulated readings, smooth them, append to CSV. */
static void generate_and_store_readings(int iter) {
    double batch[READINGS_PER_ITER];
    double smooth[READINGS_PER_ITER];

    for (int i = 0; i < READINGS_PER_ITER; i++) {
        batch[i] = 20.0 + (double)(rng_next() % 10000u) / 500.0;  /* 20.0 .. 40.0 */
    }

    /* CPU work: trailing moving average over a window of 4 */
    for (int i = 0; i < READINGS_PER_ITER; i++) {
        double acc = 0.0;
        int c = 0;
        for (int j = i - 3; j <= i; j++) {
            if (j >= 0) {
                acc += batch[j];
                c++;
            }
        }
        smooth[i] = acc / (double)c;
    }

    FILE *f = fopen(READING_FILE, "a");
    if (!f) return;
    for (int i = 0; i < READINGS_PER_ITER; i++) {
        fprintf(f, "%d,%.2f,%.2f\n", iter, batch[i], smooth[i]);
    }
    fclose(f);
}

/* Read back the CSV, streaming stats over the second column; returns CRC of contents. */
static uint32_t read_back_readings(stats_t *st) {
    size_t len = 0;
    char *data = read_file(READING_FILE, &len);
    if (!data) return 0;

    uint32_t crc = crc32_buf(data, len);

    char *p = data;
    while (*p) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = '\0';

        char *c1 = strchr(p, ',');
        if (c1) {
            char *end = NULL;
            double v = strtod(c1 + 1, &end);
            if (end != c1 + 1) {
                stats_add(st, v);
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    free(data);
    return crc;
}

static void rotate_and_cleanup(int iter) {
    rotate_if_big(READING_FILE, READING_BACKUP);
    rotate_if_big(LOG_FILE, LOG_BACKUP);
    if (iter % 5 == 0) {
        unlink(READING_BACKUP);
        unlink(LOG_BACKUP);
    }
}

static void write_state(int iter, double elapsed, uint32_t crc) {
    FILE *f = fopen(STATE_FILE, "w");
    if (!f) return;
    fprintf(f, "seed=%s\niteration=%d\nelapsed=%.1f\ncrc=%08lx\n",
            DEVICE_SEED, iter, elapsed, (unsigned long)crc);
    fclose(f);
}

/* ---------- main loop ---------- */

int main(void) {
    rng_state = crc32_buf(DEVICE_SEED, strlen(DEVICE_SEED)) | 1u;

    double start = now_sec();
    int iter = 0;

    while (1) {
        double elapsed = now_sec() - start;
        if (elapsed >= RUN_SECONDS) break;

        iter++;

        generate_and_store_readings(iter);

        stats_t st;
        memset(&st, 0, sizeof st);
        uint32_t crc = read_back_readings(&st);

        if (iter % 4 == 1) {
            check_firmware_manifest();
        }

        contact_internal_hosts(iter, &st, crc);
        contact_external_hosts();

        rotate_and_cleanup(iter);
        write_state(iter, now_sec() - start, crc);

        double remaining = RUN_SECONDS - (now_sec() - start);
        double nap = 2.0 + (double)(rng_next() % 300u) / 100.0;  /* 2 .. 5 s */
        if (nap > remaining) nap = remaining;
        if (nap > 0.0) sleep_sec(nap);
    }

    return 0;
}
