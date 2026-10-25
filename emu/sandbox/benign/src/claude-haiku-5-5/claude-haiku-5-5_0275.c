/* netlat.c - periodic network latency monitor for OpenWrt devices.
 * Measures TCP connect and HTTP latency to internal gateways and public hosts,
 * logs results under /tmp, computes per-cycle statistics and a checksum,
 * then exits after ~120 seconds. Plain C99 with POSIX sockets only. */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <stdint.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>

#define RUN_SECONDS         120
#define ITER_SLEEP_SEC      5
#define CONNECT_TIMEOUT_MS  1500
#define IO_TIMEOUT_SEC      2
#define MAX_SAMPLES         64
#define ROTATE_BYTES       2048
#define TELEMETRY_PORT     9999

#define LOG_DIR      "/tmp/netlat"
#define LOG_PATH     "/tmp/netlat/latency.log"
#define READINGS_PATH "/tmp/netlat/readings.csv"
#define STATE_PATH   "/tmp/netlat/state.txt"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static void ensure_dir(void)
{
    if (mkdir(LOG_DIR, 0700) < 0 && errno != EEXIST) {
        /* not fatal: later writes will simply fail quietly */
    }
}

static void append_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    fputs(text, f);
    fclose(f);
}

static void rotate_if_large(const char *path)
{
    struct stat st;
    if (stat(path, &st) == 0 && st.st_size > ROTATE_BYTES) {
        char old[256];
        snprintf(old, sizeof old, "%s.1", path);
        rename(path, old);
    }
}

/* Adler-32 over a file, read back to verify what was written. */
static uint32_t adler32_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    uint32_t a = 1, b = 0;
    unsigned char buf[256];
    size_t n;

    if (!f)
        return 0;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        for (size_t i = 0; i < n; i++) {
            a = (a + buf[i]) % 65521u;
            b = (b + a) % 65521u;
        }
    }
    fclose(f);
    return (b << 16) | a;
}

static unsigned long load_state(void)
{
    unsigned long iter = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (f) {
        if (fscanf(f, "iter=%lu", &iter) != 1)
            iter = 0;
        fclose(f);
    }
    return iter;
}

static void save_state(unsigned long iter, uint32_t checksum)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iter=%lu\nchecksum=%08lx\n", iter, (unsigned long)checksum);
    fclose(f);
}

/* Non-blocking connect with a bounded wait. Returns a blocking socket with
 * send/recv timeouts set, or -1 on failure. */
static int connect_timeout(const struct sockaddr *sa, socklen_t len, int timeout_ms)
{
    struct timeval tv;
    int flags, rc, err;
    socklen_t el;
    struct pollfd p;

    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        p.fd = fd;
        p.events = POLLOUT;
        p.revents = 0;
        if (poll(&p, 1, timeout_ms) <= 0) {
            close(fd);
            return -1;
        }
        err = 0;
        el = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

/* TCP connect latency to ip:port in ms, or -1 on failure. */
static double tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sa;
    double t0, dt;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    t0 = now_ms();
    fd = connect_timeout((struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT_MS);
    if (fd < 0)
        return -1;
    dt = now_ms() - t0;
    close(fd);
    return dt;
}

/* Small UDP telemetry datagram to an internal collector. Errors ignored. */
static void udp_telemetry(const char *ip, const char *msg)
{
    struct sockaddr_in sa;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/* Resolve host, then HTTP GET on port 80. Returns time-to-first-byte in ms,
 * or -1 on failure. DNS time is written to *dns_ms. */
static double http_probe(const char *host, double *dns_ms)
{
    struct addrinfo hints, *res = NULL;
    char req[256], buf[512];
    double t0, t1, ttfb;
    ssize_t n;
    int fd;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    t0 = now_ms();
    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res)
        return -1;
    *dns_ms = now_ms() - t0;

    fd = connect_timeout(res->ai_addr, res->ai_addrlen, CONNECT_TIMEOUT_MS);
    freeaddrinfo(res);
    if (fd < 0)
        return -1;

    snprintf(req, sizeof req,
             "GET / HTTP/1.1\r\nHost: %s\r\nUser-Agent: netlat/1.0\r\n"
             "Connection: close\r\n\r\n", host);

    t1 = now_ms();
    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }
    n = recv(fd, buf, sizeof buf, 0);
    ttfb = now_ms() - t1;
    close(fd);

    return n > 0 ? ttfb : -1;
}

