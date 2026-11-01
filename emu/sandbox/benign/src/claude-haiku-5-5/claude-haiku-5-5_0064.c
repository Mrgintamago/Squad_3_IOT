/* gateway_poll.c - CoAP-style status poller for child devices (OpenWrt, musl) */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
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

#define VARIATION_SEED   "dfc4d2b2b4d3"
#define RUN_SECONDS      120
#define LOOP_PAUSE_SEC   4
#define NET_TIMEOUT_SEC  1
#define COAP_PORT        5683
#define TELEMETRY_PORT   9999
#define HTTP_PORT        80
#define WINDOW_LEN       32
#define LOG_ROTATE_BYTES (64L * 1024L)
#define LOG_PATH         "/tmp/gw_readings.log"
#define LOG_OLD_PATH     "/tmp/gw_readings.log.1"
#define STATE_PATH       "/tmp/gw_state.txt"
#define STATE_TMP_PATH   "/tmp/gw_state.tmp"

static const char *const internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *const external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    unsigned long iterations;
    unsigned long coap_replies;
    unsigned long tcp_connects;
    unsigned long udp_sent;
    unsigned long dns_ok;
    unsigned long http_ok;
    unsigned long log_lines;
    unsigned long rotations;
} counters_t;

static uint64_t rng_state = 1;

static uint64_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 11) / 9007199254740992.0;
}

/* CRC-32 (IEEE) over a buffer */
static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= buf[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void window_stats(const double *v, size_t n, double *mean, double *var)
{
    double sum = 0.0, sq = 0.0;
    size_t i;

    if (n == 0) {
        *mean = 0.0;
        *var = 0.0;
        return;
    }
    for (i = 0; i < n; i++)
        sum += v[i];
    *mean = sum / (double)n;
    for (i = 0; i < n; i++)
        sq += (v[i] - *mean) * (v[i] - *mean);
    *var = sq / (double)n;
}

static double window_median(const double *v, size_t n)
{
    double tmp[WINDOW_LEN];
    double key;
    size_t i, j;

    if (n == 0)
        return 0.0;
    for (i = 0; i < n; i++)
        tmp[i] = v[i];
    for (i = 1; i < n; i++) {
        key = tmp[i];
        j = i;
        while (j > 0 && tmp[j - 1] > key) {
            tmp[j] = tmp[j - 1];
            j--;
        }
        tmp[j] = key;
    }
    return tmp[n / 2];
}

static void set_io_timeout(int fd, int sec)
{
    struct timeval tv;

    tv.tv_sec = sec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int make_addr(const char *host, uint16_t port, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, NULL, &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;

    *out = *(struct sockaddr_in *)res->ai_addr;
    out->sin_port = htons(port);
    freeaddrinfo(res);
    return 0;
}

/* Non-blocking connect bounded by a select() timeout */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t salen, int sec)
{
    int flags, rc, err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, salen);
    if (rc < 0 && errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = sec;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc > 0) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return rc < 0 ? -1 : 0;
}

static int tcp_connect_to(const struct sockaddr_in *dst)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0)
        return -1;
    set_io_timeout(fd, NET_TIMEOUT_SEC);
    if (connect_timeout(fd, (const struct sockaddr *)dst, sizeof *dst, NET_TIMEOUT_SEC) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/* Plain HTTP/1.0 GET; returns 0 when a status line came back */
static int http_get(const char *host_name, const struct sockaddr_in *dst,
                    const char *path, counters_t *c)
{
    char req[256];
    char resp[512];
    size_t total = 0;
    ssize_t n;
    int fd, rc = -1;

    fd = tcp_connect_to(dst);
    if (fd < 0)
        return -1;
    c->tcp_connects++;

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: gw-poller/1.0\r\nConnection: close\r\n\r\n",
             path, host_name);

    if (send(fd, req, strlen(req), 0) >= 0) {
        while (total < sizeof resp - 1) {
            n = recv(fd, resp + total, sizeof resp - 1 - total, 0);
            if (n <= 0)
                break;
            total += (size_t)n;
        }
        resp[total] = '\0';
        if (total >= 5 && strncmp(resp, "HTTP/", 5) == 0) {
            c->http_ok++;
            rc = 0;
        }
    }

    close(fd);
    return rc;
}

