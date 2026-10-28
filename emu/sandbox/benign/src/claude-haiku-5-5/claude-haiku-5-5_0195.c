/*
 * iot_netmon.c - periodic network latency monitor for an OpenWrt IoT node.
 *
 * Every cycle it:
 *   - sends UDP telemetry datagrams to the internal endpoints,
 *   - attempts TCP connections to them and issues a short HTTP request,
 *   - resolves the external hosts and issues an HTTP GET on port 80,
 *   - appends samples to a log under /tmp, rotates it when it grows,
 *     re-reads and parses it to compute statistics, and keeps a small
 *     state file and a readings CSV.
 * All sockets use short timeouts. Runs for about RUN_SECONDS, then exits 0.
 *
 * Build (OpenWrt SDK / musl):
 *   $(TARGET_CC) -std=c99 -O2 -Wall -o iot_netmon iot_netmon.c
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS        120
#define ITER_SLEEP_SEC     5
#define CONNECT_TIMEOUT_MS 1500
#define IO_TIMEOUT_MS      1500
#define HTTP_BUF_SIZE      512
#define TELEMETRY_PORT     5140
#define WINDOW_SIZE        32
#define LOG_MAX_BYTES      8192
#define READINGS_EVERY     4

#define LOG_PATH         "/tmp/iot_netmon.log"
#define LOG_ROTATED_PATH "/tmp/iot_netmon.log.1"
#define STATE_PATH       "/tmp/iot_netmon.state"
#define READINGS_PATH    "/tmp/iot_netmon_readings.csv"

static const char *const internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
#define N_INTERNAL ((int)(sizeof internal_hosts / sizeof internal_hosts[0]))

static const char *const external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_EXTERNAL ((int)(sizeof external_hosts / sizeof external_hosts[0]))

typedef struct {
    long   samples;
    double min_ms;
    double max_ms;
    double sum_ms;
} lat_stat_t;

static double window_vals[WINDOW_SIZE];
static long   window_count;

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static void lat_add(lat_stat_t *s, double ms)
{
    if (s->samples == 0 || ms < s->min_ms) s->min_ms = ms;
    if (s->samples == 0 || ms > s->max_ms) s->max_ms = ms;
    s->sum_ms += ms;
    s->samples++;

    window_vals[window_count % WINDOW_SIZE] = ms;
    window_count++;
}

static void print_stat(const char *name, const lat_stat_t *s)
{
    if (s->samples == 0) {
        printf("%-16s no samples\n", name);
        return;
    }
    printf("%-16s n=%ld min=%.3f max=%.3f avg=%.3f ms\n",
           name, s->samples, s->min_ms, s->max_ms, s->sum_ms / s->samples);
}

static void window_stats(double *mean, double *var)
{
    long n = window_count < WINDOW_SIZE ? window_count : WINDOW_SIZE;
    double sum = 0.0, sq = 0.0;
    long k;

    for (k = 0; k < n; k++) sum += window_vals[k];
    *mean = n ? sum / n : 0.0;

    for (k = 0; k < n; k++) {
        double d = window_vals[k] - *mean;
        sq += d * d;
    }
    *var = n > 1 ? sq / (n - 1) : 0.0;
}

static uint32_t fnv1a(const void *data, size_t len)
{
    const unsigned char *p = data;
    uint32_t h = 2166136261u;

    while (len--) {
        h ^= *p++;
        h *= 16777619u;
    }
    return h;
}

static int append_line(const char *path, const char *line)
{
    FILE *f = fopen(path, "a");
    if (!f) return -1;
    fputs(line, f);
    fclose(f);
    return 0;
}

static void log_sample(const char *target, double ms, int status)
{
    char line[160];
    snprintf(line, sizeof line, "%ld %s %.3f %d\n",
             (long)time(NULL), target, ms, status);
    append_line(LOG_PATH, line);
}

static void rotate_log_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_MAX_BYTES) {
        remove(LOG_ROTATED_PATH);
        rename(LOG_PATH, LOG_ROTATED_PATH);
    }
}

/* Re-read the current log, checksum it and return the mean of parsed latencies. */
static uint32_t verify_log(double *mean_ms_out)
{
    FILE *f = fopen(LOG_PATH, "r");
    char line[256];
    uint32_t sum = 0;
    double total = 0.0;
    long n = 0;

    if (!f) {
        *mean_ms_out = -1.0;
        return 0;
    }

    while (fgets(line, sizeof line, f)) {
        char target[64];
        long ts;
        double ms;

        sum ^= fnv1a(line, strlen(line));
        if (sscanf(line, "%ld %63s %lf", &ts, target, &ms) == 3 && ms >= 0.0) {
            total += ms;
            n++;
        }
    }
    fclose(f);

    *mean_ms_out = n ? total / n : -1.0;
    return sum;
}

