#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS           120
#define SLEEP_SECONDS         5
#define IO_TIMEOUT_SEC        2
#define CONNECT_TIMEOUT_SEC   2
#define TELEMETRY_PORT        9999
#define HTTP_PORT             80
#define HTTP_BUF_SIZE         4096
#define MAX_RESPONSE_BYTES    65536
#define LOG_PATH              "/tmp/iotmon.log"
#define LOG_BAK_PATH          "/tmp/iotmon.log.1"
#define READINGS_PATH         "/tmp/iotmon_readings.csv"
#define READINGS_BAK_PATH     "/tmp/iotmon_readings.csv.1"
#define STATE_PATH           "/tmp/iotmon.state"
#define LOG_MAX_BYTES         (64 * 1024)
#define READINGS_MAX_BYTES    (256 * 1024)
#define READINGS_ROTATE_EVERY 8
#define TARGET_COUNT          6

static const uint64_t VARIATION_SEED = 0xe8ba61600d1dULL;

static const char *internal_hosts[3] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[3] = { "www.google.com", "www.bing.com", "example.com" };

static const char *target_names[TARGET_COUNT] = {
    "tcp:172.50.0.1", "tcp:172.50.0.2", "tcp:192.168.1.1",
    "http:www.google.com", "http:www.bing.com", "http:example.com"
};

typedef struct {
    unsigned long count;
    double mean;
    double m2;
    double min;
    double max;
} stats_t;

static void stats_reset(stats_t *s)
{
    s->count = 0;
    s->mean = 0.0;
    s->m2 = 0.0;
    s->min = 0.0;
    s->max = 0.0;
}

/* Welford's online mean/variance */
static void stats_add(stats_t *s, double x)
{
    double delta;

    if (s->count == 0 || x < s->min)
        s->min = x;
    if (s->count == 0 || x > s->max)
        s->max = x;

    s->count++;
    delta = x - s->mean;
    s->mean += delta / (double)s->count;
    s->m2 += delta * (x - s->mean);
}

static double mono_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

static long wall_sec(void)
{
    return (long)time(NULL);
}

static uint32_t fnv1a_update(uint32_t h, const void *data, size_t len)
{
    const unsigned char *p = data;
    size_t i;

    for (i = 0; i < len; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static uint32_t fnv1a(const void *data, size_t len)
{
    return fnv1a_update(2166136261u, data, len);
}

static void rotate_if_big(const char *path, const char *bak, long max_bytes)
{
    struct stat st;

    if (stat(path, &st) == 0 && (long)st.st_size > max_bytes) {
        unlink(bak);
        rename(path, bak);
    }
}

static void log_msg(const char *fmt, ...)
{
    va_list ap;
    FILE *f;

    rotate_if_big(LOG_PATH, LOG_BAK_PATH, LOG_MAX_BYTES);

    f = fopen(LOG_PATH, "a");
    if (!f)
        return;

    fprintf(f, "[%ld] ", wall_sec());
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static void append_reading(int iter, const char *label, double value)
{
    FILE *f = fopen(READINGS_PATH, "a");

    if (!f)
        return;
    fprintf(f, "%ld,%d,%s,%.3f\n", wall_sec(), iter, label, value);
    fclose(f);
}

static void rotate_readings(void)
{
    unlink(READINGS_BAK_PATH);
    rename(READINGS_PATH, READINGS_BAK_PATH);
    log_msg("rotated readings file");
}

/* Reads the readings file back, verifies its checksum and computes the mean of successful samples */
static void read_back_readings(void)
{
    FILE *f;
    char line[160];
    char label[64];
    unsigned long lines = 0, good = 0;
    double sum = 0.0, mean = -1.0;
    uint32_t crc = 2166136261u;

    rotate_if_big(READINGS_PATH, READINGS_BAK_PATH, READINGS_MAX_BYTES);

    f = fopen(READINGS_PATH, "r");
    if (!f)
        return;

    while (fgets(line, sizeof line, f)) {
        long ts;
        int it;
        double v;

        crc = fnv1a_update(crc, line, strlen(line));
        lines++;
        if (sscanf(line, "%ld,%d,%63[^,],%lf", &ts, &it, label, &v) == 4 && v >= 0.0) {
            sum += v;
            good++;
        }
    }
    fclose(f);

    if (good > 0)
        mean = sum / (double)good;

    log_msg("readback lines=%lu ok=%lu mean_ms=%.2f crc=%08lx",
            lines, good, mean, (unsigned long)crc);
}

static void load_state(int *iter)
{
    FILE *f = fopen(STATE_PATH, "r");
    int it = 0;

    *iter = 0;
    if (!f)
        return;
    if (fscanf(f, "iter=%d", &it) == 1)
        *iter = it;
    fclose(f);
}

static void save_state(int iter)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "iter=%d\nseed=%08lx\nlast=%ld\n",
            iter, (unsigned long)(uint32_t)VARIATION_SEED, wall_sec());
    fclose(f);
}

static void set_io_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int make_sockaddr(const char *ip, unsigned short port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

/* Non-blocking connect bounded by timeout_sec; leaves the socket in blocking mode on success */
static int tcp_connect_timed(int fd, const struct sockaddr *sa, socklen_t len, int timeout_sec)
{
    int flags, err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, sa, len) == 0) {
        fcntl(fd, F_SETFL, flags);
        return 0;
    }
    if (errno != EINPROGRESS) {
        fcntl(fd, F_SETFL, flags);
        return -1;
    }

    FD_ZERO(&wfds);
    FD_SET(fd, &wfds);
    tv.tv_sec = timeout_sec;
    tv.tv_usec = 0;

    if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
        fcntl(fd, F_SETFL, flags);
        return -1;
    }
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0) {
        fcntl(fd, F_SETFL, flags);
        return -1;
    }

    fcntl(fd, F_SETFL, flags);
    return 0;
}

