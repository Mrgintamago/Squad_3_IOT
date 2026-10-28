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
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS       120
#define IOT_DIR           "/tmp/iot_telemetry"
#define LOG_PATH          "/tmp/iot_telemetry/readings.log"
#define LOG_ROTATED       "/tmp/iot_telemetry/readings.log.1"
#define STATE_PATH        "/tmp/iot_telemetry/state.txt"
#define LOG_ROTATE_BYTES  4096
#define NET_TIMEOUT_MS    800
#define WINDOW            16
#define DEVICE_SEED       0xa4b2e6035186ULL

/* ---------- small deterministic PRNG (xorshift64) ---------- */

static uint64_t rng_state = DEVICE_SEED;

static uint64_t rng_next(void)
{
    uint64_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    rng_state = x;
    return x;
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 11) * (1.0 / 9007199254740992.0);
}

/* ---------- simulated sensors ---------- */

typedef struct {
    double temp_c;
    double humidity;
} reading_t;

static reading_t read_sensors(unsigned long tick)
{
    reading_t r;
    unsigned long phase = tick % 40UL;
    unsigned long tri = (phase < 20UL) ? phase : (40UL - phase);

    r.temp_c = 18.0 + (double)tri * 0.25 + (rng_unit() - 0.5) * 0.4;
    r.humidity = 45.0 + (double)((tick * 7UL) % 25UL) + (rng_unit() - 0.5) * 2.0;
    return r;
}

/* ---------- CPU helpers: checksum, statistics, median ---------- */

static uint32_t fnv1a(const char *data, size_t len)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; i++) {
        h ^= (unsigned char)data[i];
        h *= 16777619u;
    }
    return h;
}

typedef struct {
    unsigned long count;
    double mean;
    double m2;
    double min;
    double max;
} running_stats_t;

static void stats_add(running_stats_t *s, double x)
{
    double delta;

    if (s->count == 0) {
        s->min = x;
        s->max = x;
    } else {
        if (x < s->min) s->min = x;
        if (x > s->max) s->max = x;
    }
    s->count++;
    delta = x - s->mean;
    s->mean += delta / (double)s->count;
    s->m2 += delta * (x - s->mean);
}

static double stats_stddev(const running_stats_t *s)
{
    if (s->count < 2) return 0.0;
    return sqrt_approx(s->m2 / (double)(s->count - 1));
}

static double sqrt_approx(double v)
{
    double g;
    int i;

    if (v <= 0.0) return 0.0;
    g = v > 1.0 ? v : 1.0;
    for (i = 0; i < 20; i++)
        g = 0.5 * (g + v / g);
    return g;
}

static double window_buf[WINDOW];
static int window_n;

static void window_push(double v)
{
    if (window_n < WINDOW) {
        window_buf[window_n++] = v;
    } else {
        memmove(window_buf, window_buf + 1, (WINDOW - 1) * sizeof(double));
        window_buf[WINDOW - 1] = v;
    }
}

static double window_median(void)
{
    double tmp[WINDOW];
    int i, j;

    if (window_n == 0) return 0.0;
    memcpy(tmp, window_buf, (size_t)window_n * sizeof(double));
    for (i = 1; i < window_n; i++) {
        double key = tmp[i];
        j = i - 1;
        while (j >= 0 && tmp[j] > key) {
            tmp[j + 1] = tmp[j];
            j--;
        }
        tmp[j + 1] = key;
    }
    if (window_n % 2) return tmp[window_n / 2];
    return 0.5 * (tmp[window_n / 2 - 1] + tmp[window_n / 2]);
}

/* ---------- file handling under /tmp only ---------- */

static void ensure_dir(void)
{
    mkdir(IOT_DIR, 0755);   /* EEXIST is fine */
}

static void rotate_log_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) != 0) return;
    if (st.st_size < LOG_ROTATE_BYTES) return;

    remove(LOG_ROTATED);
    rename(LOG_PATH, LOG_ROTATED);
}

static int append_reading(const char *line)
{
    FILE *fp = fopen(LOG_PATH, "a");
    if (!fp) return -1;
    fputs(line, fp);
    fclose(fp);
    return 0;
}

static int read_last_line(char *out, size_t cap)
{
    FILE *fp = fopen(LOG_PATH, "r");
    char buf[256];
    int found = 0;

    if (!fp) return -1;
    out[0] = '\0';
    while (fgets(buf, sizeof buf, fp)) {
        strncpy(out, buf, cap - 1);
        out[cap - 1] = '\0';
        found = 1;
    }
    fclose(fp);
    return found ? 0 : -1;
}

static int write_state(unsigned long tick, const running_stats_t *ts, uint32_t cks)
{
    FILE *fp = fopen(STATE_PATH, "w");
    if (!fp) return -1;
    fprintf(fp, "tick=%lu\ncount=%lu\ntemp_mean=%.3f\ntemp_min=%.2f\ntemp_max=%.2f\nlast_cks=%08lx\n",
            tick, ts->count, ts->mean, ts->min, ts->max, (unsigned long)cks);
    fclose(fp);
    return 0;
}

/* ---------- networking helpers (all with timeouts) ---------- */

static void set_socket_timeouts(int fd, int ms)
{
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Connect with a bounded wait; leaves the socket in blocking mode on success. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int ms)
{
    int fl = fcntl(fd, F_GETFL, 0);
    fd_set wfds;
    struct timeval tv;
    int err = 0;
    socklen_t elen = sizeof err;

    if (fl < 0 || fcntl(fd, F_SETFL, fl | O_NONBLOCK) < 0)
        return -1;

    if (connect(fd, sa, len) != 0) {
        if (errno != EINPROGRESS)
            return -1;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0)
            return -1;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) != 0 || err != 0)
            return -1;
    }

    fcntl(fd, F_SETFL, fl & ~O_NONBLOCK);
    return 0;
}

