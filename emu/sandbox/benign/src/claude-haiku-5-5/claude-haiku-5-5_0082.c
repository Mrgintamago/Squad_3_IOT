/* iot_agent.c - periodic telemetry and update-check agent for OpenWrt (musl, C99) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS       120
#define IO_TIMEOUT_SEC    3
#define CONNECT_TIMEOUT   2
#define READINGS          64
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_PATH_OLD      "/tmp/iot_telemetry.log.1"
#define STATE_PATH        "/tmp/iot_state.txt"
#define LOG_ROTATE_BYTES  (32L * 1024L)
#define TELEMETRY_IP      "172.50.0.1"
#define TELEMETRY_PORT    9000
#define MANIFEST_HOST     "192.168.1.1"
#define MANIFEST_PATH     "/firmware/manifest.json"
#define DEVICE_SEED       0xb29a812d3841ULL

static const char *internal_ips[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
static const size_t N_INTERNAL = sizeof(internal_ips) / sizeof(internal_ips[0]);
static const size_t N_EXTERNAL = sizeof(external_hosts) / sizeof(external_hosts[0]);

typedef struct {
    double mean;
    double variance;
    double min;
    double max;
} stats_t;

static uint64_t rng_state = DEVICE_SEED;

static uint32_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)rng_state;
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static int set_nonblock(int fd, int on)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    return fcntl(fd, F_SETFL, on ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK));
}

/* Resolve an IPv4 literal or hostname. Returns 0 on success. */
static int make_sockaddr(const char *host, int port, struct sockaddr_in *sa)
{
    struct addrinfo hints, *res = NULL;
    char pbuf[8];

    memset(sa, 0, sizeof(*sa));
    if (inet_pton(AF_INET, host, &sa->sin_addr) == 1) {
        sa->sin_family = AF_INET;
        sa->sin_port = htons((uint16_t)port);
        return 0;
    }

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(pbuf, sizeof(pbuf), "%d", port);
    if (getaddrinfo(host, pbuf, &hints, &res) != 0 || res == NULL)
        return -1;
    memcpy(sa, res->ai_addr, sizeof(*sa));
    freeaddrinfo(res);
    return 0;
}

/* TCP connect with a bounded timeout. Returns a connected fd or -1. */
static int connect_timeout(const struct sockaddr *sa, socklen_t len, int timeout_sec)
{
    fd_set wfds;
    struct timeval tv;
    struct timeval io;
    int err = 0;
    socklen_t errlen = sizeof(err);
    int fd, rc;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    set_nonblock(fd, 1);
    rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &errlen);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    set_nonblock(fd, 0);
    io.tv_sec = IO_TIMEOUT_SEC;
    io.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof(io));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof(io));
    return fd;
}

/* Minimal HTTP/1.0 GET. Returns bytes stored in buf, or -1. */
static int http_get_sa(const struct sockaddr_in *sa, const char *host,
                       const char *path, char *buf, size_t buflen)
{
    char req[512];
    size_t total = 0;
    int n, fd;

    fd = connect_timeout((const struct sockaddr *)sa, sizeof(*sa), CONNECT_TIMEOUT);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof(req),
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/1.2\r\nConnection: close\r\n\r\n",
                 path, host);
    if (n < 0 || (size_t)n >= sizeof(req) || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    while (total + 1 < buflen) {
        ssize_t r = recv(fd, buf + total, buflen - 1 - total, 0);
        if (r <= 0)
            break;
        total += (size_t)r;
    }
    buf[total] = '\0';
    close(fd);
    return (int)total;
}

static int parse_http_status(const char *resp)
{
    int major, minor, code;
    if (sscanf(resp, "HTTP/%d.%d %d", &major, &minor, &code) == 3)
        return code;
    return -1;
}

/* ---------- disk helpers (/tmp only) ---------- */

static void append_log(const char *line)
{
    struct stat st;
    FILE *f;

    if (stat(LOG_PATH, &st) == 0 && (long)st.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_PATH_OLD);
        rename(LOG_PATH, LOG_PATH_OLD);
    }

    f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%ld %s\n", (long)time(NULL), line);
    fclose(f);
}

static void save_state(unsigned long seq, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "seq=%lu\ncrc=%08lx\n", seq, (unsigned long)crc);
    fclose(f);
}

static unsigned long load_state_seq(void)
{
    unsigned long seq = 0;
    char line[64];
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return 0;
    while (fgets(line, sizeof(line), f))
        sscanf(line, "seq=%lu", &seq);
    fclose(f);
    return seq;
}

static void cleanup_tmp(void)
{
    remove(LOG_PATH_OLD);
}

/* ---------- CPU work ---------- */

