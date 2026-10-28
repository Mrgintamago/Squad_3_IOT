/* telemetry_probe.c - periodic network latency sampler for embedded Linux (OpenWrt, musl) */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS         120
#define ITER_SLEEP_MS      5000
#define IO_TIMEOUT_MS      1500
#define TELEMETRY_PORT     9000
#define TCP_PROBE_PORT     8080
#define HTTP_PORT            80
#define LOG_PATH   "/tmp/telemetry.log"
#define LOG_BAK    "/tmp/telemetry.log.1"
#define READINGS   "/tmp/telemetry_readings.dat"
#define STATE_FILE "/tmp/telemetry_state.cfg"
#define LOG_ROTATE_BYTES  4096L
#define MAX_SAMPLES        256
#define RESP_LIMIT        4096
#define RESP_CHUNK         512
#define VARIATION_SEED "feeb197abe22"

typedef struct {
    int n;
    double min, max, mean, var;
} stats_t;

static const char *internal_hosts[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};

static uint64_t g_rng = 0;
static int g_samples = 0;

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1000000.0;
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    if (ms <= 0)
        return;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static void rng_seed_from_hex(const char *hex)
{
    g_rng = strtoull(hex, NULL, 16);
    if (g_rng == 0)
        g_rng = 0x9E3779B97F4A7C15ULL;
}

static uint32_t rng_next(void)
{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 7;
    g_rng ^= g_rng << 17;
    return (uint32_t)(g_rng & 0xffffffffu);
}

static uint32_t fletcher32(const unsigned char *data, size_t len)
{
    uint32_t s1 = 0, s2 = 0;
    size_t i;
    for (i = 0; i < len; i++) {
        s1 = (s1 + data[i]) % 65535u;
        s2 = (s2 + s1) % 65535u;
    }
    return (s2 << 16) | s1;
}

/* ---------- local files (all under /tmp) ---------- */

static void rotate_log_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        unlink(LOG_BAK);
        rename(LOG_PATH, LOG_BAK);
    }
}

static void log_line(const char *msg)
{
    char line[256];
    int n, fd;
    time_t t = time(NULL);

    rotate_log_if_needed();
    n = snprintf(line, sizeof line, "%ld %s\n", (long)t, msg);
    if (n <= 0)
        return;
    if ((size_t)n >= sizeof line)
        n = (int)sizeof line - 1;

    fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0)
        return;
    if (write(fd, line, (size_t)n) < 0) {
        /* ignore write errors; logging is best effort */
    }
    close(fd);
}

static void readings_append(const char *host, double ms)
{
    FILE *f;

    if (g_samples >= MAX_SAMPLES) {
        unlink(READINGS);
        g_samples = 0;
    }
    f = fopen(READINGS, "a");
    if (!f)
        return;
    fprintf(f, "%s %.2f\n", host, ms);
    fclose(f);
    g_samples++;
}

static stats_t readings_stats(void)
{
    static double vals[MAX_SAMPLES];
    char host[64];
    double v, sum = 0.0, sq = 0.0;
    stats_t s;
    int n = 0, i;
    FILE *f;

    memset(&s, 0, sizeof s);
    f = fopen(READINGS, "r");
    if (!f)
        return s;
    while (n < MAX_SAMPLES && fscanf(f, "%63s %lf", host, &v) == 2)
        vals[n++] = v;
    fclose(f);

    if (n == 0)
        return s;

    s.n = n;
    s.min = s.max = vals[0];
    for (i = 0; i < n; i++) {
        sum += vals[i];
        if (vals[i] < s.min)
            s.min = vals[i];
        if (vals[i] > s.max)
            s.max = vals[i];
    }
    s.mean = sum / n;
    for (i = 0; i < n; i++)
        sq += (vals[i] - s.mean) * (vals[i] - s.mean);
    s.var = sq / n;
    return s;
}

static void write_state(int iter, uint32_t csum, const stats_t *s)
{
    FILE *f = fopen(STATE_FILE, "w");
    if (!f)
        return;
    fprintf(f, "iterations=%d\nchecksum=%08lx\nsamples=%d\nmean_ms=%.2f\nvar_ms2=%.2f\n",
            iter, (unsigned long)csum, s->n, s->mean, s->var);
    fclose(f);
}

/* ---------- networking (all with short timeouts) ---------- */