static void udp_send_telemetry(const char *ip, unsigned short port, const char *payload)
{
    struct sockaddr_in dst;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0) return;
    memset(&dst, 0, sizeof dst);
    dst.sin_family = AF_INET;
    dst.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &dst.sin_addr) == 1) {
        set_socket_timeouts(fd, NET_TIMEOUT_MS);
        sendto(fd, payload, strlen(payload), 0,
               (struct sockaddr *)&dst, sizeof dst);
    }
    close(fd);
}

/* TCP connection attempt only; returns 0 if the handshake completed. */
static int tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in dst;
    int fd, rc = -1;

    memset(&dst, 0, sizeof dst);
    dst.sin_family = AF_INET;
    dst.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &dst.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    set_socket_timeouts(fd, NET_TIMEOUT_MS);
    if (connect_timeout(fd, (struct sockaddr *)&dst, sizeof dst, NET_TIMEOUT_MS) == 0)
        rc = 0;
    close(fd);
    return rc;
}

/* Simple HTTP/1.0 GET; returns number of response bytes read, or -1. */
static int http_get(const struct sockaddr_in *dst, const char *host, const char *path)
{
    char req[512];
    char resp[256];
    int fd, n, rc = -1;
    ssize_t got;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    if (connect_timeout(fd, (const struct sockaddr *)dst, sizeof *dst, NET_TIMEOUT_MS) == 0) {
        set_socket_timeouts(fd, NET_TIMEOUT_MS);
        n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                     path, host);
        if (n > 0 && (size_t)n < sizeof req &&
            send(fd, req, (size_t)n, 0) == n) {
            got = recv(fd, resp, sizeof resp, 0);
            if (got > 0)
                rc = (int)got;
        }
    }
    close(fd);
    return rc;
}

/* Resolve a host name (IPv4) and fetch "/" on port 80. */
static void external_check(const char *host)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in dst;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return;

    memcpy(&dst, res->ai_addr, sizeof dst);
    dst.sin_port = htons(80);
    freeaddrinfo(res);

    http_get(&dst, host, "/");
}

static void internal_checks(void)
{
    struct sockaddr_in dst;
    int fd;

    udp_send_telemetry("172.50.0.1", 9000, "telemetry:temp,hum\n");
    udp_send_telemetry("172.50.0.2", 9000, "telemetry:temp,hum\n");

    tcp_probe("172.50.0.1", 80);
    tcp_probe("192.168.1.1", 80);

    memset(&dst, 0, sizeof dst);
    dst.sin_family = AF_INET;
    dst.sin_port = htons(80);
    if (inet_pton(AF_INET, "172.50.0.2", &dst.sin_addr) == 1)
        http_get(&dst, "172.50.0.2", "/api/telemetry");

    fd = -1; /* no persistent sockets kept open */
    (void)fd;
}

/* ---------- main loop ---------- */

static void sleep_seconds(unsigned int s)
{
    if (s > 0) sleep(s);
}

int main(void)
{
    static const char *external_hosts[] = {
        "www.google.com",
        "www.bing.com",
        "example.com"
    };
    const size_t n_external = sizeof external_hosts / sizeof external_hosts[0];
    time_t start = time(NULL);
    unsigned long tick = 0;
    running_stats_t temp_stats;
    running_stats_t hum_stats;
    char line[256];
    char last[256];
    char cks_buf[16];

    memset(&temp_stats, 0, sizeof temp_stats);
    memset(&hum_stats, 0, sizeof hum_stats);

    ensure_dir();

    for (;;) {
        time_t now = time(NULL);
        double elapsed = difftime(now, start);
        reading_t r;
        int line_len;
        uint32_t cks;
        unsigned int sleep_s;
        double remaining;

        if (elapsed >= RUN_SECONDS)
            break;

        /* sensors */
        r = read_sensors(tick);
        stats_add(&temp_stats, r.temp_c);
        stats_add(&hum_stats, r.humidity);
        window_push(r.temp_c);

        /* CPU work: format, checksum, median */
        line_len = snprintf(line, sizeof line,
                            "ts=%ld tick=%lu temp=%.2f hum=%.2f\n",
                            (long)now, tick, r.temp_c, r.humidity);
        if (line_len < 0 || (size_t)line_len >= sizeof line)
            line_len = (int)strlen(line);
        cks = fnv1a(line, (size_t)line_len);
        snprintf(cks_buf, sizeof cks_buf, "%08lx", (unsigned long)cks);
        (void)window_median();

        /* disk: rotate, append, read back */
        ensure_dir();
        rotate_log_if_needed();
        append_reading(line);
        if (read_last_line(last, sizeof last) == 0) {
            double parsed_t = 0.0, parsed_h = 0.0;
            if (sscanf(last, "ts=%*ld tick=%*lu temp=%lf hum=%lf",
                       &parsed_t, &parsed_h) == 2) {
                (void)(parsed_t + parsed_h);
            }
        }
        write_state(tick, &temp_stats, cks);

        /* network: internal endpoints then external hosts */
        internal_checks();
        for (size_t i = 0; i < n_external; i++)
            external_check(external_hosts[i]);

        /* sleep with jitter, capped to the remaining run time */
        remaining = (double)RUN_SECONDS - difftime(time(NULL), start);
        if (remaining <= 0.0)
            break;
        sleep_s = 2u + (unsigned int)(rng_next() % 3u);
        if ((double)sleep_s > remaining)
            sleep_s = (unsigned int)remaining;
        sleep_seconds(sleep_s);

        tick++;
    }

    (void)hum_stats;
    return 0;
}
