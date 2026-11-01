#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS       120
#define SEED              0x7f28278b6524ULL
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_ROTATED_PATH  "/tmp/iot_telemetry.log.1"
#define STATE_PATH        "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES  4096L
#define UPLOAD_MAX        1024
#define CONNECT_TIMEOUT_S 2
#define IO_TIMEOUT_S      2
#define UDP_PORT          8125
#define HTTP_PORT         80
#define RESP_MAX          512
#define REQ_MAX           1400
#define WINDOW            32

static const char *const INTERNAL_HOSTS[] = {
    "172.50.0.1", "172.50.0.2", "192.168.1.1"
};
#define N_INTERNAL (sizeof(INTERNAL_HOSTS) / sizeof(INTERNAL_HOSTS[0]))

static const char *const EXTERNAL_HOSTS[] = {
    "www.google.com", "www.bing.com", "example.com"
};
#define N_EXTERNAL (sizeof(EXTERNAL_HOSTS) / sizeof(EXTERNAL_HOSTS[0]))

static uint64_t rng_state = SEED;
static double window_temp[WINDOW];
static int window_fill = 0;
static int window_pos = 0;

/* ---------- small deterministic PRNG (xorshift64) ---------- */

static uint32_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state >> 16);
}

/* ---------- CPU work: CRC32 and statistics ---------- */

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
    }
    return ~crc;
}

static double simple_sqrt(double v)
{
    double g;
    int i;

    if (v <= 0.0)
        return 0.0;
    g = v > 1.0 ? v : 1.0;
    for (i = 0; i < 30; i++)
        g = 0.5 * (g + v / g);
    return g;
}

static void window_push(double v)
{
    window_temp[window_pos] = v;
    window_pos = (window_pos + 1) % WINDOW;
    if (window_fill < WINDOW)
        window_fill++;
}

static void window_stats(double *mean, double *sd)
{
    double sum = 0.0, var = 0.0;
    int i;

    if (window_fill == 0) {
        *mean = 0.0;
        *sd = 0.0;
        return;
    }
    for (i = 0; i < window_fill; i++)
        sum += window_temp[i];
    *mean = sum / window_fill;

    for (i = 0; i < window_fill; i++) {
        double d = window_temp[i] - *mean;
        var += d * d;
    }
    var /= window_fill;
    *sd = simple_sqrt(var);
}

/* ---------- simulated sensor ---------- */

static void sample_readings(double *temp, double *hum, uint32_t seq)
{
    double noise_t = ((double)(rng_next() % 1000) / 1000.0 - 0.5) * 2.0;
    double noise_h = ((double)(rng_next() % 1000) / 1000.0 - 0.5) * 4.0;
    double phase = (double)(seq % 24) / 24.0;
    double tri = phase < 0.5 ? phase * 2.0 : (1.0 - phase) * 2.0;

    *temp = 18.0 + 6.0 * tri + noise_t;
    *hum = 45.0 + 10.0 * (1.0 - tri) + noise_h;
}

static int parse_reading_line(const char *line, long *ts, double *temp,
                              double *hum, uint32_t *seq)
{
    return sscanf(line, "ts=%ld temp=%lf hum=%lf seq=%u",
                  ts, temp, hum, seq) == 4;
}

/* ---------- local log and state files (all under /tmp) ---------- */

static void log_append(const char *fmt, ...)
{
    va_list ap;
    FILE *f = fopen(LOG_PATH, "a");

    if (!f)
        return;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static void log_rotate_if_needed(void)
{
    FILE *f = fopen(LOG_PATH, "r");
    long size = 0;

    if (!f)
        return;
    if (fseek(f, 0, SEEK_END) == 0)
        size = ftell(f);
    fclose(f);

    if (size >= LOG_ROTATE_BYTES) {
        remove(LOG_ROTATED_PATH);
        rename(LOG_PATH, LOG_ROTATED_PATH);
    }
}

static uint32_t state_load_and_bump(void)
{
    uint32_t seq = 0;
    FILE *f = fopen(STATE_PATH, "r");

    if (f) {
        if (fscanf(f, "%u", &seq) != 1)
            seq = 0;
        fclose(f);
    }
    seq++;

    f = fopen(STATE_PATH, "w");
    if (f) {
        fprintf(f, "%u\n", seq);
        fclose(f);
    }
    return seq;
}

/* ---------- networking with short timeouts ---------- */

static void set_io_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = IO_TIMEOUT_S;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static int tcp_connect_sa(const struct sockaddr *sa, socklen_t len)
{
    int fd, flags, rc, err = 0;
    socklen_t elen = sizeof(err);
    fd_set wfds;
    struct timeval tv;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = CONNECT_TIMEOUT_S;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
            rc = (err == 0) ? 0 : -1;
        } else {
            rc = -1;
        }
    }

    if (rc != 0) {
        close(fd);
        return -1;
    }

    fcntl(fd, F_SETFL, flags);
    set_io_timeouts(fd);
    return fd;
}

static int http_exchange(int fd, const char *host, const char *method,
                         const char *path, const char *body, size_t body_len,
                         char *resp, size_t cap)
{
    char req[REQ_MAX];
    int n, status = -1;
    size_t total_len, sent = 0, total = 0;

    n = snprintf(req, sizeof(req),
                 "%s %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
                 "Connection: close\r\nContent-Length: %lu\r\n\r\n",
                 method, path, host, (unsigned long)body_len);
    if (n < 0 || (size_t)n + body_len >= sizeof(req))
        return -1;
    if (body_len)
        memcpy(req + n, body, body_len);
    total_len = (size_t)n + body_len;

    while (sent < total_len) {
        ssize_t w = send(fd, req + sent, total_len - sent, 0);
        if (w <= 0)
            return -1;
        sent += (size_t)w;
    }

    resp[0] = '\0';
    while (total + 1 < cap) {
        ssize_t got = recv(fd, resp + total, cap - 1 - total, 0);
        if (got <= 0)
            break;
        total += (size_t)got;
    }
    resp[total] = '\0';

    if (sscanf(resp, "HTTP/%*d.%*d %d", &status) != 1)
        return -1;
    return status;
}

