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
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS        120
#define ITER_INTERVAL_MS   5000
#define CONNECT_TIMEOUT_MS 800
#define IO_TIMEOUT_SEC     2
#define HTTP_PORT          80
#define TELEMETRY_PORT     9514
#define LOG_PATH           "/tmp/iot_latency.log"
#define STATE_PATH         "/tmp/iot_state.dat"
#define LOG_MAX_BYTES      8192
#define SAMPLE_COUNT       64

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static const unsigned long long VARIATION_SEED = 0x156301896d46ULL;
static unsigned long long rng_state = VARIATION_SEED;

typedef struct {
    unsigned long iterations;
    uint32_t last_digest;
} state_t;

/* xorshift64 PRNG used for telemetry jitter */
static unsigned long long rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1000000.0;
}

static void sleep_ms(long ms)
{
    struct timespec req;
    req.tv_sec = ms / 1000;
    req.tv_nsec = (ms % 1000) * 1000000L;
    while (nanosleep(&req, &req) == -1 && errno == EINTR) {
        /* retry remaining time */
    }
}

/* 32-bit FNV-1a checksum */
static uint32_t fnv1a(const void *data, size_t len)
{
    const unsigned char *p = data;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

/* Non-blocking connect with a bounded wait. Returns connected fd or -1. */
static int connect_with_timeout(const struct sockaddr *sa, socklen_t len, int timeout_ms)
{
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, sa, len);
    if (rc < 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }

        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv;
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }

        int err = 0;
        socklen_t el = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

/* TCP connection attempt to an internal address. Returns 1 if reachable. */
static int tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sin;
    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sin.sin_addr) != 1)
        return 0;

    int fd = connect_with_timeout((struct sockaddr *)&sin, sizeof sin, CONNECT_TIMEOUT_MS);
    if (fd < 0)
        return 0;

    close(fd);
    return 1;
}

/* Fire-and-forget UDP telemetry datagram with a checksum. */
static void udp_telemetry(const char *ip, int seq)
{
    char buf[128];
    int n = snprintf(buf, sizeof buf, "seq=%d t=%ld jit=%08llx",
                     seq, (long)time(NULL),
                     (unsigned long long)(rng_next() & 0xffffffffULL));
    uint32_t sum = fnv1a(buf, (size_t)n);
    n += snprintf(buf + n, sizeof buf - (size_t)n, " ck=%08lx", (unsigned long)sum);

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    struct sockaddr_in sin;
    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sin.sin_addr) == 1)
        sendto(fd, buf, (size_t)n, 0, (struct sockaddr *)&sin, sizeof sin);

    close(fd);
}

/*
 * Sends a minimal HTTP/1.0 GET over an already-resolved address.
 * Returns the HTTP status code, 0 if unparsed, or -1 on failure.
 */
static int http_fetch(const struct sockaddr *sa, socklen_t len, const char *host)
{
    int fd = connect_with_timeout(sa, len, CONNECT_TIMEOUT_MS);
    if (fd < 0)
        return -1;

    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    char req[256];
    int rl = snprintf(req, sizeof req,
                      "GET / HTTP/1.0\r\nHost: %s\r\n"
                      "User-Agent: telemetry-probe/1.0\r\nConnection: close\r\n\r\n",
                      host);
    ssize_t sent = send(fd, req, (size_t)rl, 0);
    if (sent < 0 || (size_t)sent != (size_t)rl) {
        close(fd);
        return -1;
    }

    char resp[512];
    ssize_t got = recv(fd, resp, sizeof resp - 1, 0);
    close(fd);
    if (got <= 0)
        return -1;

    resp[got] = '\0';
    int code = 0;
    if (sscanf(resp, "HTTP/%*d.%*d %d", &code) != 1)
        code = 0;
    return code;
}

/* Resolves an external host via DNS, then fetches it. Returns status or -1. */
static int http_external(const char *host)
{
    struct addrinfo hints, *res = NULL, *ai;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;

    int status = -1;
    for (ai = res; ai != NULL; ai = ai->ai_next) {
        status = http_fetch(ai->ai_addr, ai->ai_addrlen, host);
        if (status >= 0)
            break;
    }

    freeaddrinfo(res);
    return status;
}

static int http_internal(const char *ip)
{
    struct sockaddr_in sin;
    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = htons(HTTP_PORT);
    if (inet_pton(AF_INET, ip, &sin.sin_addr) != 1)
        return -1;

    return http_fetch((struct sockaddr *)&sin, sizeof sin, ip);
}

