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
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_MS              (120L * 1000L)
#define SEED                0x974569c54de4ULL
#define LOG_DIR             "/tmp/netmon"
#define READINGS_PATH       LOG_DIR "/readings.log"
#define ROTATED_PATH        LOG_DIR "/readings.log.1"
#define STATE_PATH          LOG_DIR "/state.dat"
#define STATE_TMP_PATH      LOG_DIR "/state.tmp"
#define ROTATE_BYTES        4096L
#define HISTORY_LEN         64
#define HTTP_RESP_MAX       512
#define READBACK_MAX        8192
#define TELEMETRY_PORT      9999
#define TCP_PROBE_PORT      8080
#define INTERNAL_CONNECT_MS 1500
#define EXTERNAL_CONNECT_MS 3000
#define IO_TIMEOUT_S        2

static const char *INTERNAL_HOSTS[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(INTERNAL_HOSTS) / sizeof(INTERNAL_HOSTS[0]))
#define N_EXTERNAL (sizeof(EXTERNAL_HOSTS) / sizeof(EXTERNAL_HOSTS[0]))

struct probe {
    double dns_ms;
    double total_ms;
    int status;
};

struct tracker {
    double ms[HISTORY_LEN];
    size_t n;
    size_t pos;
};

static uint64_t rng_state = SEED;

static uint64_t next_rand(void)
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
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static uint32_t adler32(const unsigned char *data, size_t len)
{
    uint32_t a = 1, b = 0;
    size_t i;
    for (i = 0; i < len; i++) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

static int set_nonblocking(int fd, int enable)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    flags = enable ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK);
    return fcntl(fd, F_SETFL, flags);
}

static void set_io_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_S;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Returns a connected blocking socket, or -1 on failure or timeout. */
static int connect_with_timeout(const struct sockaddr *sa, socklen_t salen,
                                int family, int timeout_ms)
{
    int fd = socket(family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    if (set_nonblocking(fd, 1) < 0) {
        close(fd);
        return -1;
    }
    if (connect(fd, sa, salen) < 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        fd_set wset;
        struct timeval tv;
        int err = 0;
        socklen_t errlen = sizeof err;
        int sel;

        FD_ZERO(&wset);
        FD_SET(fd, &wset);
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        sel = select(fd + 1, NULL, &wset, NULL, &tv);
        if (sel <= 0 ||
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &errlen) < 0 ||
            err != 0) {
            close(fd);
            return -1;
        }
    }
    set_nonblocking(fd, 0);
    set_io_timeouts(fd);
    return fd;
}

/* Resolves host, opens TCP port 80, sends a small HTTP/1.0 GET and reads the
 * status line. Always fills *pr; returns 0 if a response was received. */
static int http_probe(const char *host, const char *path,
                      int connect_timeout_ms, struct probe *pr)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    char req[256];
    char resp[HTTP_RESP_MAX];
    size_t got = 0;
    int n, fd, rc = -1;
    ssize_t sent = 0;
    double t0 = now_ms();

    memset(pr, 0, sizeof *pr);
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL) {
        pr->dns_ms = now_ms() - t0;
        pr->total_ms = pr->dns_ms;
        return -1;
    }
    pr->dns_ms = now_ms() - t0;

    fd = connect_with_timeout(res->ai_addr, res->ai_addrlen,
                              res->ai_family, connect_timeout_ms);
    freeaddrinfo(res);
    if (fd < 0) {
        pr->total_ms = now_ms() - t0;
        return -1;
    }

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: netmon/1.0\r\n"
                 "Connection: close\r\n\r\n", path, host);
    while (sent < n) {
        ssize_t w = send(fd, req + sent, (size_t)(n - sent), 0);
        if (w <= 0)
            break;
        sent += w;
    }

    if (sent == n) {
        while (got < sizeof resp - 1) {
            ssize_t r = recv(fd, resp + got, sizeof resp - 1 - got, 0);
            if (r <= 0)
                break;
            got += (size_t)r;
        }
    }
    resp[got] = '\0';
    close(fd);

    pr->total_ms = now_ms() - t0;
    if (got >= 12 && strncmp(resp, "HTTP/1.", 7) == 0) {
        pr->status = atoi(resp + 9);
        rc = 0;
    }
    return rc;
}

static void send_telemetry(const char *host, uint32_t seq, uint32_t value)
{
    struct sockaddr_in dst;
    char payload[64];
    int n, fd;

    n = snprintf(payload, sizeof payload, "TLM seq=%lu val=%lu\n",
                 (unsigned long)seq, (unsigned long)value);
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    set_io_timeouts(fd);

    memset(&dst, 0, sizeof dst);
    dst.sin_family = AF_INET;
    dst.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, host, &dst.sin_addr) == 1)
        sendto(fd, payload, (size_t)n, 0, (struct sockaddr *)&dst, sizeof dst);
    close(fd);
}

static void tcp_attempt(const char *host)
{
    struct sockaddr_in dst;
    int fd;

    memset(&dst, 0, sizeof dst);
    dst.sin_family = AF_INET;
    dst.sin_port = htons(TCP_PROBE_PORT);
    if (inet_pton(AF_INET, host, &dst.sin_addr) != 1)
        return;
    fd = connect_with_timeout((struct sockaddr *)&dst, sizeof dst,
                              AF_INET, INTERNAL_CONNECT_MS);
    if (fd >= 0)
        close(fd);
}

