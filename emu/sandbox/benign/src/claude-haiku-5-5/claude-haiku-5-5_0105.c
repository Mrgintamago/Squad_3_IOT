#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS          120
#define ITER_SLEEP_SEC       5
#define CONNECT_TIMEOUT_MS   1000
#define IO_TIMEOUT_SEC       2
#define UDP_PORT             9999
#define DATA_DIR             "/tmp/iot_telemetry"
#define LOG_FILE             DATA_DIR "/readings.log"
#define STATE_FILE           DATA_DIR "/state.dat"
#define ROTATE_BYTES         4096
#define MAX_SAMPLES          16
#define VARIATION_SEED       0x48d4ddf03b0bULL

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    unsigned long iterations;
    uint32_t      last_crc;
} state_t;

typedef struct {
    double min, max, mean, stddev, p50, p95;
    int    n;
} stats_t;

static uint64_t rng_state = VARIATION_SEED;

static uint64_t rng_next(void)
{
    rng_state ^= rng_state >> 12;
    rng_state ^= rng_state << 25;
    rng_state ^= rng_state >> 27;
    return rng_state * 2685821657736338717ULL;
}

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = (c & 1) ? (c >> 1) ^ 0xEDB88320u : (c >> 1);
    }
    return ~c;
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static void compute_stats(const double *v, int n, stats_t *s)
{
    memset(s, 0, sizeof *s);
    s->n = n;
    if (n == 0) {
        s->min = s->max = s->mean = s->stddev = s->p50 = s->p95 = -1.0;
        return;
    }
    double sorted[MAX_SAMPLES];
    memcpy(sorted, v, (size_t)n * sizeof(double));
    qsort(sorted, (size_t)n, sizeof(double), cmp_double);

    double sum = 0.0;
    for (int i = 0; i < n; i++) sum += sorted[i];
    s->mean = sum / n;

    double var = 0.0;
    for (int i = 0; i < n; i++) {
        double d = sorted[i] - s->mean;
        var += d * d;
    }
    s->stddev = sqrt(var / n);

    s->min = sorted[0];
    s->max = sorted[n - 1];
    s->p50 = sorted[(n - 1) / 2];
    s->p95 = sorted[(int)((n - 1) * 0.95)];
}

static void ensure_data_dir(void)
{
    if (mkdir(DATA_DIR, 0755) != 0 && errno != EEXIST) {
        /* Not fatal: later file operations simply fail quietly. */
    }
}

static void load_state(state_t *st)
{
    FILE *f = fopen(STATE_FILE, "r");
    if (!f) return;
    unsigned long it = 0;
    unsigned int crc = 0;
    if (fscanf(f, "%lu %u", &it, &crc) == 2) {
        st->iterations = it;
        st->last_crc = (uint32_t)crc;
    }
    fclose(f);
}

static void save_state(const state_t *st)
{
    FILE *f = fopen(STATE_FILE, "w");
    if (!f) return;
    fprintf(f, "%lu %u\n", st->iterations, (unsigned int)st->last_crc);
    fclose(f);
}

static void send_udp_telemetry(const char *ip, unsigned seq)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(UDP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        char payload[128];
        int n = snprintf(payload, sizeof payload, "seq=%u uptime=%ld\n",
                         seq, (long)(now_ms() / 1000.0));
        if (n > 0)
            sendto(fd, payload, (size_t)n, 0, (struct sockaddr *)&sa, sizeof sa);
    }
    close(fd);
}

static int open_tcp(const struct sockaddr_in *dst, int timeout_ms)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, (const struct sockaddr *)dst, sizeof *dst);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { timeout_ms / 1000, (timeout_ms % 1000) * 1000 };
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t el = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);

    struct timeval io = { IO_TIMEOUT_SEC, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
    return fd;
}

/* Returns latency in ms, or -1 on failure. */
static double tcp_probe(const struct sockaddr_in *dst)
{
    double t0 = now_ms();
    int fd = open_tcp(dst, CONNECT_TIMEOUT_MS);
    if (fd < 0) return -1.0;
    close(fd);
    return now_ms() - t0;
}

/* Returns latency in ms, or -1 on failure. HTTP status is stored in *status. */
static double http_probe(const struct sockaddr_in *dst, const char *host,
                         const char *path, int *status)
{
    *status = 0;
    double t0 = now_ms();
    int fd = open_tcp(dst, CONNECT_TIMEOUT_MS);
    if (fd < 0) return -1.0;

    char req[256];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: telemetry-probe/1.0\r\nConnection: close\r\n\r\n",
                     path, host);
    if (n > 0 && send(fd, req, (size_t)n, MSG_NOSIGNAL) == n) {
        char buf[256];
        ssize_t r = recv(fd, buf, sizeof buf - 1, 0);
        if (r > 0) {
            buf[r] = '\0';
            sscanf(buf, "HTTP/%*d.%*d %d", status);
        }
    }
    close(fd);
    return now_ms() - t0;
}

