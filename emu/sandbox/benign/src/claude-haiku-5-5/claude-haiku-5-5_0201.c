/*
 * iot_telemetry_agent.c
 *
 * Sensor logger and telemetry sync agent for an OpenWrt IoT gateway.
 * Each cycle it:
 *   - simulates a batch of sensor readings and appends them to a CSV file in /tmp
 *   - writes an event log and rotates it when it grows too large
 *   - reads the batch back, checks it with CRC-32 and computes statistics
 *   - sends UDP telemetry and probes internal endpoints
 *   - resolves and polls external web hosts (DNS + HTTP GET)
 *   - persists a small state file
 * Network operations use short timeouts and failures are ignored.
 *
 * Build with the OpenWrt toolchain:
 *   $(TARGET_CC) -std=c99 -O2 -Wall -o iot_telemetry_agent iot_telemetry_agent.c
 */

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
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS        120
#define CYCLE_SLEEP_MAX    5
#define SEED_HEX           "f1e3c01a70f7"
#define BATCH_SIZE         32
#define MAX_READBACK       262144
#define MAX_TEMP_SAMPLES   4096
#define LOG_PATH           "/tmp/iot_telemetry.log"
#define LOG_BACKUP_PATH    "/tmp/iot_telemetry.log.1"
#define READINGS_PATH      "/tmp/iot_readings.csv"
#define READINGS_ARCHIVE   "/tmp/iot_readings.csv.1"
#define STATE_PATH         "/tmp/iot_agent_state.txt"
#define LOG_ROTATE_BYTES   16384
#define NET_TIMEOUT_SEC    3
#define HTTP_BUF_SIZE      512

/* Internal gateway endpoints. */
static const char *INTERNAL_UDP_HOST   = "172.50.0.1";
static const uint16_t INTERNAL_UDP_PORT = 9999;
static const char *INTERNAL_TCP_HOST   = "172.50.0.2";
static const uint16_t INTERNAL_TCP_PORT = 8080;
static const char *INTERNAL_HTTP_HOST  = "192.168.1.1";

/* External hosts polled each cycle. */
static const char *EXTERNAL_HOSTS[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define EXTERNAL_HOST_COUNT (sizeof(EXTERNAL_HOSTS) / sizeof(EXTERNAL_HOSTS[0]))

typedef struct {
    double temperature;
    double humidity;
    double voltage;
} reading_t;

typedef struct {
    double mean;
    double mad;
    double min;
    double max;
} stats_t;

typedef struct {
    unsigned cycles;
    unsigned long total_bytes;
    uint32_t last_crc;
} state_t;

/* ---------- PRNG (xorshift64, seeded from the variation seed) ---------- */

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

static double rng_unit(void)
{
    return (double)(rng_next() >> 11) / 9007199254740992.0;
}

/* ---------- Logging with rotation ---------- */

static void rotate_file(const char *path, const char *backup, long limit)
{
    struct stat st;

    if (stat(path, &st) == 0 && (long)st.st_size > limit) {
        rename(path, backup); /* replaces the previous backup */
    }
}

static void log_event(const char *fmt, ...)
{
    char ts[32];
    time_t now;
    struct tm *tm;
    va_list ap;
    FILE *f;

    rotate_file(LOG_PATH, LOG_BACKUP_PATH, LOG_ROTATE_BYTES);

    f = fopen(LOG_PATH, "a");
    if (!f) {
        return;
    }

    now = time(NULL);
    tm = gmtime(&now);
    if (tm && strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%S", tm) > 0) {
        fprintf(f, "%s ", ts);
    }

    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);

    fputc('\n', f);
    fclose(f);
}

/* ---------- Checksum and statistics ---------- */

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++) {
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
        }
    }
    return ~crc;
}

static void compute_stats(const double *v, size_t n, stats_t *s)
{
    double sum = 0.0, dev = 0.0;
    size_t i;

    s->min = v[0];
    s->max = v[0];
    for (i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < s->min) s->min = v[i];
        if (v[i] > s->max) s->max = v[i];
    }
    s->mean = sum / (double)n;
    for (i = 0; i < n; i++) {
        double d = v[i] - s->mean;
        dev += (d < 0) ? -d : d;
    }
    s->mad = dev / (double)n;
}

/* ---------- Sensor simulation and disk I/O ---------- */

static void simulate_batch(reading_t *b, size_t n, double *temp_prev)
{
    size_t i;

    for (i = 0; i < n; i++) {
        *temp_prev += (rng_unit() - 0.5) * 0.6;
        if (*temp_prev < 15.0) *temp_prev = 15.0;
        if (*temp_prev > 35.0) *temp_prev = 35.0;

        b[i].temperature = *temp_prev;
        b[i].humidity = 40.0 + rng_unit() * 30.0;
        b[i].voltage = 3.30 + (rng_unit() - 0.5) * 0.02;
    }
}

