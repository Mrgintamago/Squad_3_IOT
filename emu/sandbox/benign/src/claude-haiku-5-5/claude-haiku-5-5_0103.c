/* iot_telemetry.c - batched sensor telemetry, network probes, /tmp log maintenance */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    5
#define NET_TIMEOUT_SEC   2
#define BATCH_MAX         32
#define MSG_TOPIC_MAX     32
#define MSG_PAYLOAD_MAX   128
#define BATCH_BUF_MAX     8192
#define LOG_PATH          "/tmp/iot_readings.log"
#define LOG_ROTATE_PATH   "/tmp/iot_readings.log.1"
#define STATE_PATH        "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES  (64L * 1024L)
#define SEED              0x5fe432cf9929ULL

static const char *internal_telemetry_ip = "172.50.0.1";
static const char *internal_broker_ip    = "172.50.0.2";
static const char *internal_gateway_ip   = "192.168.1.1";
static const char *external_hosts[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};

typedef struct {
    char topic[MSG_TOPIC_MAX];
    char payload[MSG_PAYLOAD_MAX];
    double temp;
} mqtt_msg;

static mqtt_msg batch[BATCH_MAX];
static int batch_len = 0;
static uint64_t rng_state = SEED;
static time_t start_time;
static unsigned long state_seq = 0;
static unsigned long log_lines = 0;

/* Welford running statistics over all generated temperatures */
static unsigned long stat_n = 0;
static double stat_mean = 0.0;
static double stat_m2 = 0.0;

static uint64_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static int elapsed(void)
{
    return (int)(time(NULL) - start_time);
}

static uint32_t crc32_buf(const unsigned char *d, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        c ^= d[i];
        for (k = 0; k < 8; k++)
            c = (c & 1u) ? (c >> 1) ^ 0xEDB88320u : (c >> 1);
    }
    return ~c;
}

static void load_state(void)
{
    unsigned long seq = 0, n = 0;
    double mean = 0.0;
    FILE *f = fopen(STATE_PATH, "r");

    if (!f)
        return;
    if (fscanf(f, "%lu %lf %lu", &seq, &mean, &n) == 3) {
        state_seq = seq;
        stat_n = n;
        stat_mean = mean;
    }
    fclose(f);
}

static void save_state(void)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "%lu %.4f %lu\n", state_seq, stat_mean, stat_n);
    fclose(f);
}

static void enqueue_reading(void)
{
    mqtt_msg *m;
    double temp;
    unsigned hum;
    double delta;

    if (batch_len >= BATCH_MAX)
        return;

    m = &batch[batch_len++];
    temp = 18.0 + (double)(rng_next() % 1500u) / 100.0;
    hum = 30u + (unsigned)(rng_next() % 50u);
    m->temp = temp;

    snprintf(m->topic, sizeof m->topic, "sensors/room%u/env",
             (unsigned)(rng_next() % 4u));
    snprintf(m->payload, sizeof m->payload,
             "temp=%.2f hum=%u seq=%lu ts=%ld",
             temp, hum, state_seq++, (long)time(NULL));

    /* Welford update */
    stat_n++;
    delta = temp - stat_mean;
    stat_mean += delta / (double)stat_n;
    stat_m2 += delta * (temp - stat_mean);
}

static unsigned long read_back_lines(void)
{
    unsigned long lines = 0;
    int ch;
    FILE *f = fopen(LOG_PATH, "r");

    if (!f)
        return 0;
    while ((ch = fgetc(f)) != EOF)
        if (ch == '\n')
            lines++;
    fclose(f);
    return lines;
}

static void send_udp_telemetry(const char *ip, unsigned short port,
                               const char *data, size_t len)
{
    struct sockaddr_in sa;
    struct timeval tv;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, data, len, 0, (struct sockaddr *)&sa, sizeof sa);

    close(fd);
}

/* Non-blocking connect with a bounded wait; returns a blocking socket or -1 */
static int connect_with_timeout(const struct sockaddr *sa, socklen_t len, int sec)
{
    int fd, flags, rc, err;
    socklen_t el;
    fd_set wfds;
    struct timeval tv;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = sec;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }
        err = 0;
        el = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    tv.tv_sec = sec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

