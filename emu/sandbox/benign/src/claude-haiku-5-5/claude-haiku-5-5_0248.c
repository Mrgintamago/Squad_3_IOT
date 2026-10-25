/*
 * iot_node_agent.c - heartbeat, telemetry and housekeeping agent for an OpenWrt IoT node.
 * Build: gcc -std=c99 -Wall -Wextra -o iot_node_agent iot_node_agent.c
 */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS         120
#define LOOP_PERIOD_SEC     5
#define IO_TIMEOUT_MS       800
#define CONNECT_TIMEOUT_MS  1000
#define MAX_MISSED_BEATS    3
#define SAMPLE_COUNT        32
#define HTTP_BUF            512
#define LOG_ROTATE_BYTES    (16 * 1024)

#define LOG_PATH    "/tmp/iot_node_telemetry.log"
#define LOG_OLD     "/tmp/iot_node_telemetry.log.1"
#define STATE_PATH  "/tmp/iot_node_state.dat"

#define CONTROLLER_IP    "172.50.0.1"
#define CONTROLLER_PORT  5683
#define HB_PEER_IP       "172.50.0.2"
#define HB_PEER_PORT     5684
#define GATEWAY_IP       "192.168.1.1"

/* Variation seed for reproducible per-device sensor patterns. */
static const uint64_t DEVICE_SEED = 0x5049bee91341ULL;

static const char *EXTERNAL_HOSTS[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define N_EXTERNAL (sizeof(EXTERNAL_HOSTS) / sizeof(EXTERNAL_HOSTS[0]))

struct node_state {
    unsigned int  seq;
    unsigned int  missed;
    unsigned int  iterations;
    unsigned long samples_sent;
};

struct stats {
    double mean;
    double variance;
    double min;
    double max;
};

/* ---------- logging and state on /tmp ---------- */

static void log_line(const char *fmt, ...)
{
    FILE *f;
    va_list ap;
    time_t t = time(NULL);

    f = fopen(LOG_PATH, "a");
    if (f == NULL)
        return;
    fprintf(f, "[%ld] ", (long)t);
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static int count_lines(const char *path)
{
    FILE *f;
    int c;
    int lines = 0;

    f = fopen(path, "r");
    if (f == NULL)
        return -1;
    while ((c = fgetc(f)) != EOF) {
        if (c == '\n')
            lines++;
    }
    fclose(f);
    return lines;
}

static void save_state(const struct node_state *st)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (f == NULL)
        return;
    fprintf(f, "seq=%u missed=%u iter=%u samples=%lu\n",
            st->seq, st->missed, st->iterations, st->samples_sent);
    fclose(f);
}

static void load_state(struct node_state *st)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned long samples = 0;

    if (f == NULL)
        return;
    if (fscanf(f, "seq=%u missed=%u iter=%u samples=%lu",
               &st->seq, &st->missed, &st->iterations, &samples) == 4) {
        st->samples_sent = samples;
    }
    fclose(f);
}

static void disk_maintenance(unsigned int iter)
{
    struct stat sb;

    if (stat(LOG_PATH, &sb) == 0 && sb.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_OLD);
        rename(LOG_PATH, LOG_OLD);
        log_line("rotated telemetry log");
    }
    if (iter % 6 == 0)
        remove(LOG_OLD);
    if (iter % 4 == 0)
        log_line("readback lines=%d", count_lines(LOG_PATH));
}

/* ---------- CPU helpers: checksum, statistics, parsing ---------- */

static uint32_t crc32_bytes(const unsigned char *p, size_t n)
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

static void read_sensors(double *buf, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        double base = 21.5 + 0.3 * (double)(i % 7);
        double noise = ((double)rand() / RAND_MAX - 0.5) * 2.0;
        buf[i] = base + noise;
    }
}

static void compute_stats(const double *v, size_t n, struct stats *out)
{
    double sum = 0.0, sq = 0.0;
    size_t i;

    out->min = v[0];
    out->max = v[0];
    for (i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < out->min)
            out->min = v[i];
        if (v[i] > out->max)
            out->max = v[i];
    }
    out->mean = sum / (double)n;
    for (i = 0; i < n; i++) {
        double d = v[i] - out->mean;
        sq += d * d;
    }
    out->variance = sq / (double)n;
}

