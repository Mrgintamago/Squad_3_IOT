#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    2
#define NET_TIMEOUT_MS    1000
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_ROTATE_PATH   "/tmp/iot_telemetry.log.1"
#define STATE_PATH        "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES  4096L
#define RING_SIZE         64
#define DEVICE_ID         "OWRT-ENV-01"
#define VARIATION_SEED    0x6eedba13d729ULL

static const char *udp_targets[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

typedef struct {
    double mean;
    double m2;
    double min;
    double max;
    unsigned long n;
} stats_t;

typedef struct {
    int ring[RING_SIZE];
    int count;
} ring_t;

static uint64_t rng_state = VARIATION_SEED;

static uint64_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return rng_state >> 11;
}

static double rng_unit(void)
{
    return (double)(rng_next() & 0xFFFFFFFFu) / 4294967296.0;
}

/* Simulated sensors: temperature (C) and relative humidity (%) */
static void sensor_sample(double *temp, double *hum)
{
    *temp = 22.0 + (rng_unit() - 0.5) * 4.0;
    *hum  = 45.0 + (rng_unit() - 0.5) * 10.0;
}

/* Welford running statistics */
static void stats_push(stats_t *s, double x)
{
    double delta;

    if (s->n == 0) {
        s->min = x;
        s->max = x;
    } else {
        if (x < s->min) s->min = x;
        if (x > s->max) s->max = x;
    }
    s->n++;
    delta = x - s->mean;
    s->mean += delta / (double)s->n;
    s->m2 += delta * (x - s->mean);
}

static double stats_stddev(const stats_t *s)
{
    if (s->n < 2) return 0.0;
    return __builtin_sqrt(s->m2 / (double)(s->n - 1));
}

static uint32_t crc32_update(uint32_t crc, const void *buf, size_t len)
{
    const unsigned char *p = buf;
    size_t i;
    int k;

    crc = ~crc;
    for (i = 0; i < len; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void ring_push(ring_t *r, int v)
{
    if (r->count < RING_SIZE) {
        r->ring[r->count++] = v;
    } else {
        memmove(r->ring, r->ring + 1, sizeof(int) * (RING_SIZE - 1));
        r->ring[RING_SIZE - 1] = v;
    }
}

/* Median of the ring buffer via insertion sort on a copy */
static int ring_median(const ring_t *r)
{
    int tmp[RING_SIZE];
    int i, j, key;

    if (r->count == 0) return 0;
    memcpy(tmp, r->ring, sizeof(int) * (size_t)r->count);
    for (i = 1; i < r->count; i++) {
        key = tmp[i];
        j = i - 1;
        while (j >= 0 && tmp[j] > key) {
            tmp[j + 1] = tmp[j];
            j--;
        }
        tmp[j + 1] = key;
    }
    return tmp[r->count / 2];
}

static void log_rotate_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) != 0) return;
    if ((long)st.st_size < LOG_ROTATE_BYTES) return;

    remove(LOG_ROTATE_PATH);
    rename(LOG_PATH, LOG_ROTATE_PATH);
}

static void log_append_reading(time_t ts, double temp, double hum, uint32_t crc)
{
    FILE *f = fopen(LOG_PATH, "a");

    if (!f) return;
    fprintf(f, "%ld,%s,%.2f,%.2f,%08lx\n",
            (long)ts, DEVICE_ID, temp, hum, (unsigned long)crc);
    fclose(f);
}

/* Read back the last line of the log and count total lines */
static unsigned long log_readback(void)
{
    FILE *f = fopen(LOG_PATH, "r");
    char line[128];
    char last[128] = "";
    unsigned long lines = 0;

    if (!f) return 0;
    while (fgets(line, sizeof(line), f)) {
        strcpy(last, line);
        lines++;
    }
    fclose(f);

    if (last[0] != '\0') {
        long ts;
        double t, h;
        unsigned long c;
        if (sscanf(last, "%ld,%*[^,],%lf,%lf,%lx", &ts, &t, &h, &c) == 4) {
            (void)ts; (void)t; (void)h; (void)c;
        }
    }
    return lines;
}

static void state_save(unsigned long iter, const stats_t *ts, const stats_t *hs)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f) return;
    fprintf(f, "%lu\n%lu %.6f %.6f %.6f %.6f %.6f %.6f\n%lu %.6f %.6f %.6f %.6f %.6f %.6f\n",
            iter,
            ts->n, ts->mean, ts->m2, ts->min, ts->max, 0.0, 0.0,
            hs->n, hs->mean, hs->m2, hs->min, hs->max, 0.0, 0.0);
    fclose(f);
}

static unsigned long state_load(stats_t *ts, stats_t *hs)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned long iter = 0;
    double a, b, c, d, e, g;
    unsigned long n;

    memset(ts, 0, sizeof(*ts));
    memset(hs, 0, sizeof(*hs));
    if (!f) return 0;

    if (fscanf(f, "%lu", &iter) != 1) iter = 0;
    if (fscanf(f, "%lu %lf %lf %lf %lf %lf %lf", &n, &a, &b, &c, &d, &e, &g) == 7) {
        ts->n = n; ts->mean = a; ts->m2 = b; ts->min = c; ts->max = d;
    }
    if (fscanf(f, "%lu %lf %lf %lf %lf %lf %lf", &n, &a, &b, &c, &d, &e, &g) == 7) {
        hs->n = n; hs->mean = a; hs->m2 = b; hs->min = c; hs->max = d;
    }
    fclose(f);
    return iter;
}