/* Resolves an IPv4 address for host on port 80. Returns 0 on success. */
static int resolve_ipv4(const char *host, struct sockaddr_in *out, double *dns_ms)
{
    double t0 = now_ms();
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    int rc = getaddrinfo(host, "80", &hints, &res);
    *dns_ms = now_ms() - t0;
    if (rc != 0 || !res) return -1;

    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

static int append_line(const char *line)
{
    int fd = open(LOG_FILE, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) return -1;
    ssize_t w = write(fd, line, strlen(line));
    close(fd);
    return w < 0 ? -1 : 0;
}

static uint32_t readback_tail_crc(void)
{
    FILE *f = fopen(LOG_FILE, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    long from = size > 1024 ? size - 1024 : 0;
    fseek(f, from, SEEK_SET);

    unsigned char buf[1024];
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    return crc32_buf(buf, n);
}

static void rotate_log_if_big(void)
{
    struct stat st;
    if (stat(LOG_FILE, &st) != 0 || st.st_size < ROTATE_BYTES) return;

    char old[128];
    snprintf(old, sizeof old, "%s.1", LOG_FILE);
    unlink(old);
    rename(LOG_FILE, old);
}

/* Writes pseudo-random data to a scratch file, reads it back, and removes it. */
static uint32_t scratch_io(void)
{
    const char *path = DATA_DIR "/scratch.bin";
    unsigned char buf[2048];
    for (size_t i = 0; i < sizeof buf; i++)
        buf[i] = (unsigned char)(rng_next() & 0xFF);

    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    fwrite(buf, 1, sizeof buf, f);
    fclose(f);

    f = fopen(path, "rb");
    if (!f) return 0;
    size_t r = fread(buf, 1, sizeof buf, f);
    fclose(f);

    uint32_t c = crc32_buf(buf, r);
    unlink(path);
    return c;
}

static void run_iteration(state_t *st, double elapsed)
{
    double lat[MAX_SAMPLES];
    int n = 0;
    int http_total = 0, http_ok = 0;
    unsigned seq = (unsigned)st->iterations;

    /* Internal devices: UDP telemetry, TCP attempt, simple HTTP request. */
    for (size_t i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
        const char *ip = internal_hosts[i];
        send_udp_telemetry(ip, seq);

        struct sockaddr_in sa;
        memset(&sa, 0, sizeof sa);
        sa.sin_family = AF_INET;
        sa.sin_port = htons(80);
        if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) continue;

        double tcp_ms = tcp_probe(&sa);
        if (tcp_ms >= 0 && n < MAX_SAMPLES) lat[n++] = tcp_ms;

        int status = 0;
        double http_ms = http_probe(&sa, ip, "/", &status);
        http_total++;
        if (http_ms >= 0) {
            if (status > 0) http_ok++;
            if (n < MAX_SAMPLES) lat[n++] = http_ms;
        }
    }

    /* External hosts: DNS lookup, then HTTP GET on port 80. */
    for (size_t i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
        const char *host = external_hosts[i];
        struct sockaddr_in sa;
        double dns_ms = 0.0;
        http_total++;

        if (resolve_ipv4(host, &sa, &dns_ms) != 0) continue;
        if (n < MAX_SAMPLES) lat[n++] = dns_ms;

        int status = 0;
        double http_ms = http_probe(&sa, host, "/", &status);
        if (http_ms >= 0) {
            if (status > 0) http_ok++;
            if (n < MAX_SAMPLES) lat[n++] = http_ms;
        }
    }

    stats_t s;
    compute_stats(lat, n, &s);

    uint32_t scratch_crc = scratch_io();

    char line[320];
    snprintf(line, sizeof line,
             "iter=%lu t=%.1f n=%d mean=%.2f sd=%.2f min=%.2f max=%.2f "
             "p50=%.2f p95=%.2f http_ok=%d/%d scratch_crc=%08x prev_crc=%08x\n",
             st->iterations, elapsed, s.n, s.mean, s.stddev, s.min, s.max,
             s.p50, s.p95, http_ok, http_total,
             (unsigned int)scratch_crc, (unsigned int)st->last_crc);
    append_line(line);

    rotate_log_if_big();
    st->last_crc = readback_tail_crc();
    st->iterations++;
}

int main(void)
{
    state_t st = { 0, 0 };
    ensure_data_dir();
    load_state(&st);

    double t0 = now_ms();
    for (;;) {
        double elapsed = (now_ms() - t0) / 1000.0;
        if (elapsed >= RUN_SECONDS) break;

        run_iteration(&st, elapsed);
        save_state(&st);

        double left = RUN_SECONDS - (now_ms() - t0) / 1000.0;
        if (left <= 0) break;
        sleep((unsigned)(left < ITER_SLEEP_SEC ? left : ITER_SLEEP_SEC));
    }

    save_state(&st);
    return 0;
}
