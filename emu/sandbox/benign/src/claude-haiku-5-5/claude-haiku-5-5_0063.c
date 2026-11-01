/* telemetry_agent.c - batching telemetry agent for an OpenWrt-class device */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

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

#define RUN_SECONDS      120
#define LOOP_SLEEP_SEC   2
#define BATCH_MAX        16
#define MSG_MAX          200
#define WINDOW_LEN       32
#define NET_TIMEOUT_SEC  2
#define FLUSH_EVERY      4
#define EXTERNAL_EVERY   6
#define ROTATE_BYTES     4096
#define UDP_PORT         8125
#define TCP_PORT         1883
#define WORK_DIR         "/tmp/telemetry_agent"
#define LOG_PATH         WORK_DIR "/readings.log"
#define LOG_OLD_PATH     WORK_DIR "/readings.log.old"
#define STATE_PATH       WORK_DIR "/state.dat"
#define SEED             0xf6197824903cULL

static const char *internal_udp_host = "172.50.0.1";
static const char *internal_tcp_host = "172.50.0.2";
static const char *gateway_host      = "192.168.1.1";
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define EXTERNAL_COUNT (sizeof(external_hosts) / sizeof(external_hosts[0]))

typedef struct {
    char text[MSG_MAX];
} message_t;

static message_t batch[BATCH_MAX];
static size_t batch_len = 0;
static unsigned long msgs_sent = 0;

static double window[WINDOW_LEN];
static size_t window_fill = 0;
static size_t window_pos = 0;

/* ---------- small helpers ---------- */

static void make_addr(struct sockaddr_in *sa, const char *ip, unsigned short port)
{
    memset(sa, 0, sizeof(*sa));
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    inet_pton(AF_INET, ip, &sa->sin_addr);
}

static int send_all(int fd, const char *buf, size_t len)
{
    size_t off = 0;
    while (off < len) {
        ssize_t n = send(fd, buf + off, len - off, MSG_NOSIGNAL);
        if (n <= 0) return -1;
        off += (size_t)n;
    }
    return 0;
}

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

/* Non-blocking connect bounded by timeout_sec; returns connected fd or -1. */
static int connect_with_timeout(const struct sockaddr_in *sa, int timeout_sec)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, (const struct sockaddr *)sa, sizeof(*sa));
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval wait = { timeout_sec, 0 };
        rc = select(fd + 1, NULL, &wfds, NULL, &wait);
        if (rc <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t len = sizeof(err);
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    /* Back to blocking mode, but with bounded send/receive waits. */
    fcntl(fd, F_SETFL, flags);
    struct timeval tv = { timeout_sec, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    return fd;
}

/* ---------- network ---------- */

static void send_udp(const char *ip, unsigned short port, const char *buf, size_t len)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;
    struct sockaddr_in sa;
    make_addr(&sa, ip, port);
    sendto(fd, buf, len, 0, (struct sockaddr *)&sa, sizeof(sa));
    close(fd);
}

static void send_tcp(const char *ip, unsigned short port, const char *buf, size_t len)
{
    struct sockaddr_in sa;
    make_addr(&sa, ip, port);
    int fd = connect_with_timeout(&sa, NET_TIMEOUT_SEC);
    if (fd < 0) return;
    send_all(fd, buf, len);
    close(fd);
}

static size_t http_get(const struct sockaddr_in *sa, const char *host, const char *path)
{
    int fd = connect_with_timeout(sa, NET_TIMEOUT_SEC);
    if (fd < 0) return 0;

    char req[384];
    int n = snprintf(req, sizeof(req),
                     "GET %s HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: telemetry-agent/1.0\r\nConnection: close\r\n\r\n",
                     path, host);

    size_t got = 0;
    if (n > 0 && send_all(fd, req, (size_t)n) == 0) {
        char resp[512];
        ssize_t r;
        while (got < 4096 && (r = recv(fd, resp, sizeof(resp), 0)) > 0)
            got += (size_t)r;
    }
    close(fd);
    return got;
}

static int resolve_ipv4(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return -1;
    memcpy(out, res->ai_addr, sizeof(*out));
    freeaddrinfo(res);
    return 0;
}

static void external_checks(time_t deadline)
{
    for (size_t i = 0; i < EXTERNAL_COUNT; i++) {
        if (time(NULL) >= deadline) break;

        struct sockaddr_in sa;
        if (resolve_ipv4(external_hosts[i], &sa) != 0) continue;
        http_get(&sa, external_hosts[i], "/");
    }
}

static void send_heartbeat(unsigned long iter)
{
    char hb[96];
    int n = snprintf(hb, sizeof(hb), "HB iter=%lu msgs=%lu", iter, msgs_sent);
    if (n > 0) send_udp(internal_udp_host, UDP_PORT, hb, (size_t)n);
}

/* ---------- batching ---------- */

static void enqueue(const char *text)
{
    if (batch_len >= BATCH_MAX) return;
    snprintf(batch[batch_len].text, MSG_MAX, "%s", text);
    batch_len++;
}

