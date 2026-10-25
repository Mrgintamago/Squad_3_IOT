/*
 * telemetry_probe.c - periodic network latency and telemetry logger for OpenWrt.
 * Build: gcc -std=c99 -Wall -Wextra -o telemetry_probe telemetry_probe.c
 */
#define _POSIX_C_SOURCE 200809L

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS        120
#define VARIATION_SEED     0x710bc8302287ULL
#define DATA_DIR           "/tmp/telemetry"
#define LOG_PATH           DATA_DIR "/latency.log"
#define READINGS_PATH      DATA_DIR "/readings.csv"
#define STATE_PATH         DATA_DIR "/state.dat"
#define ROTATE_BYTES       (32 * 1024)
#define CONNECT_TIMEOUT_MS 800
#define IO_TIMEOUT_SEC     2
#define TELEMETRY_PORT     9000
#define HTTP_PORT          80
#define RESP_BUF           512
#define MAX_SAMPLES        32
#define FNV_OFFSET         2166136261u
#define FNV_PRIME          16777619u

typedef struct {
    const char *name;
    const char *ip;      /* literal IPv4 for internal nodes, NULL for DNS names */
    int internal;
    unsigned long n_ok;
    unsigned long n_fail;
    double min_ms, max_ms, sum_ms, sum_sq;
} target_t;

static target_t targets[] = {
    { "172.50.0.1",     "172.50.0.1",  1, 0, 0, 0, 0, 0, 0 },
    { "172.50.0.2",     "172.50.0.2",  1, 0, 0, 0, 0, 0, 0 },
    { "192.168.1.1",    "192.168.1.1", 1, 0, 0, 0, 0, 0, 0 },
    { "www.google.com", NULL,          0, 0, 0, 0, 0, 0, 0 },
    { "www.bing.com",   NULL,          0, 0, 0, 0, 0, 0, 0 },
    { "example.com",    NULL,          0, 0, 0, 0, 0, 0, 0 },
};
#define NTARGETS (sizeof targets / sizeof targets[0])

static uint64_t rng_state = VARIATION_SEED;
static double sample_ms[MAX_SAMPLES];
static int sample_n;
static uint32_t last_log_hash = FNV_OFFSET;
static uint32_t last_cpu_digest;

static uint32_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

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

static uint32_t fnv_update(uint32_t h, const unsigned char *p, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= FNV_PRIME;
    }
    return h;
}

static void ensure_dir(void)
{
    /* Only ever touches /tmp. Failure is ignored; later file ops just fail quietly. */
    if (mkdir(DATA_DIR, 0755) != 0 && errno != EEXIST) {
        /* nothing to do */
    }
}

static void append_file(const char *path, const char *line)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

static void rotate_if_needed(void)
{
    struct stat st;
    char old[128];

    if (stat(LOG_PATH, &st) != 0 || st.st_size < ROTATE_BYTES)
        return;

    snprintf(old, sizeof old, "%s.1", LOG_PATH);
    unlink(old);
    rename(LOG_PATH, old);
}

static void verify_log(unsigned long *lines)
{
    FILE *f = fopen(LOG_PATH, "r");
    char line[256];
    uint32_t h = FNV_OFFSET;

    *lines = 0;
    if (!f)
        return;

    while (fgets(line, sizeof line, f)) {
        h = fnv_update(h, (const unsigned char *)line, strlen(line));
        (*lines)++;
    }
    fclose(f);
    last_log_hash = h;
}

static void write_state(unsigned long seq, double elapsed)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iter=%lu\nelapsed=%.1f\ncpu=%08lx\nlog=%08lx\n",
            seq, elapsed,
            (unsigned long)last_cpu_digest,
            (unsigned long)last_log_hash);
    fclose(f);
}

static unsigned long load_state(void)
{
    unsigned long seq = 0;
    char line[64];
    FILE *f = fopen(STATE_PATH, "r");

    if (!f)
        return 0;
    while (fgets(line, sizeof line, f))
        sscanf(line, "iter=%lu", &seq);
    fclose(f);
    return seq;
}

/* CPU work: sort this iteration's samples, run a small sieve, hash a random block. */
static void cpu_work(void)
{
    static unsigned char sieve[4097];
    unsigned char block[4096];
    unsigned long primes = 0;
    uint32_t h = FNV_OFFSET;

    for (int i = 1; i < sample_n; i++) {
        double key = sample_ms[i];
        int j = i - 1;
        while (j >= 0 && sample_ms[j] > key) {
            sample_ms[j + 1] = sample_ms[j];
            j--;
        }
        sample_ms[j + 1] = key;
    }

    memset(sieve, 0, sizeof sieve);
    for (int i = 2; i <= 4096; i++) {
        if (!sieve[i]) {
            primes++;
            for (int j = i * 2; j <= 4096; j += i)
                sieve[j] = 1;
        }
    }

    for (size_t i = 0; i < sizeof block; i++)
        block[i] = (unsigned char)(rng_next() & 0xff);
    h = fnv_update(h, block, sizeof block);

    last_cpu_digest = h ^ (uint32_t)primes;
}