static void tracker_add(struct tracker *t, double v)
{
    t->ms[t->pos] = v;
    t->pos = (t->pos + 1) % HISTORY_LEN;
    if (t->n < HISTORY_LEN)
        t->n++;
}

static void tracker_stats(const struct tracker *t, double *mn, double *mx,
                          double *mean, double *var)
{
    size_t i;
    double sum = 0.0, acc = 0.0;

    if (t->n == 0) {
        *mn = *mx = *mean = *var = 0.0;
        return;
    }
    *mn = *mx = t->ms[0];
    for (i = 0; i < t->n; i++) {
        double v = t->ms[i];
        if (v < *mn)
            *mn = v;
        if (v > *mx)
            *mx = v;
        sum += v;
    }
    *mean = sum / (double)t->n;
    for (i = 0; i < t->n; i++) {
        double d = t->ms[i] - *mean;
        acc += d * d;
    }
    *var = acc / (double)t->n;
}

static void record_probe(time_t ts, const char *host, const char *kind,
                         const struct probe *pr, struct tracker *t)
{
    FILE *f = fopen(READINGS_PATH, "a");
    if (f) {
        fprintf(f, "%ld,%s,%s,%.3f,%.3f,%d\n", (long)ts, host, kind,
                pr->dns_ms, pr->total_ms, pr->status);
        fclose(f);
    }
    tracker_add(t, pr->total_ms);
}

static void maybe_rotate(void)
{
    struct stat st;
    if (stat(READINGS_PATH, &st) == 0 && st.st_size > ROTATE_BYTES)
        rename(READINGS_PATH, ROTATED_PATH);
}

/* Reads the current readings file back, parses it, checksums it, and
 * writes a small state file atomically. */
static void readback_and_checkpoint(unsigned long iter, const struct tracker *t)
{
    static unsigned char buf[READBACK_MAX];
    char line[128];
    size_t total = 0;
    unsigned long rows = 0;
    double sum = 0.0, mn, mx, mean, var;
    FILE *f, *s;
    uint32_t ck;

    f = fopen(READINGS_PATH, "r");
    if (f) {
        while (fgets(line, sizeof line, f)) {
            long ts;
            char host[64], kind[16];
            double dns, tot;
            int st;
            size_t len = strlen(line);

            if (sscanf(line, "%ld,%63[^,],%15[^,],%lf,%lf,%d",
                       &ts, host, kind, &dns, &tot, &st) == 6) {
                rows++;
                sum += tot;
            }
            if (total + len < sizeof buf) {
                memcpy(buf + total, line, len);
                total += len;
            }
        }
        fclose(f);
    }

    ck = adler32(buf, total);
    tracker_stats(t, &mn, &mx, &mean, &var);

    s = fopen(STATE_TMP_PATH, "w");
    if (!s)
        return;
    fprintf(s, "iter=%lu rows=%lu parsed_mean_ms=%.3f adler=%08lx\n",
            iter, rows, rows ? sum / (double)rows : 0.0, (unsigned long)ck);
    fprintf(s, "window_min_ms=%.3f window_max_ms=%.3f window_mean_ms=%.3f window_var=%.3f\n",
            mn, mx, mean, var);
    fclose(s);
    rename(STATE_TMP_PATH, STATE_PATH);
}

int main(void)
{
    struct tracker tracker;
    double start = now_ms();
    unsigned long iter = 0;
    uint32_t seq = 0;
    size_t i;

    memset(&tracker, 0, sizeof tracker);
    mkdir(LOG_DIR, 0700);

    while (now_ms() - start < (double)RUN_MS) {
        time_t ts = time(NULL);
        struct probe pr;
        double elapsed, remaining, delay;

        for (i = 0; i < N_INTERNAL; i++) {
            uint32_t value = (uint32_t)(next_rand() & 0xffffu);
            send_telemetry(INTERNAL_HOSTS[i], seq++, value);
            tcp_attempt(INTERNAL_HOSTS[i]);
            http_probe(INTERNAL_HOSTS[i], "/", INTERNAL_CONNECT_MS, &pr);
            record_probe(ts, INTERNAL_HOSTS[i], "internal", &pr, &tracker);
        }

        for (i = 0; i < N_EXTERNAL; i++) {
            http_probe(EXTERNAL_HOSTS[i], "/", EXTERNAL_CONNECT_MS, &pr);
            record_probe(ts, EXTERNAL_HOSTS[i], "external", &pr, &tracker);
        }

        maybe_rotate();
        if (iter % 5 == 4)
            readback_and_checkpoint(iter, &tracker);
        iter++;

        elapsed = now_ms() - start;
        remaining = (double)RUN_MS - elapsed;
        if (remaining <= 0.0)
            break;

        delay = 1500.0 + (double)(next_rand() % 1500u);
        if (delay > remaining)
            delay = remaining;
        sleep_ms((long)delay);
    }

    readback_and_checkpoint(iter, &tracker);
    unlink(ROTATED_PATH);
    return 0;
}
