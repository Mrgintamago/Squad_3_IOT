/*
 * telemetry_node.c - sensor telemetry task for an OpenWrt device.
 * Plain C99 + POSIX, musl compatible. No shell, no system()/popen().
 */
#define _POSIX_C_SOURCE 200809L

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include <sys/time.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define RUN_SECONDS         120
#define DEVICE_SEED         0x6c8b7eeb314fULL
#define IO_TIMEOUT_SEC      2
#define CONNECT_TIMEOUT     2
#define TELEMETRY_PORT      5514
#define NUM_SENSORS         4
#define SAMPLES_PER_ITER    16
#define LOG_PATH            "/tmp/telemetry.log"
#define LOG_ROTATED_PATH    "/tmp/telemetry.log.1"
#define LOG_ROTATE_BYTES    4096L
#define READINGS_PATH       "/tmp/telemetry_readings.csv"
#define READINGS_MAX_BYTES  8192L
#define STATE_PATH          "/tmp/telemetry_state.dat"

static const char *const internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *const external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static const char *const sensor_names[NUM_SENSORS]   = { "temp_c", "humidity_pct", "pressure_hpa", "volts" };
static const double sensor_base[NUM_SENSORS]        = { 21.5, 48.0, 1013.0, 3.3 };
static const double sensor_jitter[NUM_SENSORS]      = { 0.8, 2.0, 1.5, 0.05 };

struct stats {
    double mean;
    double min;
    double max;
    double variance;
};

static uint64_t rng_state;

static uint64_t rng_next(void)
{
    uint64_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    rng_state = x;
    return x;
}

/* uniform double in [lo, hi) */
static double rng_range(double lo, double hi)
{
    return lo + (hi - lo) * ((double)(rng_next() >> 11) / 9007199254740992.0);
}

static double monotonic_seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void log_msg(const char *fmt, ...)
{
    va_list ap;
    struct stat st;
    FILE *f;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_ROTATED_PATH);

    f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static uint32_t crc32_buf(uint32_t crc, const unsigned char *buf, size_t len)
{
    size_t i;
    int k;

    crc = ~crc;
    for (i = 0; i < len; i++) {
        crc ^= buf[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void compute_stats(const double *v, size_t n, struct stats *s)
{
    double sum = 0.0, var = 0.0;
    size_t i;

    s->min = s->max = v[0];
    for (i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < s->min) s->min = v[i];
        if (v[i] > s->max) s->max = v[i];
    }
    s->mean = sum / (double)n;
    for (i = 0; i < n; i++)
        var += (v[i] - s->mean) * (v[i] - s->mean);
    s->variance = var / (double)n;
}

/* ---------- network helpers (all bounded by timeouts) ---------- */

static void set_io_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_with_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags, rc, err = 0;
    socklen_t el = sizeof err;
    fd_set wfds;
    struct timeval tv;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        fcntl(fd, F_SETFL, flags);
        return -1;
    }
    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            fcntl(fd, F_SETFL, flags);
            errno = (rc == 0) ? ETIMEDOUT : errno;
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err != 0) {
            fcntl(fd, F_SETFL, flags);
            errno = err;
            return -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return 0;
}