/* Sends one small UDP telemetry datagram; no reply is expected */
static int send_udp_telemetry(const char *ip, int iter, double value)
{
    int fd;
    struct sockaddr_in dst;
    char payload[160];
    int n;
    uint32_t crc;

    if (make_sockaddr(ip, TELEMETRY_PORT, &dst) != 0)
        return -1;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;

    n = snprintf(payload, sizeof payload, "iot;seed=%08lx;iter=%d;val=%.2f",
                 (unsigned long)(uint32_t)VARIATION_SEED, iter, value);
    if (n < 0 || (size_t)n >= sizeof payload) {
        close(fd);
        return -1;
    }
    crc = fnv1a(payload, (size_t)n);
    n += snprintf(payload + n, sizeof payload - (size_t)n, ";crc=%08lx", (unsigned long)crc);

    sendto(fd, payload, (size_t)n, 0, (struct sockaddr *)&dst, sizeof dst);
    close(fd);
    return 0;
}

/* Measures TCP connect time to an internal address on port 80 */
static double tcp_probe_internal(const char *ip)
{
    int fd;
    struct sockaddr_in sa;
    double t0, t1;
    int ok;

    if (make_sockaddr(ip, HTTP_PORT, &sa) != 0)
        return -1.0;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1.0;
    set_io_timeouts(fd);

    t0 = mono_ms();
    ok = tcp_connect_timed(fd, (struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT_SEC);
    t1 = mono_ms();
    close(fd);

    return ok == 0 ? t1 - t0 : -1.0;
}

/* Resolves an IPv4 address for name; dns_ms receives the lookup duration */
static int resolve_ipv4(const char *name, struct sockaddr_in *out, double *dns_ms)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    double t0;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    t0 = mono_ms();
    rc = getaddrinfo(name, NULL, &hints, &res); /* resolver timeouts are bounded by resolv.conf */
    *dns_ms = mono_ms() - t0;

    if (rc != 0 || !res) {
        if (res)
            freeaddrinfo(res);
        return -1;
    }

    memcpy(out, res->ai_addr, sizeof *out);
    out->sin_port = htons(HTTP_PORT);
    freeaddrinfo(res);
    return 0;
}

/* Sends a simple HTTP/1.0 GET and returns total round-trip ms; response checksum is folded into *sum */
static double http_get(const struct sockaddr_in *dst, const char *host, uint32_t *sum)
{
    int fd;
    char req[256];
    char buf[HTTP_BUF_SIZE];
    long total = 0;
    ssize_t n;
    int rlen;
    double t0, t1;

    rlen = snprintf(req, sizeof req,
                    "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: iotmon/1.0\r\nConnection: close\r\n\r\n",
                    host);
    if (rlen < 0 || (size_t)rlen >= sizeof req)
        return -1.0;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1.0;
    set_io_timeouts(fd);

    t0 = mono_ms();
    if (tcp_connect_timed(fd, (const struct sockaddr *)dst, sizeof *dst, CONNECT_TIMEOUT_SEC) != 0) {
        close(fd);
        return -1.0;
    }

    if (send(fd, req, (size_t)rlen, 0) != (ssize_t)rlen) {
        close(fd);
        return -1.0;
    }

    while (total < MAX_RESPONSE_BYTES && (n = recv(fd, buf, sizeof buf, 0)) > 0) {
        total += (long)n;
        *sum = fnv1a_update(*sum, buf, (size_t)n);
    }
    t1 = mono_ms();
    close(fd);

    return total > 0 ? t1 - t0 : -1.0;
}

