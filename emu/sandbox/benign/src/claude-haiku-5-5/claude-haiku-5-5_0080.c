/*
 * iot_telemetry.c - simulated IoT sensor telemetry task for OpenWrt (musl).
 * Reads simulated temperature/humidity, keeps local logs and state in /tmp,
 * computes simple statistics, and sends telemetry to configured endpoints.
 * Runs for about RUN_SECONDS and exits with status 0.
 */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    2
#define NET_TIMEOUT_MS    1500
#define WINDOW_SIZE       32
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_ROTATE_PATH   "/tmp/iot_telemetry.log.1"
#define STATE_PATH        "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES  4096L
#define DEVICE_ID         "sensor-node-07"
#define SEED_HEX          "9a09cef733d4"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    double temp_c;
    double humidity;
} reading_t;

static uint64_t rng_state;

/* xorshift64* generator, seeded from SEED_HEX for dataset variation. */
static uint64_t rng_next(void)
{
    uint64_t x = rng_state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng_state = x;
    return x * 2685821657736338717ULL;
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 11) / 9007199254740992.0;
}

static double clampd(double v, double lo, double hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/* ---------- simulated sensors ---------- */

static reading_t read_sensors(double *t_state, double *h_state)
{
    reading_t r;

    *t_state = clampd(*t_state + (rng_unit() - 0.5) * 0.4, 15.0, 35.0);
    *h_state = clampd(*h_state + (rng_unit() - 0.5) * 1.5, 20.0, 80.0);

    r.temp_c = *t_state + (rng_unit() - 0.5) * 0.1;
    r.humidity = *h_state + (rng_unit() - 0.5) * 0.1;
    return r;
}

/* ---------- CPU work: parsing, checksums, statistics ---------- */

static uint32_t fnv1a(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    return h;
}

static void window_stats(const double *w, size_t n,
                         double *mean, double *var, double *mn, double *mx)
{
    double sum = 0.0, sq = 0.0;
    *mn = w[0];
    *mx = w[0];
    for (size_t i = 0; i < n; i++) {
        sum += w[i];
        sq += w[i] * w[i];
        if (w[i] < *mn) *mn = w[i];
        if (w[i] > *mx) *mx = w[i];
    }
    *mean = sum / (double)n;
    *var = sq / (double)n - (*mean) * (*mean);
    if (*var < 0.0) *var = 0.0;
}

static uint32_t cpu_work(const char *line, const double *window, size_t n)
{
    uint32_t acc = fnv1a(line);
    double m, v, mn, mx;
    window_stats(window, n, &m, &v, &mn, &mx);

    /* Light arithmetic loop standing in for signal processing. */
    for (int i = 0; i < 20000; i++) {
        acc = acc * 1103515245u + 12345u + (uint32_t)i;
        acc ^= acc >> 7;
    }
    acc ^= (uint32_t)(m * 100.0) ^ (uint32_t)(v * 1000.0);
    return acc;
}

/* ---------- local disk activity under /tmp ---------- */

static int append_line(const char *path, const char *line)
{
    FILE *f = fopen(path, "a");
    if (!f) return -1;
    fputs(line, f);
    fclose(f);
    return 0;
}

static long file_size(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) return -1L;
    return (long)st.st_size;
}

static void rotate_log_if_needed(void)
{
    if (file_size(LOG_PATH) > LOG_ROTATE_BYTES) {
        remove(LOG_ROTATE_PATH);
        rename(LOG_PATH, LOG_ROTATE_PATH);
    }
}

static int read_last_line(const char *path, char *out, size_t cap)
{
    char buf[160];
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    out[0] = '\0';
    while (fgets(buf, sizeof(buf), f)) {
        snprintf(out, cap, "%s", buf);
    }
    fclose(f);
    return 0;
}

static void save_state(unsigned long iter, double t, double h)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) return;
    fprintf(f, "seed=%s iter=%lu temp=%.2f hum=%.2f\n", SEED_HEX, iter, t, h);
    fclose(f);
}

static unsigned long load_state(double *t, double *h)
{
    char buf[128];
    unsigned long iter = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (!f) return 0;
    if (fgets(buf, sizeof(buf), f)) {
        sscanf(buf, "seed=%*s iter=%lu temp=%lf hum=%lf", &iter, t, h);
    }
    fclose(f);
    return iter;
}

/* ---------- networking with short timeouts ---------- */

static int make_addr(const char *ip, unsigned short port, struct sockaddr_in *out)
{
    memset(out, 0, sizeof(*out));
    out->sin_family = AF_INET;
    out->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &out->sin_addr) == 1 ? 0 : -1;
}

