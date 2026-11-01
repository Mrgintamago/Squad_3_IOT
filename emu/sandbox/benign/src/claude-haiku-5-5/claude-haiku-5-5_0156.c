/*
 * telemetry_agent.c - periodic telemetry, sensor buffering, and log
 * rotation for an OpenWrt device. Built with the musl toolchain.
 */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdarg.h>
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
#define ITER_SLEEP_SEC     2
#define DATA_DIR           "/tmp/telemetry_agent"
#define LOG_PATH           DATA_DIR "/agent.log"
#define READINGS_PATH      DATA_DIR "/readings.csv"
#define READINGS_OLD_PATH  DATA_DIR "/readings.csv.old"
#define STATE_PATH         DATA_DIR "/state.dat"
#define STATE_TMP_PATH     DATA_DIR "/state.dat.tmp"
#define LOG_MAX_BYTES      (32 * 1024)
#define LOG_MAX_ROTATIONS  3
#define LOG_MAX_AGE_SEC    90
#define READINGS_MAX_BYTES (16 * 1024)
#define SAMPLES_PER_ITER   64
#define CONNECT_TIMEOUT_MS 1000
#define IO_TIMEOUT_SEC     3
#define TELEMETRY_PORT     9000
#define HTTP_PORT          80

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    unsigned iterations;
    uint32_t last_crc;
} agent_state_t;

/* Small xorshift PRNG, seeded from the dataset variation seed. */
static uint32_t rng_state = 0x80e1u ^ 0x2d289499u;

static uint32_t rng_next(void)
{
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static void rotate_logs(void);

/* ---------- logging with size-based rotation ---------- */

static void log_msg(const char *fmt, ...)
{
    char line[256];
    char ts[32];
    struct tm tm_now;
    struct stat st;
    time_t now = time(NULL);
    va_list ap;
    FILE *f;

    localtime_r(&now, &tm_now);
    strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", &tm_now);

    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);

    f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%s %s\n", ts, line);
    fclose(f);

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_MAX_BYTES)
        rotate_logs();
}

static void rotate_logs(void)
{
    char from[256], to[256];
    int i;

    snprintf(to, sizeof to, "%s.%d", LOG_PATH, LOG_MAX_ROTATIONS);
    unlink(to);

    for (i = LOG_MAX_ROTATIONS - 1; i >= 1; i--) {
        snprintf(from, sizeof from, "%s.%d", LOG_PATH, i);
        snprintf(to, sizeof to, "%s.%d", LOG_PATH, i + 1);
        rename(from, to);
    }
    rename(LOG_PATH, LOG_PATH ".1");
}

/* Age-based rotation: remove rotated logs older than LOG_MAX_AGE_SEC. */
static void expire_old_logs(void)
{
    char path[256];
    struct stat st;
    time_t now = time(NULL);
    int i;

    for (i = 1; i <= LOG_MAX_ROTATIONS; i++) {
        snprintf(path, sizeof path, "%s.%d", LOG_PATH, i);
        if (stat(path, &st) == 0 && difftime(now, st.st_mtime) > LOG_MAX_AGE_SEC)
            unlink(path);
    }
}

/* ---------- CPU work ---------- */

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a;
    double y = *(const double *)b;
    return (x > y) - (x < y);
}

static void compute_stats(const double *x, size_t n,
                          double *mean, double *sd, double *median)
{
    double tmp[SAMPLES_PER_ITER];
    double sum = 0.0, var = 0.0;
    size_t i;

    for (i = 0; i < n; i++)
        sum += x[i];
    *mean = sum / (double)n;

    for (i = 0; i < n; i++) {
        double d = x[i] - *mean;
        var += d * d;
    }
    *sd = sqrt(var / (double)n);

    memcpy(tmp, x, n * sizeof(double));
    qsort(tmp, n, sizeof(double), cmp_double);
    *median = tmp[n / 2];
}

/* ---------- disk: readings and state ---------- */

static void ensure_data_dir(void)
{
    if (mkdir(DATA_DIR, 0755) < 0 && errno != EEXIST)
        return;
}

static void append_readings(unsigned iter, const double *s, size_t n,
                            double mean, double sd, double median, uint32_t crc)
{
    struct stat st;
    FILE *f;

    if (stat(READINGS_PATH, &st) == 0 && st.st_size > READINGS_MAX_BYTES)
        rename(READINGS_PATH, READINGS_OLD_PATH);

    f = fopen(READINGS_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%u,%.3f,%.3f,%.3f,%08x\n", iter, mean, sd, median, crc);
    fclose(f);

    (void)s;
    (void)n;
}

/* Read the readings file back and return the average of the mean column. */
static double readback_mean(void)
{
    char line[128];
    double sum = 0.0;
    unsigned cnt = 0;
    unsigned it, crc;
    double m, sd, med;
    FILE *f = fopen(READINGS_PATH, "r");

    if (!f)
        return 0.0;

    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "%u,%lf,%lf,%lf,%x", &it, &m, &sd, &med, &crc) == 5) {
            sum += m;
            cnt++;
        }
    }
    fclose(f);
    return cnt ? sum / (double)cnt : 0.0;
}

