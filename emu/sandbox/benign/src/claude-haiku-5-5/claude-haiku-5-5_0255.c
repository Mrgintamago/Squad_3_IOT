/*
 * iot_latency_monitor.c
 * Periodic network latency monitor for an OpenWrt-based IoT gateway.
 * Build: gcc -std=c99 -Wall -O2 -o iot_latency_monitor iot_latency_monitor.c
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
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS      120
#define LOOP_SLEEP_MS    4000
#define CONNECT_TMO_MS   1000
#define IO_TMO_SEC       2
#define UDP_PORT         5005
#define HTTP_PORT        80
#define WORK_DIR         "/tmp/iot_telemetry"
#define LOG_PATH         WORK_DIR "/readings.log"
#define LOG_OLD_PATH     WORK_DIR "/readings.log.1"
#define STATE_PATH       WORK_DIR "/state.txt"
#define ROTATE_BYTES     8192
#define MAX_SAMPLES      64

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static double samples[MAX_SAMPLES];
static size_t n_samples = 0;
static unsigned long stat_count = 0;
static double stat_sum = 0.0, stat_min = 0.0, stat_max = 0.0;

/* ---------- small helpers ---------- */

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static uint32_t adler32(const void *data, size_t len)
{
    const unsigned char *p = data;
    uint32_t a = 1, b = 0;
    size_t i;
    for (i = 0; i < len; i++) {
        a = (a + p[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

static int cmp_double(const void *x, const void *y)
{
    double a = *(const double *)x, b = *(const double *)y;
    return (a > b) - (a < b);
}

static void record_sample(double ms)
{
    if (stat_count == 0 || ms < stat_min) stat_min = ms;
    if (stat_count == 0 || ms > stat_max) stat_max = ms;
    stat_sum += ms;
    stat_count++;
    samples[n_samples % MAX_SAMPLES] = ms;
    n_samples++;
}

static double median_latency(void)
{
    double tmp[MAX_SAMPLES];
    size_t n = n_samples < MAX_SAMPLES ? n_samples : MAX_SAMPLES;
    if (n == 0) return -1.0;
    memcpy(tmp, samples, n * sizeof(double));
    qsort(tmp, n, sizeof(double), cmp_double);
    return (n % 2) ? tmp[n / 2] : (tmp[n / 2 - 1] + tmp[n / 2]) / 2.0;
}

/* ---------- disk ---------- */

static void ensure_workdir(void)
{
    mkdir(WORK_DIR, 0755); /* EEXIST is fine */
}

static void log_line(const char *target, double ms, int status)
{
    FILE *fp = fopen(LOG_PATH, "a");
    if (!fp) return;
    fprintf(fp, "%ld %s %.2f %d\n", (long)time(NULL), target, ms, status);
    fclose(fp);
}

static unsigned count_log_lines(void)
{
    FILE *fp = fopen(LOG_PATH, "r");
    unsigned lines = 0;
    int c;
    if (!fp) return 0;
    while ((c = fgetc(fp)) != EOF)
        if (c == '\n') lines++;
    fclose(fp);
    return lines;
}

static int rotate_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) != 0) return 0;
    if (st.st_size < ROTATE_BYTES) return 0;
    return rename(LOG_PATH, LOG_OLD_PATH) == 0;
}

static int save_state(unsigned iter, double median, double mean, unsigned lines)
{
    char body[256];
    uint32_t sum;
    int len;
    FILE *fp;

    len = snprintf(body, sizeof body,
                   "iter=%u\nsamples=%lu\nmedian_ms=%.2f\nmean_ms=%.2f\nlog_lines=%u\n",
                   iter, stat_count, median, mean, lines);
    if (len < 0 || (size_t)len >= sizeof body) return -1;
    sum = adler32(body, (size_t)len);

    fp = fopen(STATE_PATH, "w");
    if (!fp) return -1;
    fprintf(fp, "%schecksum=%08lx\n", body, (unsigned long)sum);
    fclose(fp);
    return 0;
}

static int verify_state(void)
{
    char body[256];
    size_t n;
    char *p;
    uint32_t want, got;
    FILE *fp = fopen(STATE_PATH, "r");

    if (!fp) return -1;
    n = fread(body, 1, sizeof body - 1, fp);
    body[n] = '\0';
    fclose(fp);

    p = strstr(body, "checksum=");
    if (!p) return -1;
    want = (uint32_t)strtoul(p + 9, NULL, 16);
    got = adler32(body, (size_t)(p - body));
    return (got == want) ? 0 : -1;
}

/* ---------- network ---------- */

/* Non-blocking connect with a bounded wait. Returns a blocking fd or -1. */
static int connect_timeout(const struct sockaddr *sa, socklen_t salen, int timeout_ms)
{
    struct timeval tv;
    fd_set wfds;
    int fd, flags, rc, err;
    socklen_t elen = sizeof(err);

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, salen);
    if (rc < 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }
        err = 0;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

/* Sends one HTTP/1.0 GET; returns HTTP status code or -1 on failure. */
static int http_probe(const char *host, const struct sockaddr *sa, socklen_t salen,
                      double *latency_ms)
{
    char req[256];
    char resp[256];
    struct timeval tv;
    double t0, t1;
    ssize_t n;
    int fd, status = -1;

    t0 = now_ms();
    fd = connect_timeout(sa, salen, CONNECT_TMO_MS);
    if (fd < 0) return -1;

    tv.tv_sec = IO_TMO_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    snprintf(req, sizeof(req),
             "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
             "Connection: close\r\n\r\n", host);

    if (write(fd, req, strlen(req)) > 0) {
        n = read(fd, resp, sizeof(resp) - 1);
        if (n > 0) {
            t1 = now_ms();
            resp[n] = '\0';
            if (n >= 12 && strncmp(resp, "HTTP/", 5) == 0) {
                status = atoi(resp + 9);
                *latency_ms = t1 - t0;
            }
        }
    }

    close(fd);
    return status;
}

static void probe_addr(const char *label, const struct sockaddr *sa, socklen_t salen)
{
    double ms = -1.0;
    int st = http_probe(label, sa, salen, &ms);
    if (st > 0) {
        record_sample(ms);
        log_line(label, ms, st);
    } else {
        log_line(label, -1.0, -1);
    }
}

static void probe_internal(const char *ip)
{
    struct sockaddr_in sin;
    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_port = htons(HTTP_PORT);
    if (inet_pton(AF_INET, ip, &sin.sin_addr) != 1) return;
    probe_addr(ip, (const struct sockaddr *)&sin, sizeof(sin));
}

static void probe_external(const char *host)
{
    struct addrinfo hints, *res = NULL, *ai;
    double ms = -1.0;
    int st = -1, rc;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL) {
        log_line(host, -1.0, -1);
        return;
    }

    for (ai = res; ai != NULL && st <= 0; ai = ai->ai_next)
        st = http_probe(host, ai->ai_addr, ai->ai_addrlen, &ms);

    freeaddrinfo(res);

    if (st > 0) {
        record_sample(ms);
        log_line(host, ms, st);
    } else {
        log_line(host, -1.0, -1);
    }
}