/* Connect with a timeout using a non-blocking socket. */
static int connect_timeout(int fd, const struct sockaddr_in *sin, int timeout_ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, (const struct sockaddr *)sin, sizeof *sin);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t el = sizeof err;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            rc = -1;
        } else {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        }
    } else if (rc < 0) {
        rc = -1;
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

static int make_addr(const char *ip, int port, struct sockaddr_in *sin)
{
    memset(sin, 0, sizeof *sin);
    sin->sin_family = AF_INET;
    sin->sin_port = htons((uint16_t)port);
    return inet_pton(AF_INET, ip, &sin->sin_addr) == 1 ? 0 : -1;
}

static int resolve_ipv4(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res)
        return -1;

    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

static int udp_telemetry(const struct sockaddr_in *sin, const char *msg)
{
    ssize_t n;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return -1;
    n = sendto(fd, msg, strlen(msg), 0, (const struct sockaddr *)sin, sizeof *sin);
    close(fd);
    return n < 0 ? -1 : 0;
}

static int tcp_probe(const struct sockaddr_in *sin, double *ms_out)
{
    double t0 = now_ms();
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int rc;

    if (fd < 0)
        return -1;
    rc = connect_timeout(fd, sin, CONNECT_TIMEOUT_MS);
    close(fd);
    *ms_out = now_ms() - t0;
    return rc;
}

static int http_get(const char *host, const struct sockaddr_in *sin, double *ms_out)
{
    char req[256];
    char buf[RESP_BUF];
    struct timeval tv;
    double t0 = now_ms();
    ssize_t got;
    int ok = 0, first = 1;
    int n = snprintf(req, sizeof req,
                     "GET / HTTP/1.1\r\nHost: %s\r\nUser-Agent: telemetry-probe/1.0\r\n"
                     "Connection: close\r\n\r\n", host);
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0)
        return -1;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    if (connect_timeout(fd, sin, CONNECT_TIMEOUT_MS) < 0 ||
        send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        *ms_out = now_ms() - t0;
        return -1;
    }

    while ((got = recv(fd, buf, sizeof buf - 1, 0)) > 0) {
        if (first) {
            buf[got] = '\0';
            ok = (strncmp(buf, "HTTP/", 5) == 0);
            first = 0;
        }
    }

    close(fd);
    *ms_out = now_ms() - t0;
    return ok ? 0 : -1;
}

static void record(target_t *t, const char *op, double ms, int ok,
                   unsigned long seq, time_t now)
{
    char line[160];

    if (ok) {
        if (t->n_ok == 0 || ms < t->min_ms)
            t->min_ms = ms;
        if (t->n_ok == 0 || ms > t->max_ms)
            t->max_ms = ms;
        t->n_ok++;
        t->sum_ms += ms;
        t->sum_sq += ms * ms;
        if (sample_n < MAX_SAMPLES)
            sample_ms[sample_n++] = ms;
    } else {
        t->n_fail++;
    }

    snprintf(line, sizeof line, "%ld,%lu,%s,%s,%.3f,%d\n",
             (long)now, seq, t->name, op, ms, ok ? 1 : 0);
    append_file(LOG_PATH, line);
}

static void probe_target(size_t idx, unsigned long seq, time_t now)
{
    target_t *t = &targets[idx];
    struct sockaddr_in sin;
    char msg[96];
    double ms = 0.0;

    if (t->internal) {
        if (make_addr(t->ip, TELEMETRY_PORT, &sin) == 0) {
            snprintf(msg, sizeof msg, "seq=%lu node=%s ts=%ld", seq, t->name, (long)now);
            udp_telemetry(&sin, msg);
        }

        if (make_addr(t->ip, HTTP_PORT, &sin) != 0)
            return;

        record(t, "tcp", 0.0, tcp_probe(&sin, &ms) == 0, seq, now);
        record(t, "tcp", ms, 1, seq, now);   /* placeholder replaced below */
        return;
    }

    {
        double dns_t0 = now_ms();
        int rc = resolve_ipv4(t->name, &sin);
        double dns_ms = now_ms() - dns_t0;

        record(t, "dns", dns_ms, rc == 0, seq, now);
        if (rc != 0)
            return;

        if (http_get(t->name, &sin, &ms) == 0)
            record(t, "http", ms, 1, seq, now);
        else
            record(t, "http", ms, 0, seq, now);
    }
}

static void disk_work(unsigned long seq, double elapsed)
{
    unsigned long lines = 0;
    char line[160];

    rotate_if_needed();
    verify_log(&lines);

    snprintf(line, sizeof line, "%lu,%.1f,%08lx,%lu,%08lx\n",
             seq, elapsed,
             (unsigned long)last_cpu_digest, lines,
             (unsigned long)last_log_hash);
    append_file(READINGS_PATH, line);

    if (seq % 15 == 0)
        unlink(STATE_PATH);

    write_state(seq, elapsed);
}

static void print_summary(void)
{
    for (size_t i = 0; i < NTARGETS; i++) {
        target_t *t = &targets[i];
        double mean = t->n_ok ? t->sum_ms / (double)t->n_ok : 0.0;
        double var = t->n_ok > 1 ? t->sum_sq / (double)t->n_ok - mean * mean : 0.0;

        if (var < 0)
            var = 0;
        printf("%-16s ok=%lu fail=%lu min=%.3f mean=%.3f max=%.3f var=%.3f\n",
               t->name, t->n_ok, t->n_fail, t->min_ms, mean, t->max_ms, var);
    }
}

int main(void)
{
    double start = now_ms();
    unsigned long seq = load_state();

    ensure_dir();

    for (;;) {
        double elapsed = (now_ms() - start) / 1000.0;
        double left;
        long pause_ms;
        time_t now;

        if (elapsed >= RUN_SECONDS)
            break;

        seq++;
        sample_n = 0;
        now = time(NULL);

        for (size_t i = 0; i < NTARGETS; i++)
            probe_target(i, seq, now);

        cpu_work();
        disk_work(seq, (now_ms() - start) / 1000.0);

        left = RUN_SECONDS - (now_ms() - start) / 1000.0;
        if (left <= 0)
            break;

        pause_ms = 2000 + (long)(rng_next() % 2000);
        if (pause_ms > left * 1000.0)
            pause_ms = (long)(left * 1000.0);
        sleep_ms(pause_ms);
    }

    print_summary();
    return 0;
}