static void load_state(agent_state_t *st)
{
    FILE *f = fopen(STATE_PATH, "r");

    st->iterations = 0;
    st->last_crc = 0;
    if (!f)
        return;

    if (fscanf(f, "iterations=%u\nlast_crc=%x", &st->iterations, &st->last_crc) != 2) {
        st->iterations = 0;
        st->last_crc = 0;
    }
    fclose(f);
}

static void save_state(const agent_state_t *st)
{
    FILE *f = fopen(STATE_TMP_PATH, "w");

    if (!f)
        return;
    fprintf(f, "iterations=%u\nlast_crc=%08x\n", st->iterations, st->last_crc);
    fclose(f);
    rename(STATE_TMP_PATH, STATE_PATH);
}

/* ---------- networking (all operations bounded by timeouts) ---------- */

static int connect_with_timeout(const struct sockaddr *sa, socklen_t len, int timeout_ms)
{
    int fd, flags, rc, err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc == 0) {
        /* connected immediately */
    } else if (errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc != 1 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0) {
            close(fd);
            return -1;
        }
    } else {
        close(fd);
        return -1;
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

static void send_udp_telemetry(const char *ip, const char *payload)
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

    sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static void http_get(const struct sockaddr *sa, socklen_t len,
                     const char *host, const char *path)
{
    char req[512];
    char resp[256];
    struct timeval tv;
    char *eol;
    ssize_t n;
    int fd;

    snprintf(req, sizeof req,
             "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: telemetry-agent/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);

    fd = connect_with_timeout(sa, len, CONNECT_TIMEOUT_MS);
    if (fd < 0)
        return;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    if (send(fd, req, strlen(req), 0) > 0) {
        n = recv(fd, resp, sizeof resp - 1, 0);
        if (n > 0) {
            resp[n] = '\0';
            eol = strstr(resp, "\r\n");
            if (eol)
                *eol = '\0';
            log_msg("http %s%s -> %s", host, path, resp);
        }
    }
    close(fd);
}

static void probe_internal(const char *ip)
{
    struct sockaddr_in sa;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(HTTP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    fd = connect_with_timeout((struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT_MS);
    if (fd >= 0) {
        close(fd);
        log_msg("tcp probe ok %s:%d", ip, HTTP_PORT);
    }

    http_get((struct sockaddr *)&sa, sizeof sa, ip, "/status");
}

static void fetch_external(const char *host)
{
    struct addrinfo hints, *res = NULL;
    char port[8];

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(port, sizeof port, "%d", HTTP_PORT);

    if (getaddrinfo(host, port, &hints, &res) != 0 || !res)
        return;

    http_get(res->ai_addr, res->ai_addrlen, host, "/");
    freeaddrinfo(res);
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    agent_state_t st;
    double samples[SAMPLES_PER_ITER];
    double mean, sd, median, readback;
    uint32_t crc;
    size_t i;
    unsigned j;

    ensure_data_dir();
    load_state(&st);
    log_msg("agent start, previous iterations=%u", st.iterations);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        st.iterations++;

        /* synthetic sensor sample, 20.00..29.99 range */
        for (i = 0; i < SAMPLES_PER_ITER; i++)
            samples[i] = 20.0 + (double)(rng_next() % 1000) / 100.0;

        /* CPU work: statistics and checksum */
        compute_stats(samples, SAMPLES_PER_ITER, &mean, &sd, &median);
        crc = crc32_buf((const unsigned char *)samples, sizeof samples);
        for (j = 0; j < 4; j++)
            crc ^= crc32_buf((const unsigned char *)&mean, sizeof mean) + j;
        st.last_crc = crc;

        /* disk: append reading, read back the file */
        append_readings(st.iterations, samples, SAMPLES_PER_ITER, mean, sd, median, crc);
        readback = readback_mean();

        /* telemetry to internal addresses */
        {
            char payload[128];
            snprintf(payload, sizeof payload,
                     "iter=%u mean=%.3f sd=%.3f med=%.3f crc=%08x",
                     st.iterations, mean, sd, median, crc);
            for (i = 0; i < N_INTERNAL; i++)
                send_udp_telemetry(internal_hosts[i], payload);
        }

        /* TCP probe and HTTP request to internal addresses */
        for (i = 0; i < N_INTERNAL; i++)
            probe_internal(internal_hosts[i]);

        /* DNS lookup and HTTP GET to external hosts */
        for (i = 0; i < N_EXTERNAL; i++)
            fetch_external(external_hosts[i]);

        if (st.iterations % 10 == 0)
            log_msg("iter=%u readback_mean=%.3f", st.iterations, readback);

        expire_old_logs();
        save_state(&st);

        sleep(ITER_SLEEP_SEC);
    }

    log_msg("agent stop after %u iterations", st.iterations);
    return 0;
}