static int set_timeouts(int fd, int ms)
{
    struct timeval tv;

    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) != 0) return -1;
    if (setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) != 0) return -1;
    return 0;
}

/* Connect with a bounded wait; leaves the socket in blocking mode on success */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int err = 0;
    socklen_t el = sizeof(err);
    struct pollfd p;

    if (flags < 0) return -1;
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0) return -1;

    if (connect(fd, sa, len) != 0) {
        if (errno != EINPROGRESS) return -1;
        p.fd = fd;
        p.events = POLLOUT;
        p.revents = 0;
        if (poll(&p, 1, ms) <= 0) return -1;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) != 0) return -1;
        if (err != 0) return -1;
    }

    if (fcntl(fd, F_SETFL, flags) != 0) return -1;
    return 0;
}

static void udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0) return;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(9000);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        set_timeouts(fd, NET_TIMEOUT_MS);
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof(sa));
    }
    close(fd);
}

static void tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0) return;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        if (connect_timeout(fd, (struct sockaddr *)&sa, sizeof(sa), NET_TIMEOUT_MS) == 0) {
            /* Connected: nothing further to send for a probe */
        }
    }
    close(fd);
}

/* Send a simple HTTP/1.0 GET and read a small reply; failures are silent */
static long http_get(const struct sockaddr_in *sa, const char *host, const char *path)
{
    char req[256];
    char buf[256];
    long total = 0;
    int fd, i;
    ssize_t n;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    if (connect_timeout(fd, (const struct sockaddr *)sa, sizeof(*sa), NET_TIMEOUT_MS) != 0) {
        close(fd);
        return -1;
    }
    set_timeouts(fd, NET_TIMEOUT_MS);

    snprintf(req, sizeof(req),
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: %s\r\nConnection: close\r\n\r\n",
             path, host, DEVICE_ID);

    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    for (i = 0; i < 4; i++) {
        n = recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) break;
        total += (long)n;
    }

    close(fd);
    return total;
}

static void http_internal(const char *ip)
{
    struct sockaddr_in sa;

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(80);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) return;
    http_get(&sa, ip, "/status");
}

static void http_external(const char *host)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in sa;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    /* Resolver timeouts are governed by the system resolver configuration */
    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL) {
        if (res) freeaddrinfo(res);
        return;
    }

    memcpy(&sa, res->ai_addr, sizeof(sa));
    sa.sin_port = htons(80);
    freeaddrinfo(res);

    http_get(&sa, host, "/");
}

static void network_step(unsigned long iter, const double *temp, const double *hum)
{
    char payload[160];
    size_t i;

    snprintf(payload, sizeof(payload),
             "{\"dev\":\"%s\",\"seq\":%lu,\"t\":%.2f,\"h\":%.2f}",
             DEVICE_ID, iter, *temp, *hum);

    for (i = 0; i < sizeof(udp_targets) / sizeof(udp_targets[0]); i++)
        udp_telemetry(udp_targets[i], payload);

    tcp_probe("172.50.0.2", 8080);
    http_internal("192.168.1.1");
    http_external(external_hosts[iter % N_EXTERNAL]);
}

int main(void)
{
    stats_t temp_stats, hum_stats;
    ring_t ring;
    unsigned long iter;
    unsigned long log_lines = 0;
    time_t start, now;
    int i;

    rng_state ^= (uint64_t)time(NULL);
    memset(&ring, 0, sizeof(ring));

    iter = state_load(&temp_stats, &hum_stats);
    start = time(NULL);

    while (1) {
        double temp, hum;
        uint32_t crc;
        int med;

        now = time(NULL);
        if (now - start >= RUN_SECONDS) break;

        /* Sample sensors and accumulate statistics */
        for (i = 0; i < 16; i++) {
            sensor_sample(&temp, &hum);
            stats_push(&temp_stats, temp);
            stats_push(&hum_stats, hum);
            ring_push(&ring, (int)(temp * 100.0));
        }
        sensor_sample(&temp, &hum);

        /* CPU work: checksum and median over recent readings */
        crc = crc32_update(0, ring.ring, sizeof(int) * (size_t)ring.count);
        med = ring_median(&ring);
        (void)med;

        log_rotate_if_needed();
        log_append_reading(now, temp, hum, crc);

        if (iter % 5 == 0)
            log_lines = log_readback();

        network_step(iter, &temp, &hum);

        state_save(iter, &temp_stats, &hum_stats);
        iter++;

        now = time(NULL);
        if (now - start >= RUN_SECONDS) break;
        sleep(LOOP_SLEEP_SEC);
    }

    (void)log_lines;
    (void)stats_stddev(&temp_stats);
    remove(LOG_ROTATE_PATH);
    return 0;
}
