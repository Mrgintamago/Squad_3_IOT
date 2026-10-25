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
#include <time.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#define RUN_SECONDS        120
#define ITER_SLEEP_MS      4000
#define IO_TIMEOUT_MS      1500
#define HTTP_PORT          80
#define UDP_PORT           9999
#define MAX_SAMPLES        64
#define ROTATE_BYTES       4096

#define LOG_DIR            "/tmp/telemetry"
#define READINGS_PATH      "/tmp/telemetry/readings.log"
#define READINGS_OLD_PATH  "/tmp/telemetry/readings.log.1"
#define STATE_PATH         "/tmp/telemetry/state.dat"
#define STATE_TMP_PATH     "/tmp/telemetry/state.dat.tmp"

static const char *internal_hosts[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    double min_ms;
    double max_ms;
    double sum_ms;
    unsigned long ok;
    unsigned long fail;
} stats_t;

typedef struct {
    double buf[MAX_SAMPLES];
    size_t count;
    size_t head;
} ring_t;

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static void stats_init(stats_t *s)
{
    memset(s, 0, sizeof *s);
    s->min_ms = 1e9;
}

static void stats_add(stats_t *s, double v)
{
    if (v < s->min_ms) s->min_ms = v;
    if (v > s->max_ms) s->max_ms = v;
    s->sum_ms += v;
    s->ok++;
}

static void ring_add(ring_t *r, double v)
{
    r->buf[r->head] = v;
    r->head = (r->head + 1) % MAX_SAMPLES;
    if (r->count < MAX_SAMPLES) r->count++;
}

static uint32_t fnv1a(const void *data, size_t len)
{
    const unsigned char *p = data;
    uint32_t h = 2166136261u;
    size_t i;
    for (i = 0; i < len; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static void ensure_dir(void)
{
    if (mkdir(LOG_DIR, 0755) != 0 && errno != EEXIST) {
        /* Not fatal: later file operations simply fail quietly. */
    }
}

static int set_nonblock(int fd, int on)
{
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl < 0) return -1;
    return fcntl(fd, F_SETFL, on ? (fl | O_NONBLOCK) : (fl & ~O_NONBLOCK));
}

/* Connect with a bounded timeout. Returns a connected fd or -1. */
static int connect_timeout(const struct sockaddr_in *sin, int timeout_ms)
{
    struct timeval tv;
    fd_set wfds;
    int err = 0;
    socklen_t elen = sizeof err;
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0) return -1;
    if (set_nonblock(fd, 1) < 0) {
        close(fd);
        return -1;
    }

    if (connect(fd, (const struct sockaddr *)sin, sizeof *sin) < 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0 ||
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 ||
            err != 0) {
            close(fd);
            return -1;
        }
    }

    set_nonblock(fd, 0);
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

/* Simple HTTP GET; measures time from connect to first response bytes. */
static int http_probe(const struct sockaddr_in *sin, const char *host, double *ms_out)
{
    char req[256];
    char resp[64];
    double t0 = now_ms();
    ssize_t r;
    int n;
    int fd = connect_timeout(sin, IO_TIMEOUT_MS);

    if (fd < 0) return -1;

    n = snprintf(req, sizeof req,
                 "GET / HTTP/1.1\r\nHost: %s\r\nUser-Agent: telemetry-probe/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 host);
    if (n < 0 || (size_t)n >= sizeof req) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)n, MSG_NOSIGNAL) != (ssize_t)n) {
        close(fd);
        return -1;
    }

    r = recv(fd, resp, sizeof resp - 1, 0);
    close(fd);
    if (r < 5) return -1;

    resp[r] = '\0';
    if (strncmp(resp, "HTTP/", 5) != 0) return -1;

    *ms_out = now_ms() - t0;
    return 0;
}