/* Deterministic CPU work: xorshift samples, simple statistics and a checksum */
static uint32_t cpu_workload(int iter, stats_t *st)
{
    uint32_t x = (uint32_t)VARIATION_SEED ^ ((uint32_t)iter * 2654435761u);
    unsigned char buf[4096];
    size_t i;

    if (x == 0)
        x = 1;

    for (i = 0; i < sizeof buf; i++) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        buf[i] = (unsigned char)(x & 0xffu);
        stats_add(st, (double)(x & 0xffffu));
    }

    return fnv1a(buf, sizeof buf);
}

static void run_iteration(int iter, stats_t *lat)
{
    int i;
    stats_t cpu;
    uint32_t crc;
    double ms, dns_ms;
    char label[64];

    stats_reset(&cpu);
    crc = cpu_workload(iter, &cpu);
    log_msg("iter %d cpu crc=%08lx mean=%.1f stddev_var=%.1f",
            iter, (unsigned long)crc, cpu.mean, cpu.count > 1 ? cpu.m2 / (double)(cpu.count - 1) : 0.0);

    /* Internal targets: TCP connect latency, UDP telemetry, simple HTTP request */
    for (i = 0; i < 3; i++) {
        struct sockaddr_in sa;
        uint32_t sum = 0;

        ms = tcp_probe_internal(internal_hosts[i]);
        snprintf(label, sizeof label, "tcp:%s", internal_hosts[i]);
        append_reading(iter, label, ms);
        if (ms >= 0.0)
            stats_add(&lat[i], ms);

        send_udp_telemetry(internal_hosts[i], iter, cpu.mean);

        if (make_sockaddr(internal_hosts[i], HTTP_PORT, &sa) == 0) {
            ms = http_get(&sa, internal_hosts[i], &sum);
            snprintf(label, sizeof label, "http:%s", internal_hosts[i]);
            append_reading(iter, label, ms);
        }
    }

    /* External hosts: DNS lookup then HTTP GET on port 80 */
    for (i = 0; i < 3; i++) {
        struct sockaddr_in sa;
        uint32_t sum = 0;

        if (resolve_ipv4(external_hosts[i], &sa, &dns_ms) != 0) {
            snprintf(label, sizeof label, "dns:%s", external_hosts[i]);
            append_reading(iter, label, -1.0);
            log_msg("resolve failed for %s", external_hosts[i]);
            continue;
        }
        snprintf(label, sizeof label, "dns:%s", external_hosts[i]);
        append_reading(iter, label, dns_ms);

        ms = http_get(&sa, external_hosts[i], &sum);
        snprintf(label, sizeof label, "http:%s", external_hosts[i]);
        append_reading(iter, label, ms);
        if (ms >= 0.0)
            stats_add(&lat[3 + i], ms);
    }
}

int main(void)
{
    stats_t lat[TARGET_COUNT];
    int iter;
    int i;
    double start;

    for (i = 0; i < TARGET_COUNT; i++)
        stats_reset(&lat[i]);

    load_state(&iter);
    log_msg("start iter=%d seed=%08lx", iter, (unsigned long)(uint32_t)VARIATION_SEED);

    start = mono_ms();

    while ((mono_ms() - start) / 1000.0 < (double)RUN_SECONDS) {
        double remaining;
        unsigned int nap;

        iter++;
        run_iteration(iter, lat);
        save_state(iter);

        if (iter % READINGS_ROTATE_EVERY == 0)
            rotate_readings();
        read_back_readings();

        remaining = (double)RUN_SECONDS - (mono_ms() - start) / 1000.0;
        if (remaining <= 0.0)
            break;

        nap = remaining > (double)SLEEP_SECONDS
                  ? (unsigned int)SLEEP_SECONDS
                  : (unsigned int)(remaining + 1.0);
        sleep(nap);
    }

    for (i = 0; i < TARGET_COUNT; i++) {
        log_msg("summary target=%s n=%lu mean_ms=%.2f min=%.2f max=%.2f",
                target_names[i], lat[i].count, lat[i].mean, lat[i].min, lat[i].max);
    }
    log_msg("finished after %d iterations", iter);

    return 0;
}
