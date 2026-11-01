/* telemetry_agent.c - periodic sensor telemetry agent for OpenWrt (musl) */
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
#define LOOP_DELAY_MS     1500
#define NET_TIMEOUT_SEC      1
#define SENSOR_COUNT         8
#define WINDOW_SIZE         16
#define UDP_PORT          9999
#define LOG_DIR           "/tmp/telemetry"
#define LOG_PATH          "/tmp/telemetry/readings.log"
#define ROTATED_PATH      "/tmp/telemetry/readings.log.1"
#define STATE_PATH        "/tmp/telemetry/state.dat"
#define LOG_ROTATE_BYTES  8192L
#define SEED_HEX          "866b7a5d1404"
#define DEVICE_ID         "owrt-node-01"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    unsigned long iterations;
    unsigned long udp_sent;
    unsigned long tcp_ok;
    unsigned long http_ok;
    unsigned long dns_ok;
    unsigned long records;
    unsigned long bad_records;
} state_t;

typedef struct {
    double mean;
    double var;
    double min;
    double max;
} stats_t;

static uint64_t rng_state;

/* ---------- small utilities ---------- */

static void rng_seed(void)
{
    uint64_t seed = strtoull(SEED_HEX, NULL, 16);
    seed ^= (uint64_t)time(NULL);
    if (seed == 0)
        seed = 0x9E3779B97F4A7C15ULL;
    rng_state = seed;
}

static uint64_t rng_next(void)
{
    uint64_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    rng_state = x;
    return x;
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR)
        ;
}

static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    return ~crc;
}

/* ---------- statistics and sensor data ---------- */

static stats_t compute_stats(const double *v, size_t n)
{
    stats_t s = { 0.0, 0.0, 0.0, 0.0 };
    if (n == 0)
        return s;

    s.min = s.max = v[0];
    double sum = 0.0;
    for (size_t i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < s.min) s.min = v[i];
        if (v[i] > s.max) s.max = v[i];
    }
    s.mean = sum / (double)n;

    double acc = 0.0;
    for (size_t i = 0; i < n; i++) {
        double d = v[i] - s.mean;
        acc += d * d;
    }
    s.var = acc / (double)n;
    return s;
}

static void sample_sensors(double *out, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        uint64_t r = rng_next();
        out[i] = 15.0 + (double)(r % 2000) / 100.0; /* 15.00 .. 35.00 */
    }
}

/* Builds "dev=...;seq=...;t=...;vals=...;crc=XXXXXXXX" and returns its length. */
static size_t build_payload(char *buf, size_t cap, unsigned seq, const double *vals)
{
    char values[256] = "";
    size_t off = 0;

    for (int i = 0; i < SENSOR_COUNT; i++) {
        int w = snprintf(values + off, sizeof values - off,
                         "%s%.2f", i ? "," : "", vals[i]);
        if (w < 0 || (size_t)w >= sizeof values - off)
            break;
        off += (size_t)w;
    }

    uint32_t crc = crc32_buf((const unsigned char *)values, strlen(values));
    int n = snprintf(buf, cap, "dev=%s;seq=%u;t=%ld;vals=%s;crc=%08lX",
                     DEVICE_ID, seq, (long)time(NULL), values, (unsigned long)crc);
    return (n > 0 && (size_t)n < cap) ? (size_t)n : 0;
}

/* ---------- networking ---------- */