static long load_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    long v = 0;

    if (f) {
        if (fscanf(f, "%ld", &v) != 1) v = 0;
        fclose(f);
    }
    return v;
}

static void save_state(long v)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (f) {
        fprintf(f, "%ld\n", v);
        fclose(f);
    }
}

static void make_addr(const char *ip, int port, struct sockaddr_in *sin)
{
    memset(sin, 0, sizeof *sin);
    sin->sin_family = AF_INET;
    sin->sin_port = htons((uint16_t)port);
    inet_pton(AF_INET, ip, &sin->sin_addr);
}

static void send_telemetry(const struct sockaddr_in *dst, long seq, double cpu_ms)
{
    char msg[96];
    int n = snprintf(msg, sizeof msg,
                     "{\"seq\":%ld,\"cpu_ms\":%.3f,\"node\":\"gw-01\"}\n",
                     seq, cpu_ms);
    int fd;

    if (n <= 0) return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;
    (void)sendto(fd, msg, (size_t)n, 0, (const struct sockaddr *)dst, sizeof *dst);
    close(fd);
}

/* Non-blocking connect bounded by timeout_ms. Returns a connected fd or -1. */
static int connect_timeout(int family, const struct sockaddr *sa, socklen_t salen,
                           int timeout_ms, double *rtt_ms)
{
    double t0 = now_ms();
    int flags;
    int fd = socket(family, SOCK_STREAM, 0);

    if (fd < 0) return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, sa, salen) < 0) {
        struct pollfd pfd = { fd, POLLOUT, 0 };
        int err = 0;
        socklen_t el = sizeof err;

        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        if (poll(&pfd, 1, timeout_ms) <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    if (rtt_ms) *rtt_ms = now_ms() - t0;
    return fd;
}

static ssize_t send_all(int fd, const char *buf, size_t len, int timeout_ms)
{
    size_t off = 0;

    while (off < len) {
        struct pollfd pfd = { fd, POLLOUT, 0 };
        ssize_t n;

        if (poll(&pfd, 1, timeout_ms) <= 0) return -1;
        n = send(fd, buf + off, len - off, 0);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN) continue;
            return -1;
        }
        off += (size_t)n;
    }
    return (ssize_t)off;
}

static ssize_t recv_some(int fd, char *buf, size_t cap, int timeout_ms)
{
    size_t total = 0;

    while (total < cap - 1) {
        struct pollfd pfd = { fd, POLLIN, 0 };
        ssize_t n;

        if (poll(&pfd, 1, timeout_ms) <= 0) break;
        n = recv(fd, buf + total, cap - 1 - total, 0);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN) continue;
            break;
        }
        if (n == 0) break;
        total += (size_t)n;
    }
    buf[total] = '\0';
    return (ssize_t)total;
}

/* Sends a minimal HTTP/1.0 GET and returns the status code, or -1. */
static int http_get(int fd, const char *host, const char *path, char *body, size_t cap)
{
    char req[320];
    int code = -1;
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-netmon/1.0\r\n"
                     "Connection: close\r\n\r\n",
                     path, host);

    if (n <= 0 || (size_t)n >= sizeof req) return -1;
    if (send_all(fd, req, (size_t)n, IO_TIMEOUT_MS) < 0) return -1;

    recv_some(fd, body, cap, IO_TIMEOUT_MS);
    if (sscanf(body, "HTTP/%*d.%*d %d", &code) != 1) code = -1;
    return code;
}