/* Simple CPU work: sieve primes below a bound and fold them into a hash. */
static uint32_t cpu_work(unsigned long salt)
{
    static unsigned char composite[4096];
    uint32_t h = 2166136261u ^ (uint32_t)salt;
    memset(composite, 0, sizeof composite);
    for (unsigned i = 2; i < sizeof composite; i++) {
        if (!composite[i]) {
            h = (h ^ i) * 16777619u;
            for (unsigned j = i * i; j < sizeof composite; j += i)
                composite[j] = 1;
        }
    }
    return h;
}

typedef struct {
    double min, max, mean, var;
    int n;
} stats_t;

static stats_t compute_stats(const double *v, int n)
{
    stats_t s = { 0, 0, 0, 0, n };
    double sum = 0, sq = 0;

    if (n == 0)
        return s;
    s.min = s.max = v[0];
    for (int i = 0; i < n; i++) {
        if (v[i] < s.min) s.min = v[i];
        if (v[i] > s.max) s.max = v[i];
        sum += v[i];
    }
    s.mean = sum / n;
    for (int i = 0; i < n; i++)
        sq += (v[i] - s.mean) * (v[i] - s.mean);
    s.var = sq / n;
    return s;
}

int main(void)
{
    time_t start = time(NULL);
    unsigned long iter = 0;
    double samples[MAX_SAMPLES];
    int ns = 0;
    char line[256];

    /* Fixed seed derived from the variation seed for reproducible ordering. */
    srand(0x3f743e19u ^ 0x60b3u);

    ensure_dir();
    iter = load_state();

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        double elapsed, remaining, lat, dns = 0;
        uint32_t checksum;
        stats_t st;
        char msg[128];

        iter++;
        ns = 0;

        rotate_if_large(LOG_PATH);
        rotate_if_large(READINGS_PATH);

        /* Internal targets: UDP telemetry, then TCP connect probe. */
        for (size_t i = 0; i < N_INTERNAL; i++) {
            snprintf(msg, sizeof msg, "telemetry iter=%lu host=%s\n",
                     iter, internal_hosts[i]);
            udp_telemetry(internal_hosts[i], msg);

            lat = tcp_probe(internal_hosts[i], 80);
            snprintf(line, sizeof line, "iter=%lu tcp %s %s\n", iter,
                     internal_hosts[i],
                     lat < 0 ? "unreachable" : "ok");
            append_file(LOG_PATH, line);
            if (lat >= 0 && ns < MAX_SAMPLES)
                samples[ns++] = lat;
        }

        /* External targets: DNS lookup then HTTP GET. */
        for (size_t i = 0; i < N_EXTERNAL; i++) {
            lat = http_probe(external_hosts[i], &dns);
            snprintf(line, sizeof line, "iter=%lu http %s dns=%.2f ttfb=%.2f\n",
                     iter, external_hosts[i], dns, lat);
            append_file(LOG_PATH, line);
            if (lat >= 0 && ns < MAX_SAMPLES)
                samples[ns++] = lat;
        }

        /* Statistics and a little CPU work. */
        st = compute_stats(samples, ns);
        snprintf(line, sizeof line, "%lu,%d,%.2f,%.2f,%.2f,%.2f\n",
                 iter, st.n, st.min, st.max, st.mean, st.var);
        append_file(READINGS_PATH, line);

        /* Read the log back and checksum it. */
        checksum = adler32_file(LOG_PATH);
        checksum ^= cpu_work(iter);
        save_state(iter, checksum);

        /* Sleep between iterations without overrunning the run window. */
        elapsed = difftime(time(NULL), start);
        remaining = RUN_SECONDS - elapsed;
        if (remaining <= 0)
            break;
        sleep(remaining < ITER_SLEEP_SEC ? (unsigned)remaining : ITER_SLEEP_SEC);
    }

    return 0;
}
