/*
 * iot_latency_monitor.c
 * Periodic network latency and telemetry monitor for OpenWrt (musl, C99).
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

#define RUN_SECONDS        120
#define LOOP_PAUSE_SEC     5
#define CONNECT_TIMEOUT_MS 1500
#define IO_TIMEOUT_MS      1500
#define TELEMETRY_PORT     5514
#define HTTP_PORT          "80"
#define MAX_SAMPLES        16
#define ROTATE_BYTES       16384
#define FNV_OFFSET         2166136261u

#define LOG_DIR    "/tmp/iot_telemetry"
#define LOG_FILE   LOG_DIR "/readings.log"
#define OLD_LOG    LOG_DIR "/readings.log.1"
#define SCRATCH    LOG_DIR "/scratch.tmp"
#define STATE_FILE LOG_DIR "/state.dat"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    int      ok;
    int      http_status;
    double   connect_ms;
    double   total_ms;
    size_t   bytes;
    uint32_t checksum;
} probe_t;

typedef struct {
    unsigned long total;
    unsigned long failed;
    unsigned long ok_n;
    double        min_ms;
    double        max_ms;
    double        sum_ms;
    double        sumsq_ms;
} stats_t;

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1000000.0;
}

static uint32_t fnv1a(const void *data, size_t len, uint32_t h)
{
    const unsigned char *p = data;
    for (size_t i = 0; i < len; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static double sqrt_newton(double x)
{
    if (x <= 0.0)
        return 0.0;
    double g = x > 1.0 ? x / 2.0 : 1.0;
    for (int i = 0; i < 30; i++)
        g = 0.5 * (g + x / g);
    return g;
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a;
    double y = *(const double *)b;
    return (x > y) - (x < y);
}

static int wait_writable(int fd, int timeout_ms)
{
    fd_set wfds;
    struct timeval tv;
    FD_ZERO(&wfds);
    FD_SET(fd, &wfds);
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;

    int r = select(fd + 1, NULL, &wfds, NULL, &tv);
    if (r <= 0)
        return -1;

    int err = 0;
    socklen_t len = sizeof err;
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0 || err != 0)
        return -1;
    return 0;
}

static int connect_timed(const struct addrinfo *ai, int timeout_ms)
{
    int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0 && wait_writable(fd, timeout_ms) < 0) {
        close(fd);
        return -1;
    }

    fcntl(fd, F_SETFL, flags);

    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_MS / 1000;
    tv.tv_usec = (IO_TIMEOUT_MS % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

static int http_get(int fd, const char *host, char *buf, size_t cap, int *status)
{
    char req[256];
    int n = snprintf(req, sizeof req,
                     "GET / HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: iot-telemetry/1.2\r\nConnection: close\r\n\r\n",
                     host);
    if (n <= 0 || (size_t)n >= sizeof req)
        return -1;
    if (send(fd, req, (size_t)n, 0) != n)
        return -1;

    size_t total = 0;
    ssize_t r;
    while (total + 1 < cap &&
           (r = recv(fd, buf + total, cap - 1 - total, 0)) > 0)
        total += (size_t)r;
    buf[total] = '\0';

    *status = 0;
    if (total > 12 && strncmp(buf, "HTTP/", 5) == 0)
        *status = atoi(buf + 9);
    return (int)total;
}

static int probe_host(const char *host, probe_t *out)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;

    memset(out, 0, sizeof *out);
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, HTTP_PORT, &hints, &res) != 0 || res == NULL)
        return -1;

    double t0 = now_ms();
    int fd = connect_timed(res, CONNECT_TIMEOUT_MS);
    out->connect_ms = now_ms() - t0;

    if (fd >= 0) {
        char buf[1024];
        out->ok = 1;
        int n = http_get(fd, host, buf, sizeof buf, &out->http_status);
        if (n > 0) {
            out->bytes = (size_t)n;
            out->checksum = fnv1a(buf, (size_t)n, FNV_OFFSET);
        }
        out->total_ms = now_ms() - t0;
        close(fd);
    }

    freeaddrinfo(res);
    return out->ok ? 0 : -1;
}

static void send_telemetry(const char *ip, const char *payload)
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

static void stats_add(stats_t *s, const probe_t *p)
{
    s->total++;
    if (!p->ok) {
        s->failed++;
        return;
    }
    double v = p->connect_ms;
    s->ok_n++;
    if (s->ok_n == 1 || v < s->min_ms)
        s->min_ms = v;
    if (s->ok_n == 1 || v > s->max_ms)
        s->max_ms = v;
    s->sum_ms += v;
    s->sumsq_ms += v * v;
}

static void log_probe(int iter, const char *host, const probe_t *p)
{
    FILE *f = fopen(LOG_FILE, "a");
    if (!f)
        return;
    fprintf(f, "iter=%d host=%s ok=%d conn_ms=%.2f total_ms=%.2f http=%d bytes=%lu crc=%08lx\n",
            iter, host, p->ok, p->connect_ms, p->total_ms, p->http_status,
            (unsigned long)p->bytes, (unsigned long)p->checksum);
    fclose(f);
}

static void log_summary(int iter, const stats_t *cum, uint32_t crc_back,
                        double *samples, size_t n)
{
    qsort(samples, n, sizeof samples[0], cmp_double);

    double median = 0.0;
    if (n > 0)
        median = (n % 2) ? samples[n / 2]
                         : (samples[n / 2 - 1] + samples[n / 2]) / 2.0;

    double mean = cum->ok_n ? cum->sum_ms / (double)cum->ok_n : 0.0;
    double var = 0.0;
    if (cum->ok_n > 1)
        var = (cum->sumsq_ms - cum->sum_ms * cum->sum_ms / (double)cum->ok_n)
              / (double)(cum->ok_n - 1);
    if (var < 0.0)
        var = 0.0;

    FILE *f = fopen(LOG_FILE, "a");
    if (!f)
        return;
    fprintf(f,
            "SUMMARY iter=%d probes=%lu failed=%lu median_ms=%.2f mean_ms=%.2f "
            "stddev_ms=%.2f min_ms=%.2f max_ms=%.2f readback_crc=%08lx\n",
            iter, cum->total, cum->failed, median, mean, sqrt_newton(var),
            cum->min_ms, cum->max_ms, (unsigned long)crc_back);
    fclose(f);
}

static uint32_t read_back_checksum(void)
{
    char buf[512];
    size_t n;
    uint32_t h = FNV_OFFSET;
    FILE *f = fopen(LOG_FILE, "r");
    if (!f)
        return 0;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        h = fnv1a(buf, n, h);
    fclose(f);
    return h;
}

static void maybe_rotate(void)
{
    struct stat st;
    if (stat(LOG_FILE, &st) == 0 && st.st_size > ROTATE_BYTES) {
        unlink(OLD_LOG);
        rename(LOG_FILE, OLD_LOG);
    }
}

static int load_state(void)
{
    int iter = 0;
    FILE *f = fopen(STATE_FILE, "r");
    if (!f)
        return 0;
    if (fscanf(f, "iteration=%d", &iter) != 1)
        iter = 0;
    fclose(f);
    return iter;
}

static void save_state(int iter, const stats_t *st)
{
    FILE *f = fopen(SCRATCH, "w");
    if (!f)
        return;
    fprintf(f, "iteration=%d\nprobes=%lu\nfailed=%lu\n",
            iter, st->total, st->failed);
    fclose(f);
    rename(SCRATCH, STATE_FILE);
}

int main(void)
{
    time_t start = time(NULL);
    int iter;
    stats_t cum;
    double samples[MAX_SAMPLES];

    signal(SIGPIPE, SIG_IGN);
    memset(&cum, 0, sizeof cum);
    mkdir(LOG_DIR, 0755);
    iter = load_state();

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        size_t nsamp = 0;
        iter++;

        /* Internal endpoints: UDP telemetry datagram, then TCP + HTTP probe. */
        for (size_t i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
            char payload[128];
            probe_t p;

            snprintf(payload, sizeof payload, "IOTMON seq=%d dev=%s ts=%ld\n",
                     iter, internal_hosts[i], (long)time(NULL));
            send_telemetry(internal_hosts[i], payload);

            probe_host(internal_hosts[i], &p);
            stats_add(&cum, &p);
            if (p.ok && nsamp < MAX_SAMPLES)
                samples[nsamp++] = p.connect_ms;
            log_probe(iter, internal_hosts[i], &p);
        }

        /* External hosts: DNS resolution, then TCP + HTTP GET on port 80. */
        for (size_t i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
            probe_t p;

            probe_host(external_hosts[i], &p);
            stats_add(&cum, &p);
            if (p.ok && nsamp < MAX_SAMPLES)
                samples[nsamp++] = p.connect_ms;
            log_probe(iter, external_hosts[i], &p);
        }

        /* Read back the log, compute per-iteration statistics, rotate, persist state. */
        uint32_t crc_back = read_back_checksum();
        log_summary(iter, &cum, crc_back, samples, nsamp);
        maybe_rotate();
        save_state(iter, &cum);

        double elapsed = difftime(time(NULL), start);
        if (elapsed >= RUN_SECONDS)
            break;

        unsigned left = (unsigned)(RUN_SECONDS - elapsed);
        sleep(left < LOOP_PAUSE_SEC ? left : LOOP_PAUSE_SEC);
    }

    return 0;
}
