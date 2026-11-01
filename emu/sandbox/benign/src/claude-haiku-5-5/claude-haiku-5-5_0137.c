/*
 * iot_telemetry.c - sensor telemetry agent for an OpenWrt device.
 * Variation seed: a78ed47d31fc
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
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

#define RUN_SECONDS     120
#define SEED            0xa78ed47d31fcULL
#define READINGS        64
#define CSV_CAP         1024
#define LOG_PATH        "/tmp/iot_telemetry.log"
#define LOG_ROTATED     "/tmp/iot_telemetry.log.1"
#define STATE_PATH      "/tmp/iot_state.dat"
#define ROTATE_BYTES    4096
#define UDP_PORT        5005
#define TCP_PORT        8080
#define HTTP_PORT       80
#define IO_TIMEOUT      2

static const char *INTERNAL_IPS[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    double mean;
    double min;
    double max;
    double sd;
} stats_t;

/* ---------- pseudo-random generator (xorshift64, seeded by SEED) ---------- */

static uint64_t rng_state = SEED;

static uint64_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

/* ---------- checksums ---------- */

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static uint32_t adler32_buf(const unsigned char *p, size_t n)
{
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < n; i++) {
        a = (a + p[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

/* ---------- statistics ---------- */

static double dsqrt(double x)
{
    if (x <= 0.0)
        return 0.0;
    double g = x / 2.0;
    for (int i = 0; i < 30; i++)
        g = 0.5 * (g + x / g);
    return g;
}

/* Parse the CSV line back into numbers and compute summary statistics. */
static int parse_stats(const char *csv, stats_t *s)
{
    char tmp[CSV_CAP];
    double vals[READINGS];
    double sum = 0.0, mn = 1e18, mx = -1e18, var = 0.0;
    int n = 0;
    char *save = NULL;

    strncpy(tmp, csv, sizeof tmp - 1);
    tmp[sizeof tmp - 1] = '\0';

    for (char *tok = strtok_r(tmp, ",", &save); tok && n < READINGS;
         tok = strtok_r(NULL, ",", &save)) {
        double v = (double)strtol(tok, NULL, 10);
        vals[n++] = v;
        sum += v;
        if (v < mn) mn = v;
        if (v > mx) mx = v;
    }
    if (n == 0)
        return -1;

    s->mean = sum / n;
    s->min = mn;
    s->max = mx;
    for (int i = 0; i < n; i++) {
        double d = vals[i] - s->mean;
        var += d * d;
    }
    s->sd = dsqrt(var / n);
    return n;
}

/* ---------- sensor simulation ---------- */

static void gen_readings(char *buf, size_t cap)
{
    static int last = 2150;
    size_t off = 0;

    for (int i = 0; i < READINGS && off < cap; i++) {
        last += (int)(rng_next() % 21) - 10;
        if (last < 1000) last = 1000;
        if (last > 3500) last = 3500;
        int w = snprintf(buf + off, cap - off, "%s%d", i ? "," : "", last);
        if (w < 0)
            break;
        off += (size_t)w;
    }
    buf[off < cap ? off : cap - 1] = '\0';
}

/* ---------- local storage (only under /tmp) ---------- */

static void append_line(const char *path, const char *line)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    fputs(line, f);
    fputc('\n', f);
    fclose(f);
}

static long count_lines(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;
    long n = 0;
    char line[256];
    while (fgets(line, sizeof line, f))
        n++;
    fclose(f);
    return n;
}

static void rotate_if_needed(unsigned long iter)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > ROTATE_BYTES)
        rename(LOG_PATH, LOG_ROTATED);

    if (iter % 7 == 0)
        remove(LOG_ROTATED);
}

static void save_state(unsigned long iter, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "%lu %08x\n", iter, (unsigned int)crc);
    fclose(f);
}

static void load_state(unsigned long *iter, uint32_t *crc)
{
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return;
    unsigned long it = 0;
    unsigned int c = 0;
    if (fscanf(f, "%lu %x", &it, &c) == 2) {
        *iter = it;
        *crc = (uint32_t)c;
    }
    fclose(f);
}

/* ---------- networking helpers ---------- */

static void set_io_timeout(int fd, int secs)
{
    struct timeval tv;
    tv.tv_sec = secs;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Non-blocking connect with an upper bound on waiting time. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc > 0) {
            int err = 0;
            socklen_t el = sizeof err;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

static int make_addr(const char *ip, unsigned short port, struct sockaddr_in *out)
{
    memset(out, 0, sizeof *out);
    out->sin_family = AF_INET;
    out->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &out->sin_addr) == 1 ? 0 : -1;
}

static int send_udp(const char *ip, unsigned short port, const char *payload)
{
    struct sockaddr_in dst;
    if (make_addr(ip, port, &dst) != 0)
        return -1;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    set_io_timeout(fd, IO_TIMEOUT);

    ssize_t n = sendto(fd, payload, strlen(payload), 0,
                       (const struct sockaddr *)&dst, sizeof dst);
    close(fd);
    return n < 0 ? -1 : 0;
}