static int send_udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sin;
    ssize_t n;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0) return -1;

    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = htons(UDP_PORT);
    if (inet_pton(AF_INET, ip, &sin.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    n = sendto(fd, payload, strlen(payload), MSG_NOSIGNAL,
               (const struct sockaddr *)&sin, sizeof sin);
    close(fd);
    return n < 0 ? -1 : 0;
}

static int resolve_ipv4(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL) return -1;

    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

static void append_reading(const char *line)
{
    struct stat st;
    FILE *f;

    if (stat(READINGS_PATH, &st) == 0 && st.st_size > ROTATE_BYTES) {
        unlink(READINGS_OLD_PATH);
        rename(READINGS_PATH, READINGS_OLD_PATH);
    }

    f = fopen(READINGS_PATH, "a");
    if (f == NULL) return;
    fputs(line, f);
    fclose(f);
}

static int save_state(unsigned long iter, const stats_t *in, const stats_t *ex,
                      double mean, double sd)
{
    char body[512];
    char out[576];
    FILE *f;
    int n;
    uint32_t crc;

    n = snprintf(body, sizeof body,
                 "iter=%lu in_ok=%lu in_fail=%lu ex_ok=%lu ex_fail=%lu "
                 "mean=%.2f sd=%.2f\n",
                 iter, in->ok, in->fail, ex->ok, ex->fail, mean, sd);
    if (n < 0 || (size_t)n >= sizeof body) return -1;

    crc = fnv1a(body, (size_t)n);
    snprintf(out, sizeof out, "%scrc=%08x\n", body, (unsigned int)crc);

    f = fopen(STATE_TMP_PATH, "w");
    if (f == NULL) return -1;
    fputs(out, f);
    fclose(f);
    return rename(STATE_TMP_PATH, STATE_PATH);
}

/* Read the state file back and check its checksum. */
static int verify_state(void)
{
    char buf[576];
    char *p;
    unsigned int stored = 0;
    size_t n;
    FILE *f = fopen(STATE_PATH, "r");

    if (f == NULL) return -1;
    n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = '\0';

    p = strstr(buf, "crc=");
    if (p == NULL || sscanf(p, "crc=%x", &stored) != 1) return -1;

    return fnv1a(buf, (size_t)(p - buf)) == stored ? 0 : -1;
}

/* Mean and standard deviation over the latency window. */
static void window_stats(const ring_t *r, double *mean, double *sd)
{
    double sum = 0.0, var = 0.0;
    size_t i;

    *mean = 0.0;
    *sd = 0.0;
    if (r->count == 0) return;

    for (i = 0; i < r->count; i++) sum += r->buf[i];
    *mean = sum / (double)r->count;

    for (i = 0; i < r->count; i++) {
        double d = r->buf[i] - *mean;
        var += d * d;
    }
    *sd = (r->count > 1) ? sqrt_approx(var / (double)r->count) : 0.0;
}

int main(void)
{
    double start = now_ms();
    unsigned long iter = 0;
    stats_t in_stats, ex_stats;
    ring_t ring;
    size_t i, j;

    signal(SIGPIPE, SIG_IGN);
    ensure_dir();
    stats_init(&in_stats);
    stats_init(&ex_stats);
    memset(&ring, 0, sizeof ring);

    while ((now_ms() - start) / 1000.0 < RUN_SECONDS) {
        char payload[128];
        char line[256];
        double mean, sd, elapsed;
        long sleep_for;

        iter++;

        /* Internal devices: UDP telemetry, then TCP connect + HTTP GET. */
        for (i = 0; i < N_INTERNAL; i++) {
            struct sockaddr_in sin;
            double ms = 0.0;

            snprintf(payload, sizeof payload, "telemetry iter=%lu host=%s\n",
                     iter, internal_hosts[i]);
            send_udp_telemetry(internal_hosts[i], payload);

            memset(&sin, 0, sizeof sin);
            sin.sin_family = AF_INET;
            sin.sin_port = htons(HTTP_PORT);
            inet_pton(AF_INET, internal_hosts[i], &sin.sin_addr);

            if (http_probe(&sin, internal_hosts[i], &ms) == 0) {
                stats_add(&in_stats, ms);
                ring_add(&ring, ms);
            } else {
                in_stats.fail++;
            }
        }

        /* External hosts: DNS lookup, then HTTP GET on port 80. */
        for (j = 0; j < N_EXTERNAL; j++) {
            struct sockaddr_in sin;
            double ms = 0.0;

            if (resolve_ipv4(external_hosts[j], &sin) != 0) {
                ex_stats.fail++;
                continue;
            }
            sin.sin_port = htons(HTTP_PORT);

            if (http_probe(&sin, external_hosts[j], &ms) == 0) {
                stats_add(&ex_stats, ms);
                ring_add(&ring, ms);
            } else {
                ex_stats.fail++;
            }
        }

        /* Periodic CPU work: window statistics. */
        window_stats(&ring, &mean, &sd);

        snprintf(line, sizeof line, "iter=%lu mean=%.2f sd=%.2f in_ok=%lu ex_ok=%lu\n",
                 iter, mean, sd, in_stats.ok, ex_stats.ok);
        append_reading(line);

        save_state(iter, &in_stats, &ex_stats, mean, sd);
        verify_state();

        /* Sleep, but never past the total run time. */
        elapsed = (now_ms() - start) / 1000.0;
        if (elapsed >= RUN_SECONDS) break;
        sleep_for = ITER_SLEEP_MS;
        if ((double)sleep_for / 1000.0 > RUN_SECONDS - elapsed) {
            sleep_for = (long)((RUN_SECONDS - elapsed) * 1000.0);
        }
        if (sleep_for > 0) sleep_ms(sleep_for);
    }

    unlink(READINGS_OLD_PATH);
    return 0;
}