static int append_batch(const reading_t *b, size_t n, unsigned cycle)
{
    FILE *f = fopen(READINGS_PATH, "a");
    size_t i;

    if (!f) {
        return -1;
    }
    for (i = 0; i < n; i++) {
        fprintf(f, "%u,%zu,%.2f,%.1f,%.3f\n",
                cycle, i, b[i].temperature, b[i].humidity, b[i].voltage);
    }
    fclose(f);
    return 0;
}

/* Reads the readings file back, checksums it and averages the temperatures. */
static int readback_check(uint32_t *crc_out, size_t *lines_out, double *mean_out)
{
    static double temps[MAX_TEMP_SAMPLES];
    FILE *f;
    long len;
    size_t got, n = 0;
    unsigned char *buf;
    char line[128];
    double sum = 0.0, t;

    f = fopen(READINGS_PATH, "rb");
    if (!f) {
        return -1;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return -1;
    }
    len = ftell(f);
    rewind(f);
    if (len <= 0 || len > MAX_READBACK) {
        fclose(f);
        return -1;
    }

    buf = malloc((size_t)len);
    if (!buf) {
        fclose(f);
        return -1;
    }
    got = fread(buf, 1, (size_t)len, f);
    fclose(f);

    *crc_out = crc32_buf(buf, got);
    free(buf);

    f = fopen(READINGS_PATH, "r");
    if (!f) {
        return -1;
    }
    while (fgets(line, sizeof line, f) && n < MAX_TEMP_SAMPLES) {
        if (sscanf(line, "%*u,%*u,%lf", &t) == 1) {
            temps[n++] = t;
            sum += t;
        }
    }
    fclose(f);

    *lines_out = n;
    *mean_out = (n > 0) ? sum / (double)n : 0.0;
    return 0;
}

static void load_state(state_t *s)
{
    FILE *f = fopen(STATE_PATH, "r");

    if (!f) {
        return;
    }
    if (fscanf(f, "cycles=%u bytes=%lu crc=%lx",
               &s->cycles, &s->total_bytes, (unsigned long *)&s->last_crc) != 3) {
        s->cycles = 0;
        s->total_bytes = 0;
        s->last_crc = 0;
    }
    fclose(f);
}

static void save_state(const state_t *s)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f) {
        return;
    }
    fprintf(f, "cycles=%u bytes=%lu crc=%08lx\n",
            s->cycles, s->total_bytes, (unsigned long)s->last_crc);
    fclose(f);
}

/* ---------- Networking (all operations bounded by timeouts) ---------- */

static void set_socket_timeouts(int fd, int secs)
{
    struct timeval tv;

    tv.tv_sec = secs;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int make_addr(const char *ip, uint16_t port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return (inet_pton(AF_INET, ip, &sa->sin_addr) == 1) ? 0 : -1;
}

/* Non-blocking connect with a bounded wait. Returns a connected fd or -1. */
static int connect_timeout(const struct sockaddr_in *sa, int secs)
{
    int fd, flags, rc, err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)sa, sizeof *sa);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    set_socket_timeouts(fd, secs);
    return fd;
}

static void send_udp_telemetry(const char *ip, uint16_t port, const char *payload)
{
    struct sockaddr_in sa;
    int fd;

    if (make_addr(ip, port, &sa) != 0) {
        return;
    }
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return;
    }
    set_socket_timeouts(fd, NET_TIMEOUT_SEC);
    sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static void tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sa;
    int fd;
    const char *hello = "HELLO gateway-agent\n";

    if (make_addr(ip, port, &sa) != 0) {
        log_event("tcp probe bad address %s", ip);
        return;
    }
    fd = connect_timeout(&sa, NET_TIMEOUT_SEC);
    if (fd < 0) {
        log_event("tcp probe %s:%u unreachable", ip, (unsigned)port);
        return;
    }
    send(fd, hello, strlen(hello), 0);
    close(fd);
    log_event("tcp probe %s:%u ok", ip, (unsigned)port);
}

/* Simple HTTP/1.0 GET. Returns number of response bytes stored, or -1. */
static long http_get(const struct sockaddr_in *sa, const char *host,
                     const char *path, char *body, size_t body_size)
{
    char req[256];
    int fd, n;
    size_t total = 0;
    ssize_t r;

    if (body_size == 0) {
        return -1;
    }

    fd = connect_timeout(sa, NET_TIMEOUT_SEC);
    if (fd < 0) {
        return -1;
    }

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\n"
                 "Host: %s\r\n"
                 "User-Agent: iot-telemetry-agent/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n < 0 || (size_t)n >= sizeof req) {
        close(fd);
        return -1;
    }
    if (send(fd, req, (size_t)n, 0) < 0) {
        close(fd);
        return -1;
    }

    while (total < body_size - 1 &&
           (r = recv(fd, body + total, body_size - 1 - total, 0)) > 0) {
        total += (size_t)r;
    }
    body[total] = '\0';
    close(fd);
    return (long)total;
}