int main(void)
{
    lat_stat_t int_stats[N_INTERNAL];
    lat_stat_t ext_stats[N_EXTERNAL];
    lat_stat_t dns_stats[N_EXTERNAL];
    double deadline;
    long seq;
    int i;

    memset(int_stats, 0, sizeof int_stats);
    memset(ext_stats, 0, sizeof ext_stats);
    memset(dns_stats, 0, sizeof dns_stats);

    signal(SIGPIPE, SIG_IGN);

    deadline = now_ms() + RUN_SECONDS * 1000.0;
    seq = load_state();

    while (now_ms() < deadline) {
        double iter_start = now_ms();
        int ok = 0;

        seq++;
        rotate_log_if_needed();

        /* Internal endpoints: UDP telemetry, TCP connect, short HTTP request */
        for (i = 0; i < N_INTERNAL; i++) {
            struct sockaddr_in tel, web;
            char body[HTTP_BUF_SIZE];
            double rtt = -1.0;
            int status = -1;
            int fd;

            make_addr(internal_hosts[i], TELEMETRY_PORT, &tel);
            make_addr(internal_hosts[i], 80, &web);
            send_telemetry(&tel, seq, now_ms() - iter_start);

            fd = connect_timeout(AF_INET, (const struct sockaddr *)&web, sizeof web,
                                 CONNECT_TIMEOUT_MS, &rtt);
            if (fd < 0) {
                log_sample(internal_hosts[i], -1.0, -1);
                continue;
            }

            status = http_get(fd, internal_hosts[i], "/status", body, sizeof body);
            close(fd);

            lat_add(&int_stats[i], rtt);
            log_sample(internal_hosts[i], rtt, status);
            ok++;
        }

        /* External hosts: DNS lookup, then HTTP GET on port 80 */
        for (i = 0; i < N_EXTERNAL && now_ms() < deadline; i++) {
            struct addrinfo hints, *res = NULL;
            char body[HTTP_BUF_SIZE];
            char tag[96];
            double t0 = now_ms();
            double dns_ms, rtt = -1.0;
            int status = -1;
            int fd;

            memset(&hints, 0, sizeof hints);
            hints.ai_family = AF_INET;
            hints.ai_socktype = SOCK_STREAM;

            if (getaddrinfo(external_hosts[i], "80", &hints, &res) != 0 || res == NULL) {
                log_sample(external_hosts[i], -1.0, -2);   /* -2: resolution failed */
                continue;
            }

            dns_ms = now_ms() - t0;
            lat_add(&dns_stats[i], dns_ms);
            snprintf(tag, sizeof tag, "dns:%s", external_hosts[i]);
            log_sample(tag, dns_ms, 0);

            fd = connect_timeout(res->ai_family, res->ai_addr, res->ai_addrlen,
                                 CONNECT_TIMEOUT_MS, &rtt);
            freeaddrinfo(res);

            if (fd < 0) {
                log_sample(external_hosts[i], -1.0, -1);
                continue;
            }

            status = http_get(fd, external_hosts[i], "/", body, sizeof body);
            close(fd);

            lat_add(&ext_stats[i], rtt);
            log_sample(external_hosts[i], rtt, status);
            ok++;
        }

        /* Per-cycle summary row (CPU work: rolling mean and variance) */
        {
            double mean, var;
            char row[128];

            window_stats(&mean, &var);
            snprintf(row, sizeof row, "%ld,%.3f,%.3f,%d\n", seq, mean, var, ok);
            append_line(READINGS_PATH, row);
        }

        /* Read the log back, checksum it and parse it */
        {
            double log_mean;
            uint32_t csum = verify_log(&log_mean);

            printf("cycle %ld: ok=%d log_mean=%.3f ms checksum=%08lx\n",
                   seq, ok, log_mean, (unsigned long)csum);
        }

        save_state(seq);

        /* Occasional cleanup of our own /tmp files */
        if (seq % READINGS_EVERY == 0)
            remove(READINGS_PATH);

        /* Sleep, clipped so the total run stays close to RUN_SECONDS */
        {
            double remaining = (deadline - now_ms()) / 1000.0;

            if (remaining <= 0.0) break;
            sleep(remaining < ITER_SLEEP_SEC ? (unsigned)remaining + 1u
                                             : (unsigned)ITER_SLEEP_SEC);
        }
    }

    printf("--- summary ---\n");
    for (i = 0; i < N_INTERNAL; i++)
        print_stat(internal_hosts[i], &int_stats[i]);
    for (i = 0; i < N_EXTERNAL; i++)
        print_stat(external_hosts[i], &ext_stats[i]);
    for (i = 0; i < N_EXTERNAL; i++)
        print_stat(external_hosts[i], &dns_stats[i]);

    return 0;
}