static int connect_timeout(const struct sockaddr *sa, socklen_t len, int secs)
{
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int ok = 0;
    if (connect(fd, sa, len) == 0) {
        ok = 1;
    } else if (errno == EINPROGRESS) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { secs, 0 };
        if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0) {
            int err = 0;
            socklen_t el = sizeof err;
            if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && err == 0)
                ok = 1;
        }
    }

    if (!ok) {
        close(fd);
        return -1;
    }

    fcntl(fd, F_SETFL, flags);
    struct timeval tv = { secs, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

static int send_udp(const char *ip, uint16_t port, const char *msg, size_t len)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;

    struct timeval tv = { NET_TIMEOUT_SEC, 0 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    ssize_t n = sendto(fd, msg, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return n < 0 ? -1 : 0;
}

/* Sends a minimal HTTP/1.0 GET on an already connected socket.
 * Returns the HTTP status code, or -1 on failure. */
static int http_get_fd(int fd, const char *host, const char *path)
{
    char req[512];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: owrt-telemetry/1.0\r\n"
                     "Connection: close\r\n\r\n",
                     path, host);
    if (n <= 0 || (size_t)n >= sizeof req)
        return -1;

    if (send(fd, req, (size_t)n, 0) != (ssize_t)n)
        return -1;

    char resp[256];
    ssize_t got = recv(fd, resp, sizeof resp - 1, 0);
    if (got <= 0)
        return -1;
    resp[got] = '\0';

    int status = -1;
    if (sscanf(resp, "HTTP/%*d.%*d %d", &status) != 1)
        return -1;
    return status;
}

static void probe_internal(const char *ip, state_t *st)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    /* TCP connection attempt */
    sa.sin_port = htons(8080);
    int fd = connect_timeout((struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_SEC);
    if (fd >= 0) {
        st->tcp_ok++;
        close(fd);
    }

    /* Simple HTTP request */
    sa.sin_port = htons(80);
    fd = connect_timeout((struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_SEC);
    if (fd >= 0) {
        if (http_get_fd(fd, ip, "/status") >= 0)
            st->http_ok++;
        close(fd);
    }
}

/* Resolves host (DNS), then performs HTTP GET on port 80.
 * Returns HTTP status code or -1. */
static int resolve_and_get(const char *host)
{
    struct addrinfo hints, *res = NULL, *ai;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;

    int status = -1;
    for (ai = res; ai != NULL && status < 0; ai = ai->ai_next) {
        int fd = connect_timeout(ai->ai_addr, ai->ai_addrlen, NET_TIMEOUT_SEC);
        if (fd < 0)
            continue;
        status = http_get_fd(fd, host, "/");
        close(fd);
    }

    freeaddrinfo(res);
    return status;
}

/* ---------- files in /tmp ---------- */

static void ensure_dir(void)
{
    if (mkdir(LOG_DIR, 0755) != 0 && errno != EEXIST) {
        /* not fatal: appends below will simply fail */
    }
}

static void append_log(const char *line)
{
    int fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0)
        return;
    size_t len = strlen(line);
    (void)write(fd, line, len);
    close(fd);
}

static void rotate_log_if_needed(void)
{
    struct stat sb;
    if (stat(LOG_PATH, &sb) != 0)
        return;
    if ((long)sb.st_size < LOG_ROTATE_BYTES)
        return;

    unlink(ROTATED_PATH);
    rename(LOG_PATH, ROTATED_PATH);
}

/* Reads the log back and checks each record's CRC. */
static void verify_log(state_t *st)
{
    FILE *fp = fopen(LOG_PATH, "r");
    if (!fp)
        return;

    char line[512];
    unsigned long records = 0, bad = 0;

    while (fgets(line, sizeof line, fp)) {
        char *vals = strstr(line, "vals=");
        char *crc = strstr(line, "crc=");
        if (!vals || !crc)
            continue;

        vals += 5;
        char *semi = strchr(vals, ';');
        if (!semi)
            continue;

        uint32_t want = (uint32_t)strtoul(crc + 4, NULL, 16);
        uint32_t got = crc32_buf((const unsigned char *)vals, (size_t)(semi - vals));

        records++;
        if (want != got)
            bad++;
    }
    fclose(fp);

    st->records = records;
    st->bad_records = bad;
}

static void remove_rotated(void)
{
    unlink(ROTATED_PATH);
}

static void save_state(const state_t *s)
{
    FILE *fp = fopen(STATE_PATH, "w");
    if (!fp)
        return;
    fprintf(fp,
            "iterations=%lu\nudp_sent=%lu\ntcp_ok=%lu\nhttp_ok=%lu\ndns_ok=%lu\n",
            s->iterations, s->udp_sent, s->tcp_ok, s->http_ok, s->dns_ok);
    fclose(fp);
}

static void load_state(state_t *s)
{
    FILE *fp = fopen(STATE_PATH, "r");
    if (!fp)
        return;

    char line[64];
    while (fgets(line, sizeof line, fp)) {
        unsigned long v;
        if (sscanf(line, "iterations=%lu", &v) == 1)
            s->iterations = v;
        else if (sscanf(line, "udp_sent=%lu", &v) == 1)
            s->udp_sent = v;
        else if (sscanf(line, "tcp_ok=%lu", &v) == 1)
            s->tcp_ok = v;
        else if (sscanf(line, "http_ok=%lu", &v) == 1)
            s->http_ok = v;
        else if (sscanf(line, "dns_ok=%lu", &v) == 1)
            s->dns_ok = v;
    }
    fclose(fp);
}

/* ---------- main loop ---------- */

int main(void)
{
    rng_seed();
    ensure_dir();

    state_t st;
    memset(&st, 0, sizeof st);
    load_state(&st);

    double window[SENSOR_COUNT][WINDOW_SIZE];
    memset(window, 0, sizeof window);
    size_t wpos = 0, wfill = 0;

    unsigned seq = (unsigned)st.iterations;
    time_t start = time(NULL);
    const size_t external_count = sizeof external_hosts / sizeof external_hosts[0];
    const size_t internal_count = sizeof internal_hosts / sizeof internal_hosts[0];

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        st.iterations++;
        seq++;

        /* 1. sample sensors into a rolling window */
        double vals[SENSOR_COUNT];
        sample_sensors(vals, SENSOR_COUNT);
        for (int i = 0; i < SENSOR_COUNT; i++)
            window[i][wpos] = vals[i];
        wpos = (wpos + 1) % WINDOW_SIZE;
        if (wfill < WINDOW_SIZE)
            wfill++;

        /* 2. CPU work: per-sensor statistics */
        double agg_mean = 0.0, agg_var = 0.0;
        for (int i = 0; i < SENSOR_COUNT; i++) {
            stats_t s = compute_stats(window[i], wfill);
            agg_mean += s.mean;
            agg_var += s.var;
        }
        agg_mean /= SENSOR_COUNT;
        agg_var /= SENSOR_COUNT;

        /* 3. build a checksummed reading and persist it */
        char payload[512];
        if (build_payload(payload, sizeof payload, seq, vals) > 0) {
            char line[576];
            snprintf(line, sizeof line, "%s\n", payload);
            append_log(line);
        }

        char stat_line[160];
        snprintf(stat_line, sizeof stat_line,
                 "dev=%s;seq=%u;stat_mean=%.3f;stat_var=%.3f\n",
                 DEVICE_ID, seq, agg_mean, agg_var);
        append_log(stat_line);

        /* 4. UDP telemetry and internal probes */
        for (size_t i = 0; i < internal_count; i++) {
            if (send_udp(internal_hosts[i], UDP_PORT, payload, strlen(payload)) == 0)
                st.udp_sent++;
            probe_internal(internal_hosts[i], &st);
        }

        /* 5. external hosts: DNS lookup, then HTTP GET */
        for (size_t h = 0; h < external_count; h++) {
            if (resolve_and_get(external_hosts[h]) >= 0)
                st.dns_ok++;
        }

        /* 6. read back, verify, rotate, clean up, persist state */
        verify_log(&st);
        rotate_log_if_needed();
        if (st.iterations % 10 == 0)
            remove_rotated();
        save_state(&st);

        sleep_ms(LOOP_DELAY_MS);
    }

    save_state(&st);
    return 0;
}
