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

#define RUN_SECONDS        120
#define BASE_SLEEP_MS      4000
#define JITTER_MAX_MS      500
#define NET_TIMEOUT_SEC    1
#define NET_EVERY_N        3
#define SAMPLE_COUNT       32
#define LOG_PATH           "/tmp/telemetry.log"
#define LOG_ROTATED_PATH   "/tmp/telemetry.log.1"
#define STATE_PATH         "/tmp/telemetry.state"
#define MAX_LOG_BYTES      16384L
#define MAX_LOG_AGE_SEC    60L
#define VARIATION_SEED     0x051006f89c22ULL

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    long iteration;
    uint32_t last_crc;
    time_t log_started;
} state_t;

typedef struct {
    double mean;
    double variance;
    double min;
    double max;
} stats_t;

static uint64_t rng_state = 1;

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

static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= buf[i];
        for (k = 0; k < 8; k++) {
            if (crc & 1u)
                crc = (crc >> 1) ^ 0xEDB88320u;
            else
                crc >>= 1;
        }
    }
    return ~crc;
}

static void sleep_ms(long ms)
{
    struct timespec ts;

    if (ms <= 0)
        return;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static void load_state(state_t *st)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned long crc = 0;
    long started = 0;

    st->iteration = 0;
    st->last_crc = 0;
    st->log_started = 0;

    if (!f)
        return;
    if (fscanf(f, "%ld %lu %ld", &st->iteration, &crc, &started) == 3) {
        st->last_crc = (uint32_t)crc;
        st->log_started = (time_t)started;
    }
    fclose(f);
}

static void save_state(const state_t *st)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "%ld %lu %ld\n", st->iteration,
            (unsigned long)st->last_crc, (long)st->log_started);
    fclose(f);
}

static void rotate_logs_if_needed(state_t *st, time_t now)
{
    struct stat sb;

    if (stat(LOG_PATH, &sb) != 0)
        return;

    if (sb.st_size < MAX_LOG_BYTES &&
        (st->log_started == 0 || (now - st->log_started) < MAX_LOG_AGE_SEC))
        return;

    unlink(LOG_ROTATED_PATH);
    if (rename(LOG_PATH, LOG_ROTATED_PATH) == 0) {
        fprintf(stderr, "rotated %s\n", LOG_PATH);
        st->log_started = now;
    }
}

static int append_readings(const double *vals, size_t n, time_t ts, uint32_t crc,
                           state_t *st)
{
    FILE *f = fopen(LOG_PATH, "a");
    size_t i;

    if (!f)
        return -1;

    if (st->log_started == 0)
        st->log_started = ts;

    for (i = 0; i < n; i++)
        fprintf(f, "%ld,%lu,%.4f\n", (long)ts, (unsigned long)i, vals[i]);
    fprintf(f, "# crc=%08lx\n", (unsigned long)crc);

    fclose(f);
    return 0;
}

static long read_back_summary(double *sum_out)
{
    FILE *f = fopen(LOG_PATH, "r");
    char line[128];
    long count = 0;
    double sum = 0.0;

    *sum_out = 0.0;
    if (!f)
        return -1;

    while (fgets(line, sizeof line, f)) {
        long ts;
        unsigned long idx;
        double val;

        if (line[0] == '#')
            continue;
        if (sscanf(line, "%ld,%lu,%lf", &ts, &idx, &val) == 3) {
            sum += val;
            count++;
        }
    }

    fclose(f);
    if (count > 0)
        *sum_out = sum / (double)count;
    return count;
}

static void sort_samples(double *v, size_t n)
{
    size_t i, j;

    for (i = 1; i < n; i++) {
        double key = v[i];
        j = i;
        while (j > 0 && v[j - 1] > key) {
            v[j] = v[j - 1];
            j--;
        }
        v[j] = key;
    }
}

static stats_t compute_stats(const double *v, size_t n)
{
    stats_t s;
    double sum = 0.0, sq = 0.0;
    size_t i;

    s.min = v[0];
    s.max = v[0];
    for (i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < s.min)
            s.min = v[i];
        if (v[i] > s.max)
            s.max = v[i];
    }
    s.mean = sum / (double)n;

    for (i = 0; i < n; i++) {
        double d = v[i] - s.mean;
        sq += d * d;
    }
    s.variance = sq / (double)n;
    return s;
}