static void send_udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sin;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_port = htons(UDP_PORT);
    if (inet_pton(AF_INET, ip, &sin.sin_addr) == 1)
        sendto(fd, payload, strlen(payload), 0,
               (struct sockaddr *)&sin, sizeof(sin));
    close(fd);
}

static void probe_internal(const char *ip)
{
    struct sockaddr_in sin;
    char resp[RESP_MAX];
    int fd, status;

    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_port = htons(HTTP_PORT);
    if (inet_pton(AF_INET, ip, &sin.sin_addr) != 1)
        return;

    fd = tcp_connect_sa((struct sockaddr *)&sin, sizeof(sin));
    if (fd < 0) {
        log_append("probe %s:80 unreachable", ip);
        return;
    }
    status = http_exchange(fd, ip, "GET", "/status", NULL, 0,
                           resp, sizeof(resp));
    close(fd);
    log_append("probe %s:80 status=%d", ip, status);
}

static void fetch_external(const char *host)
{
    struct addrinfo hints, *res = NULL, *p;
    char resp[RESP_MAX];
    int fd = -1, status = -1;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res) {
        log_append("dns %s failed", host);
        return;
    }
    for (p = res; p && fd < 0; p = p->ai_next)
        fd = tcp_connect_sa(p->ai_addr, p->ai_addrlen);
    freeaddrinfo(res);

    if (fd < 0) {
        log_append("fetch %s unreachable", host);
        return;
    }
    status = http_exchange(fd, host, "GET", "/", NULL, 0, resp, sizeof(resp));
    close(fd);
    log_append("fetch %s status=%d", host, status);
}

static void upload_log_tail(void)
{
    char buf[UPLOAD_MAX];
    char resp[RESP_MAX];
    struct sockaddr_in sin;
    FILE *f;
    long size = 0, start;
    size_t n = 0;
    int fd, status;

    f = fopen(LOG_PATH, "r");
    if (!f)
        return;
    if (fseek(f, 0, SEEK_END) == 0)
        size = ftell(f);
    start = size > (long)UPLOAD_MAX ? size - (long)UPLOAD_MAX : 0;
    if (fseek(f, start, SEEK_SET) == 0)
        n = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    if (n == 0)
        return;

    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_port = htons(HTTP_PORT);
    if (inet_pton(AF_INET, INTERNAL_HOSTS[0], &sin.sin_addr) != 1)
        return;

    fd = tcp_connect_sa((struct sockaddr *)&sin, sizeof(sin));
    if (fd < 0) {
        log_append("sync %s unreachable", INTERNAL_HOSTS[0]);
        return;
    }
    status = http_exchange(fd, INTERNAL_HOSTS[0], "POST", "/telemetry",
                           buf, n, resp, sizeof(resp));
    close(fd);
    log_append("sync %s bytes=%lu status=%d", INTERNAL_HOSTS[0],
               (unsigned long)n, status);
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t deadline;
    uint32_t iter = 0;
    size_t i;

    signal(SIGPIPE, SIG_IGN);
    deadline = time(NULL) + RUN_SECONDS;

    log_append("boot telemetry agent seed=%llx",
               (unsigned long long)SEED);

    while (time(NULL) < deadline) {
        uint32_t seq, ps;
        long ts, ts2;
        double temp, hum, pt, ph, mean, sd;
        char line[160];
        char payload[128];
        uint32_t crc;

        iter++;

        /* sample, compute statistics, and write the device log */
        seq = state_load_and_bump();
        ts = (long)time(NULL);
        sample_readings(&temp, &hum, seq);
        window_push(temp);
        window_stats(&mean, &sd);

        snprintf(line, sizeof(line), "ts=%ld temp=%.2f hum=%.2f seq=%u",
                 ts, temp, hum, seq);
        crc = crc32_buf((const unsigned char *)line, strlen(line));

        log_rotate_if_needed();
        if (parse_reading_line(line, &ts2, &pt, &ph, &ps) && ps == seq)
            log_append("%s mean=%.2f sd=%.2f crc=%08lx",
                       line, mean, sd, (unsigned long)crc);
        else
            log_append("parse error seq=%u", seq);

        /* telemetry to internal endpoints */
        snprintf(payload, sizeof(payload),
                 "{\"seq\":%u,\"t\":%.2f,\"h\":%.2f}", seq, temp, hum);
        for (i = 0; i < N_INTERNAL; i++) {
            send_udp_telemetry(INTERNAL_HOSTS[i], payload);
            probe_internal(INTERNAL_HOSTS[i]);
        }

        /* external DNS lookups and HTTP GETs */
        for (i = 0; i < N_EXTERNAL; i++) {
            if (time(NULL) >= deadline)
                break;
            fetch_external(EXTERNAL_HOSTS[i]);
        }

        /* periodic sync of recent log data */
        upload_log_tail();

        /* occasional cleanup of the rotated log in /tmp */
        if (rng_next() % 4 == 0)
            remove(LOG_ROTATED_PATH);

        /* sleep with jitter, bounded by the overall deadline */
        {
            time_t now = time(NULL);
            long left;
            unsigned pause;

            if (now >= deadline)
                break;
            left = (long)(deadline - now);
            pause = 8u + rng_next() % 7u;
            if ((long)pause > left)
                pause = (unsigned)left;
            sleep(pause);
        }
    }

    log_append("shutdown after %u iterations", iter);
    return 0;
}
