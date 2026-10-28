#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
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

#define RUN_SECONDS      120
#define DATA_DIR         "/tmp/telemetry"
#define LOG_PATH         DATA_DIR "/sensor.log"
#define CSV_PATH         DATA_DIR "/readings.csv"
#define STATE_PATH       DATA_DIR "/state.dat"
#define LOG_MAX_BYTES    32768L
#define LOG_MAX_AGE_S    40
#define LOG_KEEP         3
#define CSV_MAX_BYTES    65536L
#define SAMPLES_PER_ITER 32
#define NET_TIMEOUT_MS   2000
#define DEVICE_ID        "gw-7"
#define SEED_TEXT        "d7d26b7f87dd"

struct stats {
    double mean;
    double variance;
    double min;
    double max;
};

static time_t log_started;
static uint32_t rng_state;

/* ---------- small utilities ---------- */

static uint32_t fnv1a(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    return h ? h : 1u;
}

static uint32_t rnd(void)
{
    /* xorshift32 */
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}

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

static void compute_stats(const double *v, size_t n, struct stats *out)
{
    double sum = 0.0, sq = 0.0;
    size_t i;

    out->min = out->max = v[0];
    for (i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < out->min) out->min = v[i];
        if (v[i] > out->max) out->max = v[i];
    }
    out->mean = sum / (double)n;

    for (i = 0; i < n; i++) {
        double d = v[i] - out->mean;
        sq += d * d;
    }
    out->variance = sq / (double)n;
}

/* ---------- logging, rotation, CSV ---------- */

static void append_log(const char *level, const char *msg)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%ld %s [%s] %s\n", (long)time(NULL), DEVICE_ID, level, msg);
    fclose(f);
}

static void rotate_logs_if_needed(void)
{
    struct stat st;
    time_t now = time(NULL);
    int by_size, by_age;
    char a[256], b[256];
    int i;

    if (stat(LOG_PATH, &st) != 0)
        return;

    by_size = st.st_size >= LOG_MAX_BYTES;
    by_age = (now - log_started) >= LOG_MAX_AGE_S;
    if (!by_size && !by_age)
        return;

    /* drop the oldest generation, then shift the rest up by one */
    snprintf(b, sizeof b, "%s.%d", LOG_PATH, LOG_KEEP);
    unlink(b);
    for (i = LOG_KEEP - 1; i >= 1; i--) {
        snprintf(a, sizeof a, "%s.%d", LOG_PATH, i);
        snprintf(b, sizeof b, "%s.%d", LOG_PATH, i + 1);
        rename(a, b);
    }
    snprintf(b, sizeof b, "%s.1", LOG_PATH);
    rename(LOG_PATH, b);

    log_started = now;
    append_log("INFO", by_size ? "log rotated (size limit)" : "log rotated (age limit)");
}

static void append_csv(const char *row)
{
    struct stat st;
    FILE *f;

    /* start over when the file grows too large */
    if (stat(CSV_PATH, &st) == 0 && st.st_size > CSV_MAX_BYTES)
        unlink(CSV_PATH);

    f = fopen(CSV_PATH, "a");
    if (!f)
        return;
    fputs(row, f);
    fclose(f);
}

static void summarize_csv(void)
{
    FILE *f = fopen(CSV_PATH, "r");
    char buf[256];
    double sum = 0.0, mean = 0.0, var = 0.0;
    unsigned rows = 0, idx = 0;

    if (!f)
        return;

    while (fgets(buf, sizeof buf, f)) {
        if (sscanf(buf, "%u,%lf,%lf", &idx, &mean, &var) == 3) {
            sum += mean;
            rows++;
        }
    }
    fclose(f);

    if (rows) {
        char msg[128];
        snprintf(msg, sizeof msg, "csv rows=%u avg_mean=%.3f", rows, sum / (double)rows);
        append_log("INFO", msg);
    }
}

static void make_reading_row(unsigned iter, char *row, size_t rowsz, struct stats *st)
{
    double v[SAMPLES_PER_ITER];
    char base[160];
    size_t k;
    uint32_t crc;

    for (k = 0; k < SAMPLES_PER_ITER; k++)
        v[k] = 20.0 + (double)(rnd() % 600) / 10.0;

    compute_stats(v, SAMPLES_PER_ITER, st);

    snprintf(base, sizeof base, "%u,%.3f,%.3f,%.1f,%.1f",
             iter, st->mean, st->variance, st->min, st->max);
    crc = crc32_buf((const unsigned char *)base, strlen(base));
    snprintf(row, rowsz, "%s,%08lx\n", base, (unsigned long)crc);
}

/* ---------- state file with read-back verification ---------- */

static int state_save_and_verify(unsigned iter, uint32_t log_crc, const struct stats *st)
{
    char tmp[256];
    char body[256];
    char back[256];
    FILE *f;
    int n;
    size_t got;

    snprintf(tmp, sizeof tmp, "%s.tmp", STATE_PATH);
    n = snprintf(body, sizeof body,
                 "iter=%u\nlogcrc=%08lx\nmean=%.3f\nvar=%.3f\n",
                 iter, (unsigned long)log_crc, st->mean, st->variance);
    if (n <= 0 || (size_t)n >= sizeof body)
        return -1;

    f = fopen(tmp, "w");
    if (!f)
        return -1;
    fwrite(body, 1, (size_t)n, f);
    fclose(f);
    rename(tmp, STATE_PATH);

    f = fopen(STATE_PATH, "r");
    if (!f)
        return -1;
    got = fread(back, 1, sizeof back - 1, f);
    fclose(f);
    back[got] = '\0';

    if (got != (size_t)n || memcmp(back, body, got) != 0)
        return -1;
    return crc32_buf((const unsigned char *)back, got) != 0 ? 0 : -1;
}