static void cpu_work(double *samples, size_t n)
{
    stats_t s;
    uint32_t hash = 2166136261u;
    size_t i;

    sort_samples(samples, n);
    s = compute_stats(samples, n);

    for (i = 0; i < n; i++) {
        unsigned int q = (unsigned int)(samples[i] * 100.0);
        hash ^= q;
        hash *= 16777619u;
    }

    fprintf(stderr, "stats mean=%.3f var=%.3f min=%.3f max=%.3f hash=%08lx\n",
            s.mean, s.variance, s.min, s.max, (unsigned long)hash);
}

static int set_socket_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return 0;
}

static int connect_with_timeout(int fd, const struct sockaddr *sa, socklen_t len)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        fcntl(fd, F_SETFL, flags);
        return -1;
    }

    if (rc < 0) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t el = sizeof err;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = NET_TIMEOUT_SEC;
        tv.tv_usec = 0;

        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err != 0) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return 0;
}

static void udp_telemetry(const char *ip, uint16_t port, const char *payload)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;

    set_socket_timeouts(fd);
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);

    close(fd);
}

static void tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0)
        return;

    set_socket_timeouts(fd);
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        connect_with_timeout(fd, (struct sockaddr *)&sa, sizeof sa);

    close(fd);
}

static int http_get(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL, *ai;
    char req[256];
    char buf[512];
    int fd = -1;
    int ok = 0;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;

    for (ai = res; ai && fd < 0; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        set_socket_timeouts(fd);
        if (connect_with_timeout(fd, ai->ai_addr, ai->ai_addrlen) != 0) {
            close(fd);
            fd = -1;
        }
    }
    freeaddrinfo(res);

    if (fd < 0)
        return -1;

    snprintf(req, sizeof req,
             "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: telemetry-agent/1.0\r\n"
             "Connection: close\r\n\r\n", host);

    if (send(fd, req, strlen(req), 0) > 0) {
        ssize_t n = recv(fd, buf, sizeof buf - 1, 0);
        if (n > 0) {
            buf[n] = '\0';
            ok = 1;
        }
    }

    close(fd);
    return ok ? 0 : -1;
}

static void network_round(long iteration)
{
    char payload[64];
    size_t i;

    for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
        snprintf(payload, sizeof payload, "telemetry iter=%ld host=%zu", iteration, i);
        udp_telemetry(internal_hosts[i], 5005, payload);
        tcp_probe(internal_hosts[i], 1883);
        http_get(internal_hosts[i]);
    }

    for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++)
        http_get(external_hosts[i]);
}

int main(void)
{
    state_t st;
    double samples[SAMPLE_COUNT];
    time_t start = time(NULL);
    time_t now;
    size_t i;

    rng_state = VARIATION_SEED ^ (uint64_t)start;
    if (rng_state == 0)
        rng_state = 1;

    load_state(&st);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        double elapsed, remaining, sleep_for, mean_back;
        uint32_t crc;
        long count;

        st.iteration++;
        now = time(NULL);

        for (i = 0; i < SAMPLE_COUNT; i++)
            samples[i] = 20.0 + 5.0 * rng_unit();

        crc = crc32_buf((const unsigned char *)samples, sizeof samples);

        rotate_logs_if_needed(&st, now);
        if (append_readings(samples, SAMPLE_COUNT, now, crc, &st) != 0)
            fprintf(stderr, "append failed: %s\n", strerror(errno));
        st.last_crc = crc;

        count = read_back_summary(&mean_back);
        if (count >= 0)
            fprintf(stderr, "iter %ld: %ld readings, mean %.3f\n",
                    st.iteration, count, mean_back);

        cpu_work(samples, SAMPLE_COUNT);

        if (st.iteration % NET_EVERY_N == 0)
            network_round(st.iteration);

        if (st.iteration % 10 == 0)
            unlink(LOG_ROTATED_PATH);

        save_state(&st);

        elapsed = difftime(time(NULL), start);
        remaining = RUN_SECONDS - elapsed;
        if (remaining <= 0)
            break;

        sleep_for = BASE_SLEEP_MS + (long)(rng_unit() * JITTER_MAX_MS);
        if (sleep_for > remaining * 1000.0)
            sleep_for = remaining * 1000.0;
        sleep_ms((long)sleep_for);
    }

    save_state(&st);
    return 0;
}
