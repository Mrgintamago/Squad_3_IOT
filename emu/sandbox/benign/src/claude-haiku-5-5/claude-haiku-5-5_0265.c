#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>

#define RUN_SECONDS       120
#define IO_TIMEOUT_MS    2000
#define LOG_PATH         "/tmp/telemetry.log"
#define LOG_OLD_PATH     "/tmp/telemetry.log.1"
#define STATE_PATH       "/tmp/telemetry.state"
#define LOG_ROTATE_BYTES 4096
#define READ_BUF         512
#define SEED             UINT64_C(0xc45d2f4a8f9b)

typedef struct {
    unsigned long n;
    double mean, m2, min, max;
} stats_t;

/* ---------- time helpers ---------- */

static double now_ms(void)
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

static uint64_t xorshift64(uint64_t *s)
{
    uint64_t x = *s;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    *s = x;
    return x;
}

/* ---------- socket helpers (all bounded by IO_TIMEOUT_MS) ---------- */

static int wait_ready(int fd, int writing)
{
    fd_set set;
    struct timeval tv;

    FD_ZERO(&set);
    FD_SET(fd, &set);
    tv.tv_sec = IO_TIMEOUT_MS / 1000;
    tv.tv_usec = (IO_TIMEOUT_MS % 1000) * 1000;
    return select(fd + 1,
                  writing ? NULL : &set,
                  writing ? &set : NULL,
                  NULL, &tv) > 0;
}