static void send_udp_telemetry(unsigned seq)
{
    char buf[128];
    struct sockaddr_in sin;
    size_t i;
    int fd, len;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;

    len = snprintf(buf, sizeof buf, "{\"dev\":\"gw-01\",\"seq\":%u,\"t\":%ld}",
                   seq, (long)time(NULL));

    for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
        memset(&sin, 0, sizeof(sin));
        sin.sin_family = AF_INET;
        sin.sin_port = htons(UDP_PORT);
        if (inet_pton(AF_INET, internal_hosts[i], &sin.sin_addr) != 1) continue;
        sendto(fd, buf, (size_t)len, 0, (const struct sockaddr *)&sin, sizeof(sin));
    }

    close(fd);
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    unsigned iter = 0;
    unsigned rotations = 0;
    size_t i;

    signal(SIGPIPE, SIG_IGN);
    ensure_workdir();

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        double median, mean, remaining;
        unsigned lines;

        iter++;

        send_udp_telemetry(iter);

        for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++)
            probe_internal(internal_hosts[i]);

        for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++)
            probe_external(external_hosts[i]);

        median = median_latency();
        mean = stat_count ? stat_sum / (double)stat_count : 0.0;

        lines = count_log_lines();
        if (rotate_if_needed()) {
            rotations++;
            if (rotations % 2 == 0)
                unlink(LOG_OLD_PATH);
        }

        if (save_state(iter, median, mean, lines) != 0)
            log_line("state_write", -1.0, -1);
        if (verify_state() != 0)
            log_line("state_verify", -1.0, -1);

        remaining = RUN_SECONDS - difftime(time(NULL), start);
        if (remaining <= 0)
            break;
        sleep_ms((remaining * 1000.0 < LOOP_SLEEP_MS) ? (long)(remaining * 1000.0)
                                                      : LOOP_SLEEP_MS);
    }

    return 0;
}