static void flush_batch(void)
{
    if (batch_len == 0) return;

    char body[BATCH_MAX * MSG_MAX];
    size_t body_len = 0;
    for (size_t i = 0; i < batch_len; i++) {
        int n = snprintf(body + body_len, sizeof(body) - body_len, "%s\n", batch[i].text);
        if (n < 0 || (size_t)n >= sizeof(body) - body_len) break;
        body_len += (size_t)n;
    }

    char packet[sizeof(body) + 64];
    int plen = snprintf(packet, sizeof(packet), "BATCH n=%zu crc=%08lx\n%.*s",
                        batch_len,
                        (unsigned long)crc32_buf((const unsigned char *)body, body_len),
                        (int)body_len, body);
    if (plen > 0) {
        send_udp(internal_udp_host, UDP_PORT, packet, (size_t)plen);
        send_tcp(internal_tcp_host, TCP_PORT, packet, (size_t)plen);

        struct sockaddr_in gw;
        char path[64];
        make_addr(&gw, gateway_host, 80);
        snprintf(path, sizeof(path), "/api/telemetry?batch=%lu", msgs_sent);
        http_get(&gw, gateway_host, path);
    }

    msgs_sent += batch_len;
    batch_len = 0;
}

/* ---------- sensing and CPU work ---------- */

static void push_window(double v)
{
    window[window_pos] = v;
    window_pos = (window_pos + 1) % WINDOW_LEN;
    if (window_fill < WINDOW_LEN) window_fill++;
}

static void window_stats(double *mean, double *variance)
{
    double sum = 0.0, sq = 0.0;
    for (size_t i = 0; i < window_fill; i++) sum += window[i];
    *mean = window_fill ? sum / (double)window_fill : 0.0;

    for (size_t i = 0; i < window_fill; i++) {
        double d = window[i] - *mean;
        sq += d * d;
    }
    *variance = window_fill > 1 ? sq / (double)(window_fill - 1) : 0.0;
}

static int parse_reading(const char *line, double *temp)
{
    unsigned long ts;
    double hum;
    if (sscanf(line, "%lu temp=%lf hum=%lf", &ts, temp, &hum) != 3)
        return -1;
    return 0;
}

static void sample_sensors(time_t now)
{
    double temp = 18.0 + (double)(rand() % 1500) / 100.0;
    double hum  = 30.0 + (double)(rand() % 4000) / 100.0;

    char line[MSG_MAX];
    snprintf(line, sizeof(line), "%lu temp=%.2f hum=%.2f", (unsigned long)now, temp, hum);

    double parsed = 0.0;
    if (parse_reading(line, &parsed) == 0) {
        push_window(parsed);
    }

    char msg[MSG_MAX];
    snprintf(msg, sizeof(msg), "sensors/env %s", line);
    enqueue(msg);
}

static void cpu_report(void)
{
    double mean, variance;
    window_stats(&mean, &variance);

    char msg[MSG_MAX];
    snprintf(msg, sizeof(msg), "stats/env mean=%.3f var=%.3f n=%zu", mean, variance, window_fill);
    enqueue(msg);
}

/* ---------- files in /tmp ---------- */

static void ensure_dir(void)
{
    /* EEXIST is expected on every run after the first. */
    mkdir(WORK_DIR, 0755);
}

static void append_line(const char *path, const char *line)
{
    FILE *f = fopen(path, "a");
    if (!f) return;
    fprintf(f, "%s\n", line);
    fclose(f);
}

static long count_lines(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return 0;

    char buf[MSG_MAX];
    long n = 0;
    while (fgets(buf, sizeof(buf), f)) n++;
    fclose(f);
    return n;
}

static void rotate_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) != 0 || st.st_size < ROTATE_BYTES) return;
    rename(LOG_PATH, LOG_OLD_PATH);
}

static void read_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    if (!f) return;

    unsigned long m = 0;
    if (fscanf(f, "iter=%*lu msgs=%lu", &m) == 1)
        msgs_sent = m;
    fclose(f);
}

static void write_state(unsigned long iter, long lines)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) return;
    fprintf(f, "iter=%lu msgs=%lu lines=%ld\n", iter, msgs_sent, lines);
    fclose(f);
}

/* ---------- main loop ---------- */

int main(void)
{
    const time_t start = time(NULL);
    unsigned long iteration = 0;

    srand((unsigned int)(SEED ^ (SEED >> 32)));
    ensure_dir();
    read_state();

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        iteration++;
        time_t now = time(NULL);

        sample_sensors(now);

        if (iteration % 3 == 0)
            cpu_report();

        if (iteration % 2 == 0)
            send_heartbeat(iteration);

        if (batch_len >= BATCH_MAX || iteration % FLUSH_EVERY == 0)
            flush_batch();

        if (iteration % EXTERNAL_EVERY == 0 &&
            difftime(start + RUN_SECONDS, time(NULL)) > 30.0) {
            external_checks(start + RUN_SECONDS - 10);
        }

        rotate_if_needed();
        long lines = count_lines(LOG_PATH);
        if (iteration % 10 == 0)
            remove(LOG_OLD_PATH);

        write_state(iteration, lines);
        sleep(LOOP_SLEEP_SEC);
    }

    flush_batch();
    write_state(iteration, count_lines(LOG_PATH));
    return 0;
}
