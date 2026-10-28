/*
 * iot_latency_probe.c
 *
 * Periodic network latency logger for an OpenWrt device. Measures TCP connect
 * and HTTP round-trip times to a fixed set of internal and external endpoints,
 * keeps rolling statistics, and persists readings and a small state file under
 * /tmp. Runs for about two minutes and exits with status 0.
 *
 * Build with the OpenWrt toolchain:
 *   $(TARGET_CC) -std=c99 -O2 -o iot_latency_probe iot_latency_probe.c
 */

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS         120
#define LOOP_PERIOD_SEC     5
#define CONNECT_TIMEOUT_MS  800
#define IO_TIMEOUT_SEC      2
#define HTTP_PORT           80
#define UDP_TELEMETRY_PORT  5514
#define MAX_SAMPLES         64
#define RESP_BUF_LEN        512
#define LOG_DIR             "/tmp/iotsense"
#define LOG_FILE            LOG_DIR "/readings.log"
#define LOG_BACKUP          LOG_DIR "/readings.log.1"
#define STATE_FILE          LOG_DIR "/state.dat"
#define LOG_ROTATE_BYTES    4096

typedef struct {
    double ms;
    int status;
    uint32_t digest;
} http_result;

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static double samples[MAX_SAMPLES];
static int sample_count = 0;
static int sample_next = 0;
static unsigned long total_iterations = 0;
static unsigned long total_ok = 0;
static unsigned long total_fail = 0;

static double mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1000000.0;
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

/* FNV-1a checksum, used for log digests and response fingerprints. */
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

static int ensure_dir(void)
{
    if (mkdir(LOG_DIR, 0755) == 0 || errno == EEXIST)
        return 0;
    return -1;
}

static void log_line(const char *fmt, ...)
{
    va_list ap;
    FILE *f;
    struct stat st;

    /* Rotate once the active log grows past the threshold. */
    if (stat(LOG_FILE, &st) == 0 && st.st_size >= LOG_ROTATE_BYTES)
        rename(LOG_FILE, LOG_BACKUP);

    f = fopen(LOG_FILE, "a");
    if (!f)
        return;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static unsigned long count_log_lines(void)
{
    FILE *f = fopen(LOG_FILE, "r");
    char buf[512];
    unsigned long n = 0;

    if (!f)
        return 0;
    while (fgets(buf, sizeof buf, f))
        n++;
    fclose(f);
    return n;
}

static void load_state(void)
{
    FILE *f = fopen(STATE_FILE, "r");
    unsigned long it = 0, ok = 0, bad = 0;

    if (!f)
        return;
    if (fscanf(f, "iterations=%lu ok=%lu fail=%lu", &it, &ok, &bad) == 3) {
        total_iterations = it;
        total_ok = ok;
        total_fail = bad;
    }
    fclose(f);
}

static void save_state(void)
{
    FILE *f = fopen(STATE_FILE, "w");

    if (!f)
        return;
    fprintf(f, "iterations=%lu ok=%lu fail=%lu\n", total_iterations, total_ok, total_fail);
    fclose(f);
}

static void add_sample(double ms)
{
    samples[sample_next] = ms;
    sample_next = (sample_next + 1) % MAX_SAMPLES;
    if (sample_count < MAX_SAMPLES)
        sample_count++;
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a;
    double y = *(const double *)b;
    return (x > y) - (x < y);
}

static void compute_stats(double *mn, double *mx, double *mean, double *sd, double *median)
{
    double tmp[MAX_SAMPLES];
    double sum = 0.0, var = 0.0;
    int i;
    int n = sample_count;

    if (n == 0) {
        *mn = *mx = *mean = *sd = *median = 0.0;
        return;
    }

    for (i = 0; i < n; i++)
        tmp[i] = samples[i];
    qsort(tmp, n, sizeof tmp[0], cmp_double);

    for (i = 0; i < n; i++)
        sum += tmp[i];
    *mean = sum / n;

    for (i = 0; i < n; i++) {
        double d = tmp[i] - *mean;
        var += d * d;
    }
    *sd = (n > 1) ? __builtin_sqrt(var / (n - 1)) : 0.0;

    *mn = tmp[0];
    *mx = tmp[n - 1];
    *median = (n % 2) ? tmp[n / 2] : (tmp[n / 2 - 1] + tmp[n / 2]) / 2.0;
}

static int build_sockaddr_v4(const char *ip, struct sockaddr_in *sin, uint16_t port)
{
    memset(sin, 0, sizeof *sin);
    sin->sin_family = AF_INET;
    sin->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sin->sin_addr) == 1 ? 0 : -1;
}

/* Non-blocking connect bounded by CONNECT_TIMEOUT_MS. Returns fd or -1. */
static int connect_timed(const struct sockaddr *sa, socklen_t salen)
{
    struct timeval tv;
    fd_set wfds;
    int fd, flags, rc, err = 0;
    socklen_t elen = sizeof err;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, salen);
    if (rc != 0) {
        if (errno != EINPROGRESS)
            goto fail;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = CONNECT_TIMEOUT_MS / 1000;
        tv.tv_usec = (CONNECT_TIMEOUT_MS % 1000) * 1000;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0)
            goto fail;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err != 0)
            goto fail;
    }

    /* Back to blocking mode with bounded send/receive timeouts. */
    fcntl(fd, F_SETFL, flags);
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;

fail:
    close(fd);
    return -1;
}