static int open_tcp_to(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_io_timeouts(fd);
    if (connect_with_timeout(fd, (struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void udp_telemetry(const char *ip, int port, const char *payload)
{
    struct sockaddr_in sa;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    set_io_timeouts(fd);
    if (sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa) < 0)
        log_msg("udp %s:%d send failed: %s", ip, port, strerror(errno));
    close(fd);
}

static void tcp_probe(const char *ip, int port)
{
    int fd = open_tcp_to(ip, port);

    if (fd < 0) {
        log_msg("tcp probe %s:%d unreachable", ip, port);
        return;
    }
    log_msg("tcp probe %s:%d connected", ip, port);
    close(fd);
}

/* Sends a GET on an already-connected socket; returns bytes received, status via *status. */
static long http_exchange(int fd, const char *host, int *status)
{
    char req[512];
    char buf[1024];
    int len;
    ssize_t n;
    long total = 0;
    int first = 1;

    *status = -1;
    len = snprintf(req, sizeof req,
                   "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                   host);
    if (len <= 0 || (size_t)len >= sizeof req)
        return -1;
    if (send(fd, req, (size_t)len, 0) != len)
        return -1;

    while ((n = recv(fd, buf, sizeof buf - 1, 0)) > 0) {
        if (first) {
            buf[n] = '\0';
            (void)sscanf(buf, "HTTP/%*d.%*d %d", status);
            first = 0;
        }
        total += (long)n;
        if (total > 65536L)
            break;
    }
    return total;
}

static void http_get_internal(const char *ip)
{
    int fd, status = -1;
    long n;

    fd = open_tcp_to(ip, 80);
    if (fd < 0) {
        log_msg("http %s unreachable", ip);
        return;
    }
    n = http_exchange(fd, ip, &status);
    close(fd);
    log_msg("http ip=%s status=%d bytes=%ld", ip, status, n);
}

static void http_get_external(const char *name)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    char ip[INET_ADDRSTRLEN] = "?";
    int rc, fd, status = -1;
    long n;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(name, "80", &hints, &res);
    if (rc != 0 || res == NULL) {
        log_msg("dns %s failed: %s", name, gai_strerror(rc));
        return;
    }
    inet_ntop(AF_INET, &((struct sockaddr_in *)res->ai_addr)->sin_addr, ip, sizeof ip);
    log_msg("dns %s -> %s", name, ip);

    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        freeaddrinfo(res);
        return;
    }
    set_io_timeouts(fd);
    if (connect_with_timeout(fd, res->ai_addr, res->ai_addrlen, CONNECT_TIMEOUT) == 0) {
        n = http_exchange(fd, name, &status);
        log_msg("http host=%s status=%d bytes=%ld", name, status, n);
    } else {
        log_msg("connect %s:80 failed", ip);
    }
    close(fd);
    freeaddrinfo(res);
}

/* ---------- file helpers ---------- */

/* Appends this iteration's samples, then reads the file back and returns its CRC. */
static uint32_t append_readings(unsigned iter, double readings[][SAMPLES_PER_ITER])
{
    static unsigned char back[READINGS_MAX_BYTES];
    struct stat st;
    FILE *f;
    size_t got;
    int s, k;

    if (stat(READINGS_PATH, &st) == 0 && st.st_size >= READINGS_MAX_BYTES)
        remove(READINGS_PATH);

    f = fopen(READINGS_PATH, "a");
    if (f) {
        for (s = 0; s < NUM_SENSORS; s++)
            for (k = 0; k < SAMPLES_PER_ITER; k++)
                fprintf(f, "%u,%s,%.3f\n", iter, sensor_names[s], readings[s][k]);
        fclose(f);
    }

    f = fopen(READINGS_PATH, "r");
    if (!f)
        return 0;
    got = fread(back, 1, sizeof back, f);
    fclose(f);
    return crc32_buf(0, back, got);
}

/* Reads the previous state, writes the new one, returns the previous iteration number. */
static unsigned persist_state(unsigned iter, uint32_t digest)
{
    FILE *f;
    unsigned prev_iter = 0, prev_digest = 0;

    f = fopen(STATE_PATH, "r");
    if (f) {
        if (fscanf(f, "%u %x", &prev_iter, &prev_digest) != 2)
            prev_iter = 0;
        fclose(f);
    }

    f = fopen(STATE_PATH, "w");
    if (f) {
        fprintf(f, "%u %08x\n", iter, (unsigned)digest);
        fclose(f);
    }
    return prev_iter;
}

static void housekeeping(unsigned iter)
{
    if (iter % 10 == 0) {
        remove(READINGS_PATH);
        remove(LOG_ROTATED_PATH);
        log_msg("housekeeping iter=%u removed stale files", iter);
    }
}

/* ---------- main ---------- */

int main(void)
{
    static double sensor_val[NUM_SENSORS];
    static double readings[NUM_SENSORS][SAMPLES_PER_ITER];
    struct stats st[NUM_SENSORS];
    char payload[192];
    double start, elapsed, remaining;
    unsigned iter = 0, prev_iter, wait, i;
    uint32_t digest;
    int s, k;

    rng_state = DEVICE_SEED ^ 0x9E3779B97F4A7C15ULL;
    if (rng_state == 0)
        rng_state = 1;

    for (s = 0; s < NUM_SENSORS; s++)
        sensor_val[s] = sensor_base[s];

    start = monotonic_seconds();
    log_msg("telemetry start seed=%012llx", (unsigned long long)DEVICE_SEED);

    for (;;) {
        elapsed = monotonic_seconds() - start;
        remaining = (double)RUN_SECONDS - elapsed;
        if (remaining <= 0.0)
            break;

        iter++;

        /* simulate sensor sampling and compute statistics */
        for (s = 0; s < NUM_SENSORS; s++) {
            sensor_val[s] += rng_range(-sensor_jitter[s] / 10.0, sensor_jitter[s] / 10.0);
            for (k = 0; k < SAMPLES_PER_ITER; k++)
                readings[s][k] = sensor_val[s] + rng_range(-sensor_jitter[s], sensor_jitter[s]);
            compute_stats(readings[s], SAMPLES_PER_ITER, &st[s]);
        }

        /* checksum over the whole sample block */
        digest = crc32_buf(0, (const unsigned char *)readings, sizeof readings);

        /* state file: read previous, write current */
        prev_iter = persist_state(iter, digest);
        if (prev_iter != 0 && prev_iter + 1 != iter)
            log_msg("state gap detected prev=%u cur=%u", prev_iter, iter);

        /* readings file: append, read back, checksum */
        digest ^= append_readings(iter, readings);

        log_msg("iter=%u temp mean=%.2f min=%.2f max=%.2f var=%.4f crc=%08x",
                iter, st[0].mean, st[0].min, st[0].max, st[0].variance, (unsigned)digest);

        /* telemetry and connectivity to internal and external endpoints */
        for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
            snprintf(payload, sizeof payload,
                     "dev=OPENWRT-%06llx seq=%u crc=%08x temp_mean=%.2f hum_mean=%.2f",
                     (unsigned long long)(DEVICE_SEED & 0xFFFFFFULL), iter, (unsigned)digest,
                     st[0].mean, st[1].mean);
            udp_telemetry(internal_hosts[i], TELEMETRY_PORT, payload);
            tcp_probe(internal_hosts[i], 80);
            http_get_internal(internal_hosts[i]);
        }

        for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++)
            http_get_external(external_hosts[i]);

        housekeeping(iter);

        /* pause between iterations, never past the run budget */
        wait = 3u + (unsigned)(rng_next() % 4u);
        elapsed = monotonic_seconds() - start;
        remaining = (double)RUN_SECONDS - elapsed;
        if (remaining <= 0.0)
            break;
        if ((double)wait > remaining)
            wait = (unsigned)remaining + 1u;
        sleep(wait);
    }

    log_msg("telemetry done after %u iterations", iter);
    return 0;
}