static int resolve_ipv4(const char *name, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    /* Bounded by the resolver's own timeout settings. */
    rc = getaddrinfo(name, "80", &hints, &res);
    if (rc != 0 || !res) {
        if (res) {
            freeaddrinfo(res);
        }
        return -1;
    }
    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

static void fetch_external(const char *host)
{
    struct sockaddr_in sa;
    char buf[HTTP_BUF_SIZE];
    long n;

    if (resolve_ipv4(host, &sa) != 0) {
        log_event("dns lookup failed host=%s", host);
        return;
    }
    n = http_get(&sa, host, "/", buf, sizeof buf);
    log_event("http get host=%s bytes=%ld", host, n);
}

static void fetch_internal_http(void)
{
    struct sockaddr_in sa;
    char buf[HTTP_BUF_SIZE];
    long n;

    if (make_addr(INTERNAL_HTTP_HOST, 80, &sa) != 0) {
        return;
    }
    n = http_get(&sa, INTERNAL_HTTP_HOST, "/status", buf, sizeof buf);
    log_event("internal http %s bytes=%ld", INTERNAL_HTTP_HOST, n);
}

/* ---------- Main loop ---------- */

int main(void)
{
    state_t st;
    reading_t batch[BATCH_SIZE];
    double temps[BATCH_SIZE];
    double prev_temp = 22.0;
    stats_t ts;
    time_t start;
    uint32_t crc = 0;
    size_t lines = 0;
    double rb_mean = 0.0;
    char payload[128];
    size_t i;

    rng_state = strtoull(SEED_HEX, NULL, 16) | 1u; /* xorshift needs nonzero */

    memset(&st, 0, sizeof st);
    load_state(&st);

    log_event("agent start seed=%s prior_cycles=%u", SEED_HEX, st.cycles);
    start = time(NULL);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        unsigned cycle = st.cycles + 1;
        double elapsed, remaining;

        /* Sensor batch to disk. */
        simulate_batch(batch, BATCH_SIZE, &prev_temp);
        if (append_batch(batch, BATCH_SIZE, cycle) != 0) {
            log_event("append failed cycle=%u", cycle);
        }

        /* CPU work: statistics over the batch. */
        for (i = 0; i < BATCH_SIZE; i++) {
            temps[i] = batch[i].temperature;
        }
        compute_stats(temps, BATCH_SIZE, &ts);
        log_event("cycle=%u temp mean=%.2f mad=%.3f min=%.2f max=%.2f",
                  cycle, ts.mean, ts.mad, ts.min, ts.max);

        /* Read back and verify the stored batch. */
        if (readback_check(&crc, &lines, &rb_mean) == 0) {
            log_event("readback lines=%zu crc=%08lx mean=%.2f",
                      lines, (unsigned long)crc, rb_mean);
        } else {
            log_event("readback failed cycle=%u", cycle);
        }

        /* Telemetry to internal endpoints. */
        snprintf(payload, sizeof payload,
                 "cycle=%u temp=%.2f crc=%08lx",
                 cycle, ts.mean, (unsigned long)crc);
        send_udp_telemetry(INTERNAL_UDP_HOST, INTERNAL_UDP_PORT, payload);
        tcp_probe(INTERNAL_TCP_HOST, INTERNAL_TCP_PORT);
        fetch_internal_http();

        /* DNS lookup and HTTP GET for external hosts. */
        for (i = 0; i < EXTERNAL_HOST_COUNT; i++) {
            fetch_external(EXTERNAL_HOSTS[i]);
        }

        /* Persist state. */
        st.cycles = cycle;
        st.total_bytes += BATCH_SIZE * 32UL;
        st.last_crc = crc;
        save_state(&st);

        /* Occasional file housekeeping, limited to /tmp. */
        if (cycle % 5 == 0) {
            rename(READINGS_PATH, READINGS_ARCHIVE);
            log_event("readings archived cycle=%u", cycle);
        }
        if (cycle % 10 == 0) {
            unlink(LOG_BACKUP_PATH);
        }

        /* Sleep for the rest of the run window, in short steps. */
        elapsed = difftime(time(NULL), start);
        remaining = (double)RUN_SECONDS - elapsed;
        if (remaining > 0) {
            unsigned step = (remaining < CYCLE_SLEEP_MAX) ? (unsigned)remaining
                                                          : CYCLE_SLEEP_MAX;
            if (step == 0) {
                step = 1;
            }
            sleep(step);
        }
    }

    log_event("agent stop cycles=%u", st.cycles);
    return 0;
}