static int parse_status(const char *buf, size_t n)
{
    const char *sp;
    char code[4];

    if (n < 12 || strncmp(buf, "HTTP/", 5) != 0)
        return -1;
    sp = memchr(buf, ' ', n);
    if (sp == NULL || (size_t)(sp - buf) + 4 > n)
        return -1;
    memcpy(code, sp + 1, 3);
    code[3] = '\0';
    return atoi(code);
}

/* ---------- networking with bounded timeouts ---------- */

static void make_addr(struct sockaddr_in *sa, const char *ip, uint16_t port)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    inet_pton(AF_INET, ip, &sa->sin_addr);
}

static int udp_socket_timeout(void)
{
    struct timeval tv;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return -1;
    tv.tv_sec = IO_TIMEOUT_MS / 1000;
    tv.tv_usec = (IO_TIMEOUT_MS % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    return fd;
}

static int connect_timeout(int family, const struct sockaddr *sa,
                           socklen_t len, int ms)
{
    int fd, flags, err = 0;
    socklen_t elen = sizeof err;
    struct pollfd pfd;
    struct timeval tv;

    fd = socket(family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, sa, len) < 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;
        if (poll(&pfd, 1, ms) <= 0) {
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
    tv.tv_sec = IO_TIMEOUT_MS / 1000;
    tv.tv_usec = (IO_TIMEOUT_MS % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

static int tcp_connect(const char *host, const char *port)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;
    for (ai = res; ai != NULL && fd < 0; ai = ai->ai_next)
        fd = connect_timeout(ai->ai_family, ai->ai_addr, ai->ai_addrlen,
                             CONNECT_TIMEOUT_MS);
    freeaddrinfo(res);
    return fd;
}

static int http_get(const char *host, const char *path, uint32_t *crc_out)
{
    char req[320];
    char buf[HTTP_BUF + 1];
    int fd, req_len, status = -1;
    ssize_t r;
    size_t total = 0;

    if (crc_out != NULL)
        *crc_out = 0;

    fd = tcp_connect(host, "80");
    if (fd < 0)
        return -1;

    req_len = snprintf(req, sizeof req,
                       "GET %s HTTP/1.0\r\nHost: %s\r\n"
                       "User-Agent: iot-node/1.2\r\nConnection: close\r\n\r\n",
                       path, host);
    if (req_len <= 0 || req_len >= (int)sizeof req) {
        close(fd);
        return -1;
    }
    if (send(fd, req, (size_t)req_len, 0) != req_len) {
        close(fd);
        return -1;
    }

    while (total < HTTP_BUF) {
        r = recv(fd, buf + total, HTTP_BUF - total, 0);
        if (r <= 0)
            break;
        total += (size_t)r;
    }
    close(fd);
    buf[total] = '\0';

    if (total > 0)
        status = parse_status(buf, total);
    if (crc_out != NULL)
        *crc_out = crc32_bytes((const unsigned char *)buf, total);
    return status;
}

/* ---------- agent steps ---------- */

static int send_heartbeat(struct node_state *st, long now)
{
    struct sockaddr_in dst;
    char msg[96], reply[64], tag[24];
    int fd, ok = 0;
    ssize_t n;

    fd = udp_socket_timeout();
    if (fd < 0)
        return 0;

    make_addr(&dst, HB_PEER_IP, HB_PEER_PORT);
    st->seq++;
    snprintf(msg, sizeof msg, "HB seq=%u ts=%ld", st->seq, now);
    snprintf(tag, sizeof tag, "seq=%u", st->seq);

    sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&dst, sizeof dst);
    n = recvfrom(fd, reply, sizeof reply - 1, 0, NULL, NULL);
    if (n > 0) {
        reply[n] = '\0';
        if (strncmp(reply, "ACK", 3) == 0 && strstr(reply, tag) != NULL)
            ok = 1;
    }
    close(fd);
    return ok;
}

static void heartbeat_step(struct node_state *st, time_t now)
{
    if (send_heartbeat(st, (long)now)) {
        st->missed = 0;
        log_line("hb seq=%u ack", st->seq);
    } else {
        st->missed++;
        log_line("hb seq=%u no reply missed=%u", st->seq, st->missed);
    }
}

static void telemetry_step(struct node_state *st)
{
    double vals[SAMPLE_COUNT];
    struct stats s;
    struct sockaddr_in dst;
    char body[256], pkt[320];
    uint32_t crc;
    int n, fd;

    read_sensors(vals, SAMPLE_COUNT);
    compute_stats(vals, SAMPLE_COUNT, &s);

    n = snprintf(body, sizeof body,
                 "T seq=%u mean=%.3f var=%.4f min=%.2f max=%.2f",
                 st->seq, s.mean, s.variance, s.min, s.max);
    if (n <= 0 || n >= (int)sizeof body)
        return;

    crc = crc32_bytes((const unsigned char *)body, (size_t)n);
    snprintf(pkt, sizeof pkt, "%s crc=%08lx", body, (unsigned long)crc);

    fd = udp_socket_timeout();
    if (fd < 0)
        return;
    make_addr(&dst, CONTROLLER_IP, CONTROLLER_PORT);
    sendto(fd, pkt, strlen(pkt), 0, (struct sockaddr *)&dst, sizeof dst);
    close(fd);

    st->samples_sent += SAMPLE_COUNT;
    log_line("telemetry %s", pkt);
}

static void internal_net_step(void)
{
    int fd, code;
    uint32_t crc;

    fd = tcp_connect(HB_PEER_IP, "8080");
    if (fd >= 0) {
        close(fd);
        log_line("tcp %s:8080 open", HB_PEER_IP);
    } else {
        log_line("tcp %s:8080 unreachable", HB_PEER_IP);
    }

    fd = tcp_connect(GATEWAY_IP, "80");
    if (fd >= 0) {
        close(fd);
        log_line("tcp %s:80 open", GATEWAY_IP);
    } else {
        log_line("tcp %s:80 unreachable", GATEWAY_IP);
    }

    code = http_get(HB_PEER_IP, "/status", &crc);
    log_line("http %s /status code=%d crc=%08lx",
             HB_PEER_IP, code, (unsigned long)crc);

    code = http_get(GATEWAY_IP, "/", &crc);
    log_line("http %s / code=%d crc=%08lx",
             GATEWAY_IP, code, (unsigned long)crc);
}

static void external_net_step(void)
{
    size_t i;
    uint32_t crc;
    int code;

    for (i = 0; i < N_EXTERNAL; i++) {
        code = http_get(EXTERNAL_HOSTS[i], "/", &crc);
        log_line("ext host=%s code=%d crc=%08lx",
                 EXTERNAL_HOSTS[i], code, (unsigned long)crc);
    }
}

/* ---------- main loop ---------- */

int main(void)
{
    struct node_state st;
    time_t start, now;
    long elapsed;
    unsigned int iter = 0;

    srand((unsigned int)(DEVICE_SEED ^ (DEVICE_SEED >> 32)));
    memset(&st, 0, sizeof st);
    load_state(&st);

    start = time(NULL);
    log_line("boot: node agent started, prior seq=%u", st.seq);

    for (;;) {
        long sleep_for;

        now = time(NULL);
        elapsed = (long)(now - start);
        if (elapsed >= RUN_SECONDS)
            break;

        iter++;
        st.iterations = iter;

        heartbeat_step(&st, now);
        telemetry_step(&st);
        internal_net_step();
        external_net_step();
        disk_maintenance(iter);
        save_state(&st);

        now = time(NULL);
        elapsed = (long)(now - start);
        if (elapsed >= RUN_SECONDS)
            break;

        sleep_for = LOOP_PERIOD_SEC + (st.missed >= MAX_MISSED_BEATS ? 2 : 0);
        if (sleep_for > RUN_SECONDS - elapsed)
            sleep_for = RUN_SECONDS - elapsed;
        if (sleep_for > 0)
            sleep((unsigned int)sleep_for);
    }

    log_line("shutdown after %u iterations", iter);
    save_state(&st);
    return 0;
}