static void set_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = NET_TIMEOUT_MS / 1000;
    tv.tv_usec = (NET_TIMEOUT_MS % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

/* Connect with a bounded wait; leaves the socket in blocking mode on success. */
static int tcp_connect_timeout(int fd, const struct sockaddr_in *a, int ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0) return -1;
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)a, sizeof(*a));
    if (rc != 0) {
        if (errno != EINPROGRESS) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
        struct pollfd p;
        p.fd = fd;
        p.events = POLLOUT;
        p.revents = 0;
        if (poll(&p, 1, ms) <= 0) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
        int err = 0;
        socklen_t el = sizeof(err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) != 0 || err != 0) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return 0;
}

static int send_udp_telemetry(const char *ip, unsigned short port, const char *payload)
{
    struct sockaddr_in a;
    ssize_t n;
    int fd;

    if (make_addr(ip, port, &a) != 0) return -1;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    set_timeouts(fd);
    n = sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&a, sizeof(a));
    close(fd);
    return n < 0 ? -1 : 0;
}

static int tcp_probe(const struct sockaddr_in *a)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int rc;
    if (fd < 0) return -1;
    set_timeouts(fd);
    rc = tcp_connect_timeout(fd, a, NET_TIMEOUT_MS);
    close(fd);
    return rc;
}

/* Minimal HTTP/1.0 GET; returns number of response bytes read, or -1. */
static long http_get(const char *host, const struct sockaddr_in *a, const char *path)
{
    char req[512];
    char buf[256];
    long total = 0;
    ssize_t n;
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0) return -1;
    set_timeouts(fd);

    if (tcp_connect_timeout(fd, a, NET_TIMEOUT_MS) != 0) {
        close(fd);
        return -1;
    }

    snprintf(req, sizeof(req),
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: %s/1.0\r\nConnection: close\r\n\r\n",
             path, host, DEVICE_ID);

    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    while (total < 1024) {
        n = recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) break;
        total += (long)n;
    }

    close(fd);
    return total;
}

static int resolve_ipv4(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL) {
        return -1;
    }
    memcpy(out, res->ai_addr, sizeof(*out));
    freeaddrinfo(res);
    return 0;
}

static void net_internal(double t, double h)
{
    char payload[160];
    struct sockaddr_in a;

    snprintf(payload, sizeof(payload),
             "{\"dev\":\"%s\",\"t\":%.2f,\"h\":%.2f}", DEVICE_ID, t, h);

    send_udp_telemetry(internal_hosts[0], 5683, payload);

    if (make_addr(internal_hosts[1], 8080, &a) == 0) {
        tcp_probe(&a);
    }

    if (make_addr(internal_hosts[2], 80, &a) == 0) {
        http_get(internal_hosts[2], &a, "/api/telemetry");
    }
}

static void net_external(void)
{
    struct sockaddr_in a;
    size_t i;

    for (i = 0; i < sizeof(external_hosts) / sizeof(external_hosts[0]); i++) {
        if (resolve_ipv4(external_hosts[i], &a) == 0) {
            http_get(external_hosts[i], &a, "/");
        }
    }
}

/* ---------- main loop ---------- */

int main(void)
{
    double t_state = 22.0;
    double h_state = 45.0;
    double window[WINDOW_SIZE];
    size_t wn = 0;
    size_t wpos = 0;
    unsigned long iter;
    time_t start, now;

    rng_state = strtoull(SEED_HEX, NULL, 16) | 1ULL;

    iter = load_state(&t_state, &h_state);
    start = time(NULL);

    while ((now = time(NULL)) - start < RUN_SECONDS) {
        reading_t r;
        char line[160];
        char last[160];
        long ts;
        double lt, lh;
        uint32_t digest;

        iter++;

        r = read_sensors(&t_state, &h_state);

        window[wpos] = r.temp_c;
        wpos = (wpos + 1) % WINDOW_SIZE;
        if (wn < WINDOW_SIZE) wn++;

        snprintf(line, sizeof(line), "%ld,%.2f,%.2f\n",
                 (long)now, r.temp_c, r.humidity);
        append_line(LOG_PATH, line);
        rotate_log_if_needed();

        if (read_last_line(LOG_PATH, last, sizeof(last)) == 0 &&
            sscanf(last, "%ld,%lf,%lf", &ts, &lt, &lh) == 3) {
            digest = cpu_work(last, window, wn);
        } else {
            digest = cpu_work(line, window, wn);
        }
        (void)digest;

        net_internal(r.temp_c, r.humidity);
        net_external();

        if (iter % 5 == 0) {
            save_state(iter, r.temp_c, r.humidity);
        }
        if (iter % 10 == 0) {
            remove(LOG_ROTATE_PATH);
        }

        sleep(LOOP_SLEEP_SEC);
    }

    save_state(iter, t_state, h_state);
    return 0;
}