static int tcp_connect_to(const char *host, const char *port)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai && fd < 0; ai = ai->ai_next)
        fd = connect_with_timeout(ai->ai_addr, ai->ai_addrlen, NET_TIMEOUT_SEC);

    freeaddrinfo(res);
    return fd;
}

static int http_get(int fd, const char *host, const char *path,
                    char *resp, size_t rlen)
{
    char req[256];
    int n, got;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\n"
                 "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                 path, host);
    if (n < 0 || (size_t)n >= sizeof req)
        return -1;
    if (send(fd, req, (size_t)n, 0) != n)
        return -1;

    got = (int)recv(fd, resp, rlen - 1, 0);
    if (got <= 0)
        return -1;
    resp[got] = '\0';
    return got;
}

static void flush_batch(void)
{
    static char buf[BATCH_BUF_MAX];
    size_t off = 0;
    uint32_t crc;
    int i, n;
    FILE *f;

    if (batch_len == 0)
        return;

    for (i = 0; i < batch_len; i++) {
        n = snprintf(buf + off, sizeof buf - off, "%s|%s\n",
                     batch[i].topic, batch[i].payload);
        if (n < 0 || (size_t)n >= sizeof buf - off)
            break;
        off += (size_t)n;
    }

    crc = crc32_buf((const unsigned char *)buf, off);

    f = fopen(LOG_PATH, "a");
    if (f) {
        fwrite(buf, 1, off, f);
        fprintf(f, "#crc=%08lx\n", (unsigned long)crc);
        fclose(f);
    }

    send_udp_telemetry(internal_telemetry_ip, 5683, buf, off);
    batch_len = 0;
}

static void internal_traffic(void)
{
    char resp[256];
    int fd;

    /* UDP heartbeat to telemetry collector */
    send_udp_telemetry(internal_telemetry_ip, 5683, "hb", 2);

    /* TCP connection attempt to broker */
    fd = tcp_connect_to(internal_broker_ip, "1883");
    if (fd >= 0)
        close(fd);

    /* Simple HTTP status request to gateway */
    fd = tcp_connect_to(internal_gateway_ip, "80");
    if (fd >= 0) {
        http_get(fd, internal_gateway_ip, "/status", resp, sizeof resp);
        close(fd);
    }
}

static void external_traffic(void)
{
    char resp[512];
    size_t i;
    int fd;

    for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
        /* tcp_connect_to resolves the name, then connects to port 80 */
        fd = tcp_connect_to(external_hosts[i], "80");
        if (fd < 0)
            continue;
        http_get(fd, external_hosts[i], "/", resp, sizeof resp);
        close(fd);
    }
}

static void disk_maintenance(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_ROTATE_PATH);

    if (rng_next() % 3u == 0u)
        unlink(LOG_ROTATE_PATH);

    log_lines = read_back_lines();
}

static void cpu_work(void)
{
    unsigned char scratch[4096];
    size_t i;
    uint32_t crc;
    double variance = 0.0;

    for (i = 0; i < sizeof scratch; i++)
        scratch[i] = (unsigned char)(rng_next() & 0xFFu);

    crc = crc32_buf(scratch, sizeof scratch);

    if (stat_n > 1)
        variance = stat_m2 / (double)(stat_n - 1);

    (void)crc;
    (void)variance;
}

int main(void)
{
    unsigned long iter = 0;
    int remaining;

    start_time = time(NULL);
    load_state();

    while (elapsed() < RUN_SECONDS) {
        iter++;

        enqueue_reading();
        enqueue_reading();

        if (batch_len >= BATCH_MAX || iter % 3u == 0u)
            flush_batch();

        if (iter % 2u == 0u)
            internal_traffic();

        if (iter % 4u == 0u)
            external_traffic();

        disk_maintenance();
        cpu_work();
        save_state();

        remaining = RUN_SECONDS - elapsed();
        if (remaining <= 0)
            break;
        sleep(remaining < LOOP_SLEEP_SEC ? (unsigned)remaining : LOOP_SLEEP_SEC);
    }

    flush_batch();
    save_state();
    return 0;
}