static void compute_stats(const double *v, int n,
                          double *mn, double *mx, double *mean, double *var)
{
    double sum = 0.0;
    *mn = *mx = v[0];
    for (int i = 0; i < n; i++) {
        if (v[i] < *mn) *mn = v[i];
        if (v[i] > *mx) *mx = v[i];
        sum += v[i];
    }
    *mean = sum / n;

    double acc = 0.0;
    for (int i = 0; i < n; i++) {
        double d = v[i] - *mean;
        acc += d * d;
    }
    *var = acc / n;
}

/* CPU work: insertion sort, median, and a digest over the sorted samples. */
static double median_and_digest(const double *v, int n, uint32_t *digest)
{
    double sorted[SAMPLE_COUNT];
    memcpy(sorted, v, (size_t)n * sizeof *sorted);

    for (int i = 1; i < n; i++) {
        double key = sorted[i];
        int j = i - 1;
        while (j >= 0 && sorted[j] > key) {
            sorted[j + 1] = sorted[j];
            j--;
        }
        sorted[j + 1] = key;
    }

    *digest = fnv1a(sorted, (size_t)n * sizeof *sorted);
    return (n % 2) ? sorted[n / 2]
                   : (sorted[n / 2 - 1] + sorted[n / 2]) / 2.0;
}

static void rotate_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_MAX_BYTES)
        rename(LOG_PATH, LOG_PATH ".1");
}

static void append_log(const char *line)
{
    rotate_if_needed();
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

static void load_state(state_t *s)
{
    s->iterations = 0;
    s->last_digest = 0;

    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return;

    unsigned long it = 0;
    unsigned int dg = 0;
    if (fscanf(f, "%lu %x", &it, &dg) == 2) {
        s->iterations = it;
        s->last_digest = dg;
    }
    fclose(f);
}

static void save_state(const state_t *s)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "%lu %08x\n", s->iterations, (unsigned int)s->last_digest);
    fclose(f);
}

int main(void)
{
    state_t st;
    load_state(&st);

    double samples[SAMPLE_COUNT];
    int nsamples = 0;

    double deadline = now_ms() + RUN_SECONDS * 1000.0;

    while (now_ms() < deadline) {
        st.iterations++;
        int seq = (int)st.iterations;
        char line[256];

        /* Internal targets: TCP attempt, UDP telemetry, simple HTTP request */
        for (size_t i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
            const char *ip = internal_hosts[i];

            int reachable = tcp_probe(ip, HTTP_PORT);
            udp_telemetry(ip, seq);
            int code = http_internal(ip);

            snprintf(line, sizeof line,
                     "%ld iter=%d target=%s kind=internal tcp=%d http=%d\n",
                     (long)time(NULL), seq, ip, reachable, code);
            append_log(line);
        }

        /* External targets: DNS lookup then HTTP GET, timed end to end */
        for (size_t i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
            const char *host = external_hosts[i];

            double t0 = now_ms();
            int code = http_external(host);
            double elapsed = now_ms() - t0;

            if (code >= 0 && nsamples < SAMPLE_COUNT) {
                samples[nsamples++] = elapsed;
            } else if (code >= 0) {
                /* Ring buffer: overwrite the oldest sample */
                memmove(samples, samples + 1, (SAMPLE_COUNT - 1) * sizeof samples[0]);
                samples[SAMPLE_COUNT - 1] = elapsed;
            }

            snprintf(line, sizeof line,
                     "%ld iter=%d target=%s kind=external http=%d ms=%.2f\n",
                     (long)time(NULL), seq, host, code, code >= 0 ? elapsed : -1.0);
            append_log(line);
        }

        /* Statistics over recent successful latencies */
        if (nsamples > 0) {
            double mn, mx, mean, var;
            uint32_t digest = 0;
            compute_stats(samples, nsamples, &mn, &mx, &mean, &var);
            double med = median_and_digest(samples, nsamples, &digest);

            snprintf(line, sizeof line,
                     "%ld iter=%d stats n=%d min=%.2f max=%.2f mean=%.2f var=%.2f median=%.2f digest=%08lx\n",
                     (long)time(NULL), seq, nsamples, mn, mx, mean, var, med,
                     (unsigned long)digest);
            append_log(line);

            st.last_digest = digest;
        }

        save_state(&st);

        /* Sleep, but never past the deadline */
        double remaining = deadline - now_ms();
        if (remaining <= 0)
            break;
        long wait = ITER_INTERVAL_MS;
        if (remaining < (double)wait)
            wait = (long)remaining;
        sleep_ms(wait);
    }

    /* Clean up the rotated backup on exit; the active log and state remain */
    remove(LOG_PATH ".1");
    return 0;
}