static int connect_nb(const struct sockaddr *sa, socklen_t salen)
{
    int fd, flags, err = 0;
    socklen_t elen = sizeof err;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, sa, salen) == 0)
        return fd;
    if (errno != EINPROGRESS || !wait_ready(fd, 1)) {
        close(fd);
        return -1;
    }
    getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
    if (err != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/* TCP connection attempt to an internal address. */
static int tcp_probe(const char *ip, unsigned short port, double *elapsed)
{
    struct sockaddr_in sa;
    double t0 = now_ms();
    int fd;

    *elapsed = -1.0;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = connect_nb((struct sockaddr *)&sa, sizeof sa);
    *elapsed = now_ms() - t0;
    if (fd < 0)
        return -1;
    close(fd);
    return 0;
}

/* Fire-and-forget UDP telemetry datagram. */
static void udp_telemetry(const char *ip, unsigned short port, const char *payload)
{
    struct sockaddr_in sa;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        (void)sendto(fd, payload, strlen(payload), 0,
                     (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/* Minimal HTTP/1.0 GET on port 80. Returns 0 if a status line was received. */
static int http_get(const char *host, const char *path, int *status, double *elapsed)
{
    struct addrinfo hints, *res = NULL;
    char req[512], resp[READ_BUF];
    size_t resp_len = 0, sent = 0, reqlen;
    ssize_t n;
    int fd;
    double t0 = now_ms();

    *status = 0;
    *elapsed = -1.0;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    /* getaddrinfo uses the resolver's own timeouts; no indefinite blocking. */
    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return -1;

    fd = connect_nb(res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);
    if (fd < 0) {
        *elapsed = now_ms() - t0;
        return -1;
    }

    reqlen = (size_t)snprintf(req, sizeof req,
        "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: telemetry-agent/1.0\r\n"
        "Connection: close\r\n\r\n", path, host);

    while (sent < reqlen) {
        if (!wait_ready(fd, 1))
            break;
        n = send(fd, req + sent, reqlen - sent, 0);
        if (n <= 0)
            break;
        sent += (size_t)n;
    }

    while (sent == reqlen && resp_len < sizeof resp - 1) {
        if (!wait_ready(fd, 0))
            break;
        n = recv(fd, resp + resp_len, sizeof resp - 1 - resp_len, 0);
        if (n <= 0)
            break;
        resp_len += (size_t)n;
    }
    resp[resp_len] = '\0';
    close(fd);

    *elapsed = now_ms() - t0;
    if (strncmp(resp, "HTTP/", 5) == 0) {
        char *sp = strchr(resp, ' ');
        if (sp)
            *status = atoi(sp + 1);
    }
    return (*status > 0) ? 0 : -1;
}

/* DNS resolution timing for an external host. */
static int dns_lookup(const char *host, double *elapsed)
{
    struct addrinfo hints, *res = NULL;
    double t0 = now_ms();
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    rc = getaddrinfo(host, NULL, &hints, &res);
    *elapsed = now_ms() - t0;
    if (res)
        freeaddrinfo(res);
    return rc == 0 ? 0 : -1;
}

/* ---------- statistics and logging ---------- */

static void stats_add(stats_t *s, double x)
{
    double d;

    if (s->n == 0)
        s->min = s->max = x;
    if (x < s->min)
        s->min = x;
    if (x > s->max)
        s->max = x;

    s->n++;
    d = x - s->mean;
    s->mean += d / (double)s->n;
    s->m2 += d * (x - s->mean);
}

static void record(stats_t *st, unsigned long iter, const char *kind,
                   const char *target, double lat, int ok)
{
    char line[256];
    FILE *f;

    snprintf(line, sizeof line,
             "ts=%ld iter=%lu kind=%s target=%s lat=%.2f ok=%d\n",
             (long)time(NULL), iter, kind, target, lat, ok);

    f = fopen(LOG_PATH, "a");
    if (f) {
        fputs(line, f);
        fclose(f);
    }
    if (ok && lat >= 0.0)
        stats_add(st, lat);
}

static void rotate_if_needed(void)
{
    struct stat sb;

    if (stat(LOG_PATH, &sb) == 0 && sb.st_size > LOG_ROTATE_BYTES) {
        unlink(LOG_OLD_PATH);
        rename(LOG_PATH, LOG_OLD_PATH);
    }
}

static uint32_t fnv1a(const char *s, size_t n)
{
    uint32_t h = 2166136261u;
    size_t i;

    for (i = 0; i < n; i++) {
        h ^= (unsigned char)s[i];
        h *= 16777619u;
    }
    return h;
}

/* Read the log back, parse latency values, and checksum the contents. */
static void read_back(stats_t *st, unsigned long iter, uint32_t *crc_out)
{
    static char buf[8192];
    FILE *f;
    size_t n = 0;
    int count = 0;
    double sum = 0.0;
    char *q;

    f = fopen(LOG_PATH, "r");
    if (f) {
        n = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
    }
    buf[n] = '\0';

    for (q = strstr(buf, "lat="); q; q = strstr(q + 4, "lat=")) {
        sum += strtod(q + 4, NULL);
        count++;
    }

    *crc_out = fnv1a(buf, n);
    printf("iter %lu: lines=%d avg_lat=%.2f ms crc=%08lx mean=%.2f var=%.2f\n",
           iter, count, count ? sum / count : 0.0,
           (unsigned long)*crc_out, st->mean,
           st->n > 1 ? st->m2 / (double)st->n : 0.0);
    fflush(stdout);
}

static unsigned long load_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned long v = 0;

    if (f) {
        if (fscanf(f, "%lu", &v) != 1)
            v = 0;
        fclose(f);
    }
    return v;
}

static void save_state(unsigned long iter, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (f) {
        fprintf(f, "%lu %08lx\n", iter, (unsigned long)crc);
        fclose(f);
    }
}

/* ---------- one measurement cycle ---------- */

static void run_iteration(unsigned long iter, stats_t *st)
{
    static const char *internal_ips[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
    static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};
    char payload[128];
    double lat = -1.0;
    int status = 0, ok;
    size_t i;

    for (i = 0; i < sizeof internal_ips / sizeof internal_ips[0]; i++) {
        snprintf(payload, sizeof payload,
                 "{\"dev\":\"gw\",\"iter\":%lu,\"seq\":%zu}", iter, i);
        udp_telemetry(internal_ips[i], 9999, payload);

        ok = (tcp_probe(internal_ips[i], 8080, &lat) == 0);
        record(st, iter, "tcp", internal_ips[i], lat, ok);

        ok = (http_get(internal_ips[i], "/status", &status, &lat) == 0);
        record(st, iter, "http-int", internal_ips[i], lat, ok);
    }

    for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
        ok = (dns_lookup(external_hosts[i], &lat) == 0);
        record(st, iter, "dns", external_hosts[i], lat, ok);

        ok = (http_get(external_hosts[i], "/", &status, &lat) == 0);
        record(st, iter, "http-ext", external_hosts[i], lat, ok);
    }
}

/* ---------- main loop ---------- */

int main(void)
{
    double start = now_ms();
    double limit = RUN_SECONDS * 1000.0;
    double remaining;
    unsigned long iter = load_state();
    stats_t st;
    uint64_t rng = SEED ^ (uint64_t)time(NULL);
    uint32_t crc = 0;
    long sleep_for;

    memset(&st, 0, sizeof st);
    if (rng == 0)
        rng = 1;

    while (now_ms() - start < limit) {
        iter++;
        run_iteration(iter, &st);

        rotate_if_needed();
        if (iter % 7 == 0)
            unlink(LOG_OLD_PATH);

        read_back(&st, iter, &crc);
        save_state(iter, crc);

        remaining = limit - (now_ms() - start);
        if (remaining <= 0)
            break;

        sleep_for = 3000 + (long)(xorshift64(&rng) % 3000);
        if (sleep_for > remaining)
            sleep_for = (long)remaining;
        sleep_ms(sleep_for);
    }

    return 0;
}