static int tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in dst;
    if (make_addr(ip, port, &dst) != 0)
        return -1;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_io_timeout(fd, IO_TIMEOUT);

    int rc = connect_timeout(fd, (const struct sockaddr *)&dst, sizeof dst, IO_TIMEOUT);
    close(fd);
    return rc;
}

static int resolve_ipv4(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res)
        return -1;

    memset(out, 0, sizeof *out);
    out->sin_family = AF_INET;
    out->sin_addr = ((struct sockaddr_in *)res->ai_addr)->sin_addr;
    out->sin_port = htons(HTTP_PORT);
    freeaddrinfo(res);
    return 0;
}

/* Returns the HTTP status code, or -1 on any failure. */
static int http_get(const struct sockaddr_in *dst, const char *host, const char *path)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_io_timeout(fd, IO_TIMEOUT);

    if (connect_timeout(fd, (const struct sockaddr *)dst, sizeof *dst, IO_TIMEOUT) < 0) {
        close(fd);
        return -1;
    }

    char req[512];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.1\r\nHost: %s\r\n"
                     "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                     path, host);
    if (n < 0 || (size_t)n >= sizeof req) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    char resp[256];
    ssize_t r = recv(fd, resp, sizeof resp - 1, 0);
    close(fd);
    if (r <= 0)
        return -1;

    resp[r] = '\0';
    int code = -1;
    if (sscanf(resp, "HTTP/%*s %d", &code) != 1)
        code = -1;
    return code;
}

/* ---------- one network round ---------- */

static void network_round(unsigned long iter, const stats_t *s, uint32_t crc, time_t deadline)
{
    char payload[128];
    snprintf(payload, sizeof payload,
             "IOT1 iter=%lu crc=%08x mean=%.2f\n",
             iter, (unsigned int)crc, s->mean);

    for (int i = 0; i < 3 && time(NULL) < deadline; i++) {
        send_udp(INTERNAL_IPS[i], UDP_PORT, payload);
        tcp_probe(INTERNAL_IPS[i], TCP_PORT);
    }

    if (time(NULL) < deadline) {
        struct sockaddr_in dst;
        if (make_addr("192.168.1.1", HTTP_PORT, &dst) == 0)
            http_get(&dst, "192.168.1.1", "/status");
    }

    for (int i = 0; i < 3 && time(NULL) < deadline; i++) {
        struct sockaddr_in dst;
        if (resolve_ipv4(EXTERNAL_HOSTS[i], &dst) == 0)
            http_get(&dst, EXTERNAL_HOSTS[i], "/");
    }
}

/* ---------- scheduling ---------- */

static void nap(time_t deadline)
{
    long want = 5 + (long)(rng_next() % 6);   /* 5..10 seconds */
    time_t now = time(NULL);
    if (now + want > deadline)
        want = (long)(deadline - now);
    if (want > 0)
        sleep((unsigned)want);
}

/* ---------- main ---------- */

int main(void)
{
    unsigned long iter = 0;
    uint32_t prev_crc = 0;
    char csv[CSV_CAP];
    char line[384];

    signal(SIGPIPE, SIG_IGN);

    time_t deadline = time(NULL) + RUN_SECONDS;
    load_state(&iter, &prev_crc);

    while (time(NULL) < deadline) {
        iter++;

        /* 1. acquire readings */
        gen_readings(csv, sizeof csv);

        /* 2. checksums over the raw data */
        size_t len = strlen(csv);
        uint32_t crc = crc32_buf((const unsigned char *)csv, len);
        uint32_t adl = adler32_buf((const unsigned char *)csv, len);

        /* 3. parse back and compute statistics */
        stats_t st;
        if (parse_stats(csv, &st) < 0) {
            nap(deadline);
            continue;
        }

        /* 4. log locally */
        snprintf(line, sizeof line,
                 "iter=%lu ts=%lld crc=%08x adler=%08x prev=%08x "
                 "mean=%.2f sd=%.2f min=%.0f max=%.0f",
                 iter, (long long)time(NULL),
                 (unsigned int)crc, (unsigned int)adl, (unsigned int)prev_crc,
                 st.mean, st.sd, st.min, st.max);

        rotate_if_needed(iter);
        append_line(LOG_PATH, line);

        /* 5. read back and persist state */
        long lines = count_lines(LOG_PATH);
        save_state(iter, crc);
        prev_crc = crc;

        if (lines > 0 && iter % 5 == 0) {
            /* periodic sanity pass over the log */
            FILE *f = fopen(LOG_PATH, "r");
            if (f) {
                char tail[256];
                while (fgets(tail, sizeof tail, f)) { /* scan */ }
                fclose(f);
            }
        }

        /* 6. network activity, bounded by the overall deadline */
        if (time(NULL) < deadline)
            network_round(iter, &st, crc, deadline);

        /* 7. wait before the next iteration */
        nap(deadline);
    }

    return 0;
}
