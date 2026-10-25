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
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS       120
#define SLEEP_SECONDS     5
#define IO_TIMEOUT_SEC    2
#define TELEMETRY_PORT    9000
#define HTTP_PORT         "80"
#define TCP_PROBE_PORT    "80"
#define LOG_PATH          "/tmp/latency_probe.log"
#define LOG_OLD_PATH      "/tmp/latency_probe.log.1"
#define STATE_PATH        "/tmp/latency_probe.state"
#define SCRATCH_FMT       "/tmp/latency_probe_scratch_%d.tmp"
#define LOG_ROTATE_BYTES  (16L * 1024L)
#define RESP_CAP          1024
#define LINE_CAP          256

enum target_kind { KIND_INTERNAL, KIND_EXTERNAL };

struct target {
    const char *label;
    const char *addr;   /* IP literal or hostname */
    enum target_kind kind;
};

static const struct target targets[] = {
    { "int-172.50.0.1",    "172.50.0.1",    KIND_INTERNAL },
    { "int-172.50.0.2",    "172.50.0.2",    KIND_INTERNAL },
    { "int-192.168.1.1",   "192.168.1.1",   KIND_INTERNAL },
    { "ext-www.google.com", "www.google.com", KIND_EXTERNAL },
    { "ext-www.bing.com",   "www.bing.com",   KIND_EXTERNAL },
    { "ext-example.com",    "example.com",    KIND_EXTERNAL },
};
#define N_TARGETS (sizeof targets / sizeof targets[0])

static const char *udp_peers[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
#define N_UDP (sizeof udp_peers / sizeof udp_peers[0])

struct running {
    long n;
    double mean;
    double m2;
    double min;
    double max;
};

static void running_add(struct running *r, double x)
{
    double d;

    if (r->n == 0 || x < r->min)
        r->min = x;
    if (r->n == 0 || x > r->max)
        r->max = x;
    r->n++;
    d = x - r->mean;
    r->mean += d / (double)r->n;
    r->m2 += d * (x - r->mean);
}

static double running_variance(const struct running *r)
{
    return r->n > 1 ? r->m2 / (double)(r->n - 1) : 0.0;
}

static double now_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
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

static void set_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int write_all(int fd, const char *buf, size_t len)
{
    ssize_t n;

    while (len > 0) {
        n = write(fd, buf, len);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        buf += n;
        len -= (size_t)n;
    }
    return 0;
}

/* Resolves host (IP or name) and opens a TCP connection with timeouts. */
static int connect_tcp(const char *host, const char *port)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        set_timeouts(fd);
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

/* Returns connect latency in ms, or -1 on failure. */
static double tcp_probe(const char *addr)
{
    double t0 = now_ms();
    int fd = connect_tcp(addr, TCP_PROBE_PORT);

    if (fd < 0)
        return -1.0;
    close(fd);
    return now_ms() - t0;
}

/* Fire-and-forget UDP telemetry datagram. */
static int udp_send(const char *ip, const char *msg, int port)
{
    struct sockaddr_in sa;
    ssize_t n;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    set_timeouts(fd);

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    n = sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return n < 0 ? -1 : 0;
}

/*
 * Sends a simple HTTP/1.0 GET and reads the response into resp.
 * Returns total latency in ms (including DNS for hostnames), or -1.
 */
static double http_get(const char *host, const char *addr,
                       char *resp, size_t cap, int *status)
{
    char req[512];
    double t0 = now_ms();
    size_t used = 0;
    ssize_t n;
    int len, fd;

    *status = 0;
    fd = connect_tcp(addr, HTTP_PORT);
    if (fd < 0)
        return -1.0;

    len = snprintf(req, sizeof req,
                   "GET / HTTP/1.0\r\n"
                   "Host: %s\r\n"
                   "User-Agent: latency-probe/1.0\r\n"
                   "Connection: close\r\n\r\n",
                   host);
    if (len <= 0 || (size_t)len >= sizeof req ||
        write_all(fd, req, (size_t)len) < 0) {
        close(fd);
        return -1.0;
    }

    while (used + 1 < cap) {
        n = read(fd, resp + used, cap - used - 1);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        used += (size_t)n;
    }
    close(fd);
    resp[used] = '\0';

    if (used == 0)
        return -1.0;
    if (used > 12 && strncmp(resp, "HTTP/1.", 7) == 0)
        *status = atoi(resp + 9);
    return now_ms() - t0;
}

static void rotate_log_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_OLD_PATH);
        rename(LOG_PATH, LOG_OLD_PATH);
    }
}

static void append_log(long iter, const char *label, double tcp_ms,
                       double http_ms, int status, uint32_t sum)
{
    FILE *f = fopen(LOG_PATH, "a");

    if (f == NULL)
        return;
    fprintf(f, "%ld,%ld,%s,%.3f,%.3f,%d,%08x\n",
            iter, (long)time(NULL), label, tcp_ms, http_ms, status, sum);
    fclose(f);
}