static uint32_t crc32_update(uint32_t crc, const unsigned char *data, size_t len)
{
    size_t i;
    int k;

    crc = ~crc;
    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void compute_stats(const double *v, size_t n, stats_t *s)
{
    double sum = 0.0, sq = 0.0;
    size_t i;

    s->min = s->max = v[0];
    for (i = 0; i < n; i++) {
        sum += v[i];
        sq += v[i] * v[i];
        if (v[i] < s->min)
            s->min = v[i];
        if (v[i] > s->max)
            s->max = v[i];
    }
    s->mean = sum / (double)n;
    s->variance = sq / (double)n - s->mean * s->mean;
    if (s->variance < 0.0)
        s->variance = 0.0;
}

/* ---------- network activity ---------- */

static void send_telemetry(unsigned long seq, const stats_t *s, uint32_t crc)
{
    char msg[256];
    struct sockaddr_in sa;
    int fd, n;

    n = snprintf(msg, sizeof(msg),
                 "{\"dev\":\"gw-01\",\"seq\":%lu,\"mean\":%.2f,\"var\":%.2f,"
                 "\"min\":%.2f,\"max\":%.2f,\"crc\":\"%08lx\"}",
                 seq, s->mean, s->variance, s->min, s->max, (unsigned long)crc);
    if (n < 0 || (size_t)n >= sizeof(msg))
        return;

    if (make_sockaddr(TELEMETRY_IP, TELEMETRY_PORT, &sa) < 0)
        return;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    sendto(fd, msg, (size_t)n, 0, (struct sockaddr *)&sa, sizeof(sa));
    close(fd);
}

static void check_manifest(void)
{
    char resp[2048];
    char line[160];
    struct sockaddr_in sa;
    char *body;
    int got, code;

    if (make_sockaddr(MANIFEST_HOST, 80, &sa) < 0) {
        append_log("manifest: resolve failed");
        return;
    }

    got = http_get_sa(&sa, MANIFEST_HOST, MANIFEST_PATH, resp, sizeof(resp));
    if (got <= 0) {
        append_log("manifest: no response");
        return;
    }

    code = parse_http_status(resp);
    body = strstr(resp, "\r\n\r\n");
    body = body ? body + 4 : resp;
    snprintf(line, sizeof(line), "manifest: status=%d bytes=%zu", code, strlen(body));
    append_log(line);
}

static void probe_internal(void)
{
    size_t i;
    char line[160];

    for (i = 0; i < N_INTERNAL; i++) {
        struct sockaddr_in sa;
        int fd;

        if (make_sockaddr(internal_ips[i], 80, &sa) < 0)
            continue;

        fd = connect_timeout((struct sockaddr *)&sa, sizeof(sa), CONNECT_TIMEOUT);
        if (fd >= 0) {
            close(fd);
            snprintf(line, sizeof(line), "tcp: %s:80 connected", internal_ips[i]);
        } else {
            snprintf(line, sizeof(line), "tcp: %s:80 no answer", internal_ips[i]);
        }
        append_log(line);
    }
}

static void fetch_external(void)
{
    size_t i;
    char resp[1024];
    char line[192];

    for (i = 0; i < N_EXTERNAL; i++) {
        struct sockaddr_in sa;
        int got, code;

        if (make_sockaddr(external_hosts[i], 80, &sa) < 0) {
            snprintf(line, sizeof(line), "dns: %s failed", external_hosts[i]);
            append_log(line);
            continue;
        }

        got = http_get_sa(&sa, external_hosts[i], "/", resp, sizeof(resp));
        code = (got > 0) ? parse_http_status(resp) : -1;
        snprintf(line, sizeof(line), "http: %s -> %d", external_hosts[i], code);
        append_log(line);
    }
}

/* ---------- main loop ---------- */

int main(void)
{
    double readings[READINGS];
    time_t start = time(NULL);
    unsigned long seq = load_state_seq();
    uint32_t crc = 0;

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        stats_t st;
        char line[256];
        size_t i;
        double remaining;
        long pause_ms;

        seq++;

        /* Synthetic readings and statistics */
        for (i = 0; i < READINGS; i++)
            readings[i] = 20.0 + (double)(rng_next() % 1000u) / 100.0;

        compute_stats(readings, READINGS, &st);
        crc = crc32_update(crc, (const unsigned char *)readings, sizeof(readings));

        /* Disk: log, persist state, read it back */
        snprintf(line, sizeof(line), "reading seq=%lu mean=%.2f var=%.2f crc=%08lx",
                 seq, st.mean, st.variance, (unsigned long)crc);
        append_log(line);
        save_state(seq, crc);
        if (load_state_seq() != seq)
            append_log("state: readback mismatch");

        /* Network */
        send_telemetry(seq, &st, crc);
        check_manifest();
        probe_internal();
        fetch_external();

        if (seq % 5 == 0)
            cleanup_tmp();

        /* Sleep between iterations without overrunning the run window */
        remaining = (double)RUN_SECONDS - difftime(time(NULL), start);
        if (remaining > 5.0)
            pause_ms = 5000;
        else if (remaining > 0.0)
            pause_ms = (long)(remaining * 1000.0);
        else
            pause_ms = 0;

        if (pause_ms > 0)
            sleep_ms(pause_ms);
    }

    return 0;
}