/* UDP send, optionally waiting for one reply */
static int udp_exchange(const struct sockaddr_in *dst, const void *msg, size_t len,
                        unsigned char *reply, size_t cap, ssize_t *got)
{
    int fd, rc = -1;

    *got = 0;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;

    set_io_timeout(fd, NET_TIMEOUT_SEC);
    if (sendto(fd, msg, len, 0, (const struct sockaddr *)dst, sizeof *dst) == (ssize_t)len) {
        rc = 0;
        if (reply && cap) {
            *got = recv(fd, reply, cap, 0);
            if (*got < 0)
                *got = 0;
        }
    }

    close(fd);
    return rc;
}

/* CoAP CON GET /status: ver=1, type=CON, tkl=2, code=GET */
static size_t coap_build_status_get(unsigned char *buf, uint16_t mid)
{
    buf[0] = 0x42;
    buf[1] = 0x01;
    buf[2] = (unsigned char)(mid >> 8);
    buf[3] = (unsigned char)(mid & 0xFF);
    buf[4] = 0xA5;
    buf[5] = 0x5A;
    buf[6] = 0xB6;              /* option 11 (Uri-Path), length 6 */
    memcpy(buf + 7, "status", 6);
    return 13;
}

static void poll_children(struct sockaddr_in *addrs, counters_t *c, uint16_t mid)
{
    unsigned char coap[16];
    unsigned char reply[128];
    struct sockaddr_in dst;
    ssize_t got = 0;
    size_t i, len;

    for (i = 0; i < N_INTERNAL; i++) {
        dst = addrs[i];
        dst.sin_port = htons(COAP_PORT);
        len = coap_build_status_get(coap, (uint16_t)(mid + i));
        if (udp_exchange(&dst, coap, len, reply, sizeof reply, &got) == 0) {
            c->udp_sent++;
            if (got > 0)
                c->coap_replies++;
        }

        dst.sin_port = htons(HTTP_PORT);
        http_get(internal_hosts[i], &dst, "/status", c);
    }
}

static void send_telemetry(const struct sockaddr_in *gw, counters_t *c,
                           unsigned long seq, double temp, double hum)
{
    char msg[160];
    struct sockaddr_in dst = *gw;
    ssize_t got = 0;
    int n;

    dst.sin_port = htons(TELEMETRY_PORT);
    n = snprintf(msg, sizeof msg,
                 "{\"dev\":\"gw01\",\"seq\":%lu,\"temp\":%.2f,\"hum\":%.2f}",
                 seq, temp, hum);
    if (n > 0 && udp_exchange(&dst, msg, (size_t)n, NULL, 0, &got) == 0)
        c->udp_sent++;
}

static void external_checks(counters_t *c)
{
    struct sockaddr_in dst;
    size_t i;

    for (i = 0; i < N_EXTERNAL; i++) {
        if (make_addr(external_hosts[i], HTTP_PORT, &dst) != 0)
            continue;
        c->dns_ok++;
        http_get(external_hosts[i], &dst, "/", c);
    }
}

static void log_append(counters_t *c, const char *line)
{
    struct stat st;
    FILE *fp;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        unlink(LOG_OLD_PATH);
        rename(LOG_PATH, LOG_OLD_PATH);
        c->rotations++;
    }

    fp = fopen(LOG_PATH, "a");
    if (!fp)
        return;
    fputs(line, fp);
    fputc('\n', fp);
    fclose(fp);
    c->log_lines++;
}

