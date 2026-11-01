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
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS       120
#define IO_TIMEOUT_SEC    2
#define BATCH_MAX         8
#define MSG_LEN_MAX       128
#define TELEMETRY_PORT    5683
#define MQTT_PORT         1883
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_PATH_OLD      "/tmp/iot_telemetry.log.1"
#define STATE_PATH        "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES  4096
#define SEED_HEX          "84e8f7dc7d63"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    char msgs[BATCH_MAX][MSG_LEN_MAX];
    int  count;
} batch_t;

typedef struct {
    unsigned long seq;
    uint32_t      last_crc;
} state_t;

typedef struct {
    long   n;
    double sum;
    double sumsq;
    double min;
    double max;
} stats_t;

static uint64_t rng_state;

/* ---------- small helpers ---------- */

static void rng_seed_from_hex(const char *hex)
{
    /* FNV-1a over the seed string gives a deterministic, per-seed stream. */
    uint64_t s = 1469598103934665603ULL;
    for (; *hex; hex++) {
        s ^= (unsigned char)*hex;
        s *= 1099511628211ULL;
    }
    rng_state = s ? s : 1;
}

static uint64_t rng_next(void)
{
    /* xorshift64* */
    uint64_t x = rng_state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng_state = x;
    return x * 2685821657736338717ULL;
}

static double now_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    ts.tv_sec  = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

/* ---------- CPU work: checksum and statistics ---------- */

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    return ~crc;
}

static void stats_add(stats_t *s, double v)
{
    if (s->n == 0 || v < s->min) s->min = v;
    if (s->n == 0 || v > s->max) s->max = v;
    s->n++;
    s->sum   += v;
    s->sumsq += v * v;
}

static double stats_mean(const stats_t *s)
{
    return s->n ? s->sum / (double)s->n : 0.0;
}

static double stats_variance(const stats_t *s)
{
    if (s->n < 2) return 0.0;
    double m = stats_mean(s);
    double var = s->sumsq / (double)s->n - m * m;
    return var > 0.0 ? var : 0.0;
}

/* ---------- disk: log, rotation, state file ---------- */

static void log_write(const char *text)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size >= LOG_ROTATE_BYTES) {
        remove(LOG_PATH_OLD);
        rename(LOG_PATH, LOG_PATH_OLD);
    }

    FILE *f = fopen(LOG_PATH, "a");
    if (!f) return;
    fputs(text, f);
    fclose(f);
}

static void state_load(state_t *st)
{
    st->seq = 0;
    st->last_crc = 0;

    FILE *f = fopen(STATE_PATH, "r");
    if (!f) return;

    char line[64];
    while (fgets(line, sizeof line, f)) {
        unsigned long v;
        if (sscanf(line, "seq=%lu", &v) == 1)
            st->seq = v;
        else if (sscanf(line, "crc=%lx", &v) == 1)
            st->last_crc = (uint32_t)v;
    }
    fclose(f);
}

static void state_save(const state_t *st)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) return;
    fprintf(f, "seq=%lu\ncrc=%08lx\n", st->seq, (unsigned long)st->last_crc);
    fclose(f);
}

/* Read back the log and compute statistics over the temperature readings. */
static void readback_window(void)
{
    stats_t window;
    memset(&window, 0, sizeof window);

    FILE *f = fopen(LOG_PATH, "r");
    if (!f) return;

    char line[256];
    while (fgets(line, sizeof line, f)) {
        const char *p = strstr(line, "temp=");
        double v;
        if (p && sscanf(p, "temp=%lf", &v) == 1)
            stats_add(&window, v);
    }
    fclose(f);

    char out[160];
    snprintf(out, sizeof out,
             "window n=%ld mean=%.2f var=%.4f min=%.2f max=%.2f\n",
             window.n, stats_mean(&window), stats_variance(&window),
             window.min, window.max);
    log_write(out);
}

/* ---------- batching ---------- */

static void batch_add(batch_t *b, const char *msg)
{
    if (b->count >= BATCH_MAX) return;
    snprintf(b->msgs[b->count], MSG_LEN_MAX, "%s", msg);
    b->count++;
}

/* ---------- networking (all calls bounded by timeouts) ---------- */

static int ipv4_addr(const char *ip, uint16_t port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port   = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static void set_io_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec  = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
}