static int set_nonblock(int fd, int on)
{
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl < 0)
        return -1;
    return fcntl(fd, F_SETFL, on ? (fl | O_NONBLOCK) : (fl & ~O_NONBLOCK));
}

static void set_io_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_MS / 1000;
    tv.tv_usec = (IO_TIMEOUT_MS % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int ms)
{
    fd_set wfds;
    struct timeval tv;
    int err = 0, r;
    socklen_t elen = sizeof err;

    set_nonblock(fd, 1);
    r = connect(fd, sa, len);
    if (r == 0) {
        set_nonblock(fd, 0);
        return 0;
    }
    if (errno != EINPROGRESS)
        return -1;

    FD_ZERO(&wfds);
    FD_SET(fd, &wfds);
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    r = select(fd + 1, NULL, &wfds, NULL, &tv);
    if (r <= 0)
        return -1;
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0)
        return -1;

    set_nonblock(fd, 0);
    return 0;
}

static void udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static int tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd, ok;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return -1;
    }
    ok = connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, IO_TIMEOUT_MS);
    close(fd);
    return ok;
}

static int open_tcp_to(const char *host, int port)
{
    struct addrinfo hints, *res, *ai;
    char portstr[8];
    int fd = -1;

    snprintf(portstr, sizeof portstr, "%d", port);
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, portstr, &hints, &res) != 0)
        return -1;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        set_io_timeouts(fd);
        if (connect_timeout(fd, ai->ai_addr, ai->ai_addrlen, IO_TIMEOUT_MS) == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

/* Returns round-trip latency in ms, or -1.0 on failure. */
static double http_get(const char *host, uint32_t *csum)
{
    char req[320];
    char buf[RESP_CHUNK];
    double t0 = now_ms();
    ssize_t n;
    size_t total = 0;
    int fd;

    fd = open_tcp_to(host, HTTP_PORT);
    if (fd < 0)
        return -1.0;

    snprintf(req, sizeof req,
             "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: telemetry-probe/1.0\r\n"
             "Connection: close\r\n\r\n", host);
    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1.0;
    }

    while ((n = recv(fd, buf, sizeof buf, 0)) > 0) {
        total += (size_t)n;
        if (csum)
            *csum ^= fletcher32((const unsigned char *)buf, (size_t)n);
        if (total > RESP_LIMIT)
            break;
    }
    close(fd);

    return total > 0 ? now_ms() - t0 : -1.0;
}

/* ---------- main loop ---------- */

int main(void)
{
    const double t_start = now_ms();
    uint32_t csum = 0;
    int iter = 0;
    size_t i;
    stats_t stats;
    char msg[192];

    rng_seed_from_hex(VARIATION_SEED);

    for (;;) {
        double elapsed = (now_ms() - t_start) / 1000.0;
        double ms;
        long remain_ms;

        if (elapsed >= RUN_SECONDS)
            break;
        iter++;

        /* internal targets: UDP telemetry, TCP probe, HTTP request */
        for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
            char payload[96];
            snprintf(payload, sizeof payload,
                     "{\"dev\":\"gw\",\"it\":%d,\"seq\":%u}",
                     iter, (unsigned)(rng_next() % 100000u));
            udp_telemetry(internal_hosts[i], payload);
            tcp_probe(internal_hosts[i], TCP_PROBE_PORT);

            ms = http_get(internal_hosts[i], &csum);
            if (ms >= 0.0)
                readings_append(internal_hosts[i], ms);
        }

        /* external targets: DNS lookup + HTTP GET */
        for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
            ms = http_get(external_hosts[i], &csum);
            if (ms >= 0.0)
                readings_append(external_hosts[i], ms);
        }

        /* local processing: statistics over stored readings */
        stats = readings_stats();
        snprintf(msg, sizeof msg,
                 "iter=%d samples=%d mean=%.2f min=%.2f max=%.2f csum=%08lx",
                 iter, stats.n, stats.mean, stats.min, stats.max, (unsigned long)csum);
        log_line(msg);
        write_state(iter, csum, &stats);

        /* sleep, but never past the total run budget */
        elapsed = (now_ms() - t_start) / 1000.0;
        remain_ms = (long)((RUN_SECONDS - elapsed) * 1000.0);
        if (remain_ms > ITER_SLEEP_MS)
            remain_ms = ITER_SLEEP_MS;
        sleep_ms(remain_ms);
    }

    stats = readings_stats();
    write_state(iter, csum, &stats);
    log_line("run complete");
    return 0;
}