static void append_summary(long iter, const char *label, const struct running *r)
{
    FILE *f = fopen(LOG_PATH, "a");

    if (f == NULL)
        return;
    fprintf(f, "%ld,%ld,summary,%s,n=%ld,mean=%.3f,var=%.3f,min=%.3f,max=%.3f\n",
            iter, (long)time(NULL), label, r->n, r->mean,
            running_variance(r), r->min, r->max);
    fclose(f);
}

/* Reads back the log and returns its line count. */
static int count_log_lines(void)
{
    FILE *f = fopen(LOG_PATH, "r");
    char line[LINE_CAP];
    int lines = 0;

    if (f == NULL)
        return 0;
    while (fgets(line, sizeof line, f) != NULL)
        lines++;
    fclose(f);
    return lines;
}

static long load_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    long it = 0;

    if (f != NULL) {
        if (fscanf(f, "iteration=%ld", &it) != 1)
            it = 0;
        fclose(f);
    }
    return it;
}

static void save_state(long iter, time_t start, int log_lines, uint32_t cpu_sum)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (f == NULL)
        return;
    fprintf(f, "iteration=%ld\nstarted=%ld\nupdated=%ld\nlog_lines=%d\ncpu=%08x\n",
            iter, (long)start, (long)time(NULL), log_lines, cpu_sum);
    fclose(f);
}

/* Small scratch file cycle under /tmp: write, read back, checksum, delete. */
static uint32_t scratch_round(long iter)
{
    char path[64];
    char buf[256];
    size_t got = 0;
    FILE *f;
    int i;

    snprintf(path, sizeof path, SCRATCH_FMT, (int)(iter % 4));
    f = fopen(path, "w");
    if (f != NULL) {
        for (i = 0; i < 8; i++)
            fprintf(f, "%ld,%d,%08x\n", iter, i,
                    (unsigned)iter * 2654435761u + (unsigned)i);
        fclose(f);
    }

    f = fopen(path, "r");
    if (f != NULL) {
        got = fread(buf, 1, sizeof buf, f);
        fclose(f);
    }

    if (iter % 4 == 3) {
        for (i = 0; i < 4; i++) {
            snprintf(path, sizeof path, SCRATCH_FMT, i);
            remove(path);
        }
    }
    return fnv1a(buf, got);
}

/* Simple CPU work: prime sieve plus a checksum over the sieve result. */
static uint32_t cpu_work(void)
{
    static unsigned char composite[4096];
    uint32_t sum = 0;
    unsigned i, j;

    memset(composite, 0, sizeof composite);
    for (i = 2; i < sizeof composite; i++) {
        if (composite[i])
            continue;
        sum = sum * 31u + i;
        for (j = i * i; j < sizeof composite; j += i)
            composite[j] = 1;
    }
    return sum;
}

int main(void)
{
    struct running stats[N_TARGETS];
    char resp[RESP_CAP];
    char msg[LINE_CAP];
    time_t start = time(NULL);
    long iteration = load_state();
    uint32_t cpu_sum = 0;
    int log_lines = 0;
    size_t t, u;

    memset(stats, 0, sizeof stats);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        iteration++;
        rotate_log_if_needed();

        /* UDP telemetry to internal peers. */
        for (u = 0; u < N_UDP; u++) {
            snprintf(msg, sizeof msg, "telemetry iter=%ld ts=%ld peer=%s",
                     iteration, (long)time(NULL), udp_peers[u]);
            udp_send(udp_peers[u], msg, TELEMETRY_PORT);
        }

        /* TCP attempt and HTTP GET per target; internal ones get TCP first. */
        for (t = 0; t < N_TARGETS; t++) {
            const struct target *tg = &targets[t];
            double tcp_ms = -1.0;
            double http_ms;
            uint32_t sum = 0;
            int status = 0;

            if (tg->kind == KIND_INTERNAL)
                tcp_ms = tcp_probe(tg->addr);

            http_ms = http_get(tg->addr, tg->addr, resp, sizeof resp, &status);
            if (http_ms >= 0.0) {
                sum = fnv1a(resp, strlen(resp));
                running_add(&stats[t], http_ms);
            }

            append_log(iteration, tg->label, tcp_ms, http_ms, status, sum);
            if (stats[t].n > 0)
                append_summary(iteration, tg->label, &stats[t]);
        }

        cpu_sum ^= cpu_work();
        cpu_sum ^= scratch_round(iteration);
        log_lines = count_log_lines();
        save_state(iteration, start, log_lines, cpu_sum);

        if (difftime(time(NULL), start) < RUN_SECONDS)
            sleep(SLEEP_SECONDS);
    }

    return 0;
}