static uint32_t checksum_log(void)
{
    static unsigned char buf[65536];
    FILE *f = fopen(LOG_PATH, "rb");
    size_t n;

    if (!f)
        return 0;
    n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    return crc32_buf(buf, n);
}

/* ---------- networking (all operations time-bounded) ---------- */

static void set_io_timeout(int fd, int ms)
{
    struct timeval tv;

    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int set_nonblock(int fd, int on)
{
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl < 0)
        return -1;
    return fcntl(fd, F_SETFL, on ? (fl | O_NONBLOCK) : (fl & ~O_NONBLOCK));
}

static int connect_with_timeout(int fd, const struct sockaddr *sa, socklen_t salen, int ms)
{
    int err = 0;
    socklen_t elen = sizeof err;
    struct pollfd pfd;
    int r;

    if (set_nonblock(fd, 1) < 0)
        return -1;

    r = connect(fd, sa, salen);
    if (r < 0 && errno != EINPROGRESS)
        return -1;

    if (r < 0) {
        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;
        do {
            r = poll(&pfd, 1, ms);
        } while (r < 0 && errno == EINTR);

        if (r <= 0)
            return -1;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0)
            return -1;
    }

    set_nonblock(fd, 0);
    return 0;
}

static void udp_telemetry(const char *ip, uint16_t port, const char *msg)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof sa);

    close(fd);
}

static void http_get_on_fd(int fd, const char *host, const char *path)
{
    char req[512];
    char resp[256];
    int n;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: " DEVICE_ID "-agent/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n <= 0 || (size_t)n >= sizeof req)
        return;

    if (send(fd, req, (size_t)n, 0) < 0)
        return;
    recv(fd, resp, sizeof resp, 0);
}

static void internal_tcp_probe(const char *ip, uint16_t port, const char *path)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0)
        return;

    set_io_timeout(fd, NET_TIMEOUT_MS);
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);

    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1 &&
        connect_with_timeout(fd, (struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_MS) == 0)
        http_get_on_fd(fd, ip, path);

    close(fd);
}

static void external_fetch(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL, *ai;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    /* DNS retry/timeout is governed by resolv.conf, so this lookup is bounded. */
    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || !res)
        return;

    for (ai = res; ai; ai = ai->ai_next) {
        int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;

        set_io_timeout(fd, NET_TIMEOUT_MS);
        if (connect_with_timeout(fd, ai->ai_addr, ai->ai_addrlen, NET_TIMEOUT_MS) == 0) {
            http_get_on_fd(fd, host, "/");
            close(fd);
            break;
        }
        close(fd);
    }

    freeaddrinfo(res);
}

static void network_cycle(unsigned iter)
{
    static const char *internal_ips[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
    static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
    char msg[128];
    size_t i;

    snprintf(msg, sizeof msg, "{\"dev\":\"%s\",\"seq\":%u,\"t\":%ld}",
             DEVICE_ID, iter, (long)time(NULL));

    udp_telemetry("172.50.0.1", 9999, msg);
    udp_telemetry("172.50.0.2", 9999, msg);
    udp_telemetry("192.168.1.1", 514, msg);

    for (i = 0; i < sizeof internal_ips / sizeof internal_ips[0]; i++)
        internal_tcp_probe(internal_ips[i], 80, "/status");

    for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++)
        external_fetch(external_hosts[i]);
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    unsigned iter = 0;
    char row[256];
    char msg[160];
    struct stats st;

    rng_state = fnv1a(SEED_TEXT) ^ (uint32_t)start;
    if (rng_state == 0)
        rng_state = 1;

    mkdir(DATA_DIR, 0755);   /* EEXIST is fine */
    log_started = start;
    append_log("INFO", "agent started");

    for (;;) {
        long remaining;
        unsigned pause;
        uint32_t log_crc;

        if (time(NULL) - start >= RUN_SECONDS)
            break;

        iter++;

        rotate_logs_if_needed();

        make_reading_row(iter, row, sizeof row, &st);
        append_csv(row);

        snprintf(msg, sizeof msg, "iter=%u mean=%.3f var=%.3f", iter, st.mean, st.variance);
        append_log("INFO", msg);

        if (iter % 5 == 0)
            summarize_csv();

        log_crc = checksum_log();
        if (state_save_and_verify(iter, log_crc, &st) != 0)
            append_log("WARN", "state file verification failed");

        network_cycle(iter);

        remaining = RUN_SECONDS - (long)(time(NULL) - start);
        if (remaining <= 0)
            break;

        pause = 2 + rnd() % 3;
        if ((long)pause > remaining)
            pause = (unsigned)remaining;
        sleep(pause);
    }

    append_log("INFO", "agent stopping");
    unlink(STATE_PATH ".tmp");
    return 0;
}