static double tcp_probe(const char *ip)
{
    struct sockaddr_in sin;
    double t0;
    int fd;

    if (build_sockaddr_v4(ip, &sin, HTTP_PORT) != 0)
        return -1.0;
    t0 = mono_ms();
    fd = connect_timed((struct sockaddr *)&sin, sizeof sin);
    if (fd < 0)
        return -1.0;
    close(fd);
    return mono_ms() - t0;
}

/* Sends a small GET request and reads a bounded amount of the response. */
static int http_get(const struct sockaddr *sa, socklen_t salen, const char *host, http_result *out)
{
    char req[256];
    char resp[RESP_BUF_LEN];
    size_t total = 0;
    double t0 = mono_ms();
    double deadline = t0 + 2.0 * IO_TIMEOUT_SEC * 1000.0;
    int fd, code = 0;
    ssize_t n;

    fd = connect_timed(sa, salen);
    if (fd < 0)
        return -1;

    snprintf(req, sizeof req,
             "GET / HTTP/1.1\r\nHost: %s\r\nUser-Agent: iotsense/1.0\r\nConnection: close\r\n\r\n",
             host);
    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    while (total < sizeof resp - 1 && mono_ms() < deadline) {
        n = recv(fd, resp + total, sizeof resp - 1 - total, 0);
        if (n <= 0)
            break;
        total += (size_t)n;
    }
    close(fd);
    if (total == 0)
        return -1;

    resp[total] = '\0';
    if (sscanf(resp, "HTTP/%*d.%*d %d", &code) != 1)
        code = 0;

    out->ms = mono_ms() - t0;
    out->status = code;
    out->digest = fnv1a(resp, total);
    return 0;
}

/* Fire-and-forget UDP telemetry datagram. */
static void send_telemetry(const char *ip, unsigned long seq, int ok, int fail)
{
    struct sockaddr_in sin;
    char msg[160];
    int fd;

    if (build_sockaddr_v4(ip, &sin, UDP_TELEMETRY_PORT) != 0)
        return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    snprintf(msg, sizeof msg, "dev=owrt-probe seq=%lu ok=%d fail=%d ts=%ld",
             seq, ok, fail, (long)time(NULL));
    sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sin, sizeof sin);
    close(fd);
}

static int resolve_timed(const char *host, struct addrinfo **res, double *ms)
{
    struct addrinfo hints;
    int rc;
    double t0 = mono_ms();

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    rc = getaddrinfo(host, "80", &hints, res);
    *ms = mono_ms() - t0;
    return rc;
}

int main(void)
{
    const size_t n_int = sizeof internal_hosts / sizeof internal_hosts[0];
    const size_t n_ext = sizeof external_hosts / sizeof external_hosts[0];
    double deadline_ms = mono_ms() + RUN_SECONDS * 1000.0;
    unsigned long seq = 0;
    size_t i;

    signal(SIGPIPE, SIG_IGN);
    if (ensure_dir() != 0)
        return 0;
    load_state();

    while (mono_ms() < deadline_ms) {
        int ok = 0, fail = 0;
        double mn, mx, mean, sd, median, dns_ms, remaining, pause_ms;
        uint32_t digest;
        http_result hr;
        struct sockaddr_in sin;
        struct addrinfo *res;

        seq++;
        total_iterations++;

        /* Internal targets: TCP connect, HTTP GET, UDP telemetry. */
        for (i = 0; i < n_int; i++) {
            double t = tcp_probe(internal_hosts[i]);
            if (t >= 0.0) {
                add_sample(t);
                ok++;
            } else {
                fail++;
            }

            if (build_sockaddr_v4(internal_hosts[i], &sin, HTTP_PORT) == 0 &&
                http_get((struct sockaddr *)&sin, sizeof sin, internal_hosts[i], &hr) == 0) {
                add_sample(hr.ms);
                ok++;
            } else {
                fail++;
            }

            send_telemetry(internal_hosts[i], seq, ok, fail);
        }

        /* External targets: DNS lookup, then HTTP GET on port 80. */
        for (i = 0; i < n_ext; i++) {
            res = NULL;
            if (resolve_timed(external_hosts[i], &res, &dns_ms) != 0 || res == NULL) {
                fail++;
                continue;
            }

            if (http_get(res->ai_addr, res->ai_addrlen, external_hosts[i], &hr) == 0) {
                add_sample(hr.ms);
                ok++;
                log_line("reading host=%s dns=%.2f http=%.2f status=%d digest=%08x",
                         external_hosts[i], dns_ms, hr.ms, hr.status, (unsigned)hr.digest);
            } else {
                fail++;
            }
            freeaddrinfo(res);
        }

        /* CPU work: statistics over the sample window plus a digest of it. */
        compute_stats(&mn, &mx, &mean, &sd, &median);
        digest = fnv1a(samples, (size_t)sample_count * sizeof samples[0]);

        total_ok += (unsigned long)ok;
        total_fail += (unsigned long)fail;

        log_line("iter=%lu seq=%lu ok=%d fail=%d min=%.2f max=%.2f mean=%.2f sd=%.2f median=%.2f digest=%08x",
                 total_iterations, seq, ok, fail, mn, mx, mean, sd, median, (unsigned)digest);

        if (total_iterations % 5 == 0)
            log_line("checkpoint iter=%lu log_lines=%lu", total_iterations, count_log_lines());
        if (total_iterations % 10 == 0)
            remove(LOG_BACKUP);

        save_state();

        remaining = deadline_ms - mono_ms();
        if (remaining <= 0.0)
            break;
        pause_ms = remaining < LOOP_PERIOD_SEC * 1000.0 ? remaining : LOOP_PERIOD_SEC * 1000.0;
        sleep_ms((long)pause_ms);
    }

    save_state();
    return 0;
}