/* Read the log back, returning its CRC and line count */
static uint32_t log_readback(size_t *lines_out)
{
    FILE *fp = fopen(LOG_PATH, "r");
    unsigned char *buf;
    size_t n = 0, i, lines = 0;
    uint32_t crc = 0;

    *lines_out = 0;
    if (!fp)
        return 0;

    buf = malloc(LOG_ROTATE_BYTES);
    if (buf) {
        n = fread(buf, 1, LOG_ROTATE_BYTES, fp);
        for (i = 0; i < n; i++) {
            if (buf[i] == '\n')
                lines++;
        }
        crc = crc32_buf(buf, n);
        free(buf);
    }

    fclose(fp);
    *lines_out = lines;
    return crc;
}

static void state_load(counters_t *c)
{
    FILE *fp = fopen(STATE_PATH, "r");
    unsigned long v;

    if (!fp)
        return;
    if (fscanf(fp, "iterations=%lu", &v) == 1)
        c->iterations = v;
    fclose(fp);
}

static void state_save(const counters_t *c, double mean, double var,
                       uint32_t crc, size_t lines)
{
    FILE *fp = fopen(STATE_TMP_PATH, "w");

    if (!fp)
        return;
    fprintf(fp, "iterations=%lu\n", c->iterations);
    fprintf(fp, "coap_replies=%lu\n", c->coap_replies);
    fprintf(fp, "tcp_connects=%lu\n", c->tcp_connects);
    fprintf(fp, "udp_sent=%lu\n", c->udp_sent);
    fprintf(fp, "dns_ok=%lu\n", c->dns_ok);
    fprintf(fp, "http_ok=%lu\n", c->http_ok);
    fprintf(fp, "log_lines=%lu\n", c->log_lines);
    fprintf(fp, "rotations=%lu\n", c->rotations);
    fprintf(fp, "window_mean=%.3f\nwindow_var=%.4f\n", mean, var);
    fprintf(fp, "log_crc=%08lx\nlog_readback_lines=%lu\n",
            (unsigned long)crc, (unsigned long)lines);
    fclose(fp);
    rename(STATE_TMP_PATH, STATE_PATH);
}

int main(void)
{
    counters_t c;
    struct sockaddr_in internal_addr[N_INTERNAL];
    double window[WINDOW_LEN];
    double value, left;
    double mean = 0.0, var = 0.0;
    size_t wn = 0, have, i, lines = 0;
    unsigned long seq = 0;
    uint32_t crc = 0;
    time_t start;
    char line[192];

    signal(SIGPIPE, SIG_IGN);

    rng_state = strtoull(VARIATION_SEED, NULL, 16);
    if (rng_state == 0)
        rng_state = 0x9E3779B97F4A7C15ULL;

    memset(&c, 0, sizeof c);
    memset(internal_addr, 0, sizeof internal_addr);
    for (i = 0; i < N_INTERNAL; i++) {
        internal_addr[i].sin_family = AF_INET;
        inet_pton(AF_INET, internal_hosts[i], &internal_addr[i].sin_addr);
    }

    state_load(&c);
    start = time(NULL);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        c.iterations++;
        seq++;

        poll_children(internal_addr, &c, (uint16_t)seq);

        value = 21.0 + 3.0 * rng_unit();
        send_telemetry(&internal_addr[0], &c, seq, value, 40.0 + 20.0 * rng_unit());

        external_checks(&c);

        window[wn % WINDOW_LEN] = value;
        wn++;
        have = wn < WINDOW_LEN ? wn : WINDOW_LEN;
        window_stats(window, have, &mean, &var);

        snprintf(line, sizeof line,
                 "seq=%lu t=%ld temp=%.2f mean=%.2f var=%.4f median=%.2f",
                 seq, (long)time(NULL), value, mean, var, window_median(window, have));
        log_append(&c, line);

        crc = log_readback(&lines);
        state_save(&c, mean, var, crc, lines);

        if (c.iterations % 12 == 0)
            unlink(LOG_OLD_PATH);

        left = RUN_SECONDS - difftime(time(NULL), start);
        if (left > 0)
            sleep((unsigned)(left < LOOP_PAUSE_SEC ? left : LOOP_PAUSE_SEC));
    }

    state_save(&c, mean, var, crc, lines);
    return 0;
}