static int connect_with_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) return -1;
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec  = secs;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc > 0) {
            int err = 0;
            socklen_t elen = sizeof err;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

static void udp_send(const char *ip, uint16_t port, const char *payload, size_t len)
{
    struct sockaddr_in sa;
    if (ipv4_addr(ip, port, &sa) < 0) return;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;

    set_io_timeouts(fd);
    sendto(fd, payload, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static void tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sa;
    if (ipv4_addr(ip, port, &sa) < 0) return;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return;

    if (connect_with_timeout(fd, (struct sockaddr *)&sa, sizeof sa, IO_TIMEOUT_SEC) == 0) {
        set_io_timeouts(fd);
        const char hello[] = "MQTT-SIM CONNECT dev-84e8f7dc7d63\r\n";
        send(fd, hello, sizeof hello - 1, 0);
    }
    close(fd);
}

/* Sends a minimal HTTP/1.0 GET and returns the status code, or -1. */
static int http_get(int fd, const char *host, const char *path)
{
    char req[256];
    char buf[256];

    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                     path, host);
    if (n < 0 || (size_t)n >= sizeof req) return -1;
    if (send(fd, req, (size_t)n, 0) != n) return -1;

    ssize_t r = recv(fd, buf, sizeof buf - 1, 0);
    if (r <= 0) return -1;
    buf[r] = '\0';

    int code = -1;
    if (sscanf(buf, "HTTP/%*d.%*d %d", &code) != 1)
        code = -1;
    return code;
}

static void internal_http(const char *ip)
{
    struct sockaddr_in sa;
    if (ipv4_addr(ip, 80, &sa) < 0) return;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return;

    if (connect_with_timeout(fd, (struct sockaddr *)&sa, sizeof sa, IO_TIMEOUT_SEC) == 0) {
        set_io_timeouts(fd);
        int code = http_get(fd, ip, "/status");
        char line[128];
        snprintf(line, sizeof line, "http %s /status -> %d\n", ip, code);
        log_write(line);
    }
    close(fd);
}

/* Resolves a name, then performs HTTP GET on port 80. */
static void external_fetch(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;

    memset(&hints, 0, sizeof hints);
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags    = AI_NUMERICSERV;

    /* Resolver timeouts are bounded by the libc resolver configuration. */
    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res) {
        char line[128];
        snprintf(line, sizeof line, "dns %s -> unresolved\n", host);
        log_write(line);
        return;
    }

    char addr[INET_ADDRSTRLEN] = "?";
    struct sockaddr_in *sin = (struct sockaddr_in *)res->ai_addr;
    inet_ntop(AF_INET, &sin->sin_addr, addr, sizeof addr);

    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0) {
        if (connect_with_timeout(fd, res->ai_addr, res->ai_addrlen, IO_TIMEOUT_SEC) == 0) {
            set_io_timeouts(fd);
            int code = http_get(fd, host, "/");
            char line[160];
            snprintf(line, sizeof line, "dns %s -> %s, http -> %d\n", host, addr, code);
            log_write(line);
        }
        close(fd);
    }
    freeaddrinfo(res);
}

/* ---------- batch flush: payload -> UDP telemetry + local log ---------- */

static void batch_flush(batch_t *b, state_t *st)
{
    if (b->count == 0) return;

    char payload[BATCH_MAX * (MSG_LEN_MAX + 1) + 1];
    size_t off = 0;

    for (int i = 0; i < b->count; i++) {
        size_t room = sizeof payload - off;
        int n = snprintf(payload + off, room, "%s\n", b->msgs[i]);
        if (n < 0 || (size_t)n >= room) break;
        off += (size_t)n;
    }
    payload[off] = '\0';

    uint32_t crc = crc32_buf((const unsigned char *)payload, off);
    st->last_crc = crc;

    udp_send(internal_hosts[0], TELEMETRY_PORT, payload, off);

    /* Append the batch to the log file, then a summary line. */
    log_write(payload);

    char summary[128];
    snprintf(summary, sizeof summary, "batch n=%d bytes=%zu crc=%08lx\n",
             b->count, off, (unsigned long)crc);
    log_write(summary);

    b->count = 0;
}

/* ---------- main loop ---------- */

int main(void)
{
    state_t st;
    batch_t batch;
    double start;
    int iter = 0;

    rng_seed_from_hex(SEED_HEX);
    state_load(&st);
    memset(&batch, 0, sizeof batch);

    start = now_sec();

    while (now_sec() - start < RUN_SECONDS) {
        iter++;

        /* 1. Sample a sensor and queue an MQTT-like telemetry message. */
        double temp = 18.0 + (double)(rng_next() % 1500) / 100.0;
        char msg[MSG_LEN_MAX];
        snprintf(msg, sizeof msg, "telemetry/sensor1 temp=%.2f seq=%lu",
                 temp, ++st.seq);
        batch_add(&batch, msg);

        if (batch.count >= BATCH_MAX || iter % 3 == 0)
            batch_flush(&batch, &st);

        /* 2. Internal traffic: TCP probe and HTTP request. */
        if (iter % 2 == 0)
            tcp_probe(internal_hosts[1], MQTT_PORT);

        if (iter % 3 == 1)
            internal_http(internal_hosts[2]);

        /* 3. External lookups with HTTP GET on port 80. */
        if (iter % 4 == 0)
            external_fetch(external_hosts[(iter / 4) % 3]);

        /* 4. Periodic read-back and statistics. */
        if (iter % 5 == 0)
            readback_window();

        state_save(&st);

        if (now_sec() - start >= RUN_SECONDS)
            break;

        sleep_ms(800 + (long)(rng_next() % 900));
    }

    batch_flush(&batch, &st);
    state_save(&st);
    return 0;
}
