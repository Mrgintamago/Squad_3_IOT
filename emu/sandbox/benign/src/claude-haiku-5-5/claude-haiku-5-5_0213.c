/*
 * telemetry_agent.c - buffered telemetry agent for an OpenWrt gateway.
 *
 * Samples local sensor values, batches MQTT-style messages and sends them
 * to the collector over UDP. Also runs periodic connectivity checks and
 * keeps a rotated local log and a state file under /tmp.
 *
 * Build (OpenWrt SDK): $(TARGET_CC) -std=c99 -Os -Wall -o telemetry_agent telemetry_agent.c
 */

#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <signal.h>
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

#define RUN_SECONDS        120
#define ITER_SLEEP_SEC     5
#define IO_TIMEOUT_SEC     2
#define BATCH_MAX          8
#define MSG_MAX            160
#define SENSOR_SAMPLES     32
#define LOG_PATH           "/tmp/telemetry_log.txt"
#define LOG_OLD_PATH       "/tmp/telemetry_log.1.txt"
#define STATE_PATH         "/tmp/telemetry_state.bin"
#define LOG_ROTATE_BYTES   4096
#define STATE_MAGIC        0x54454c45u
#define SEED               0xeb15c8dadc46ULL

#define COLLECTOR_IP_1     "172.50.0.1"
#define COLLECTOR_IP_2     "172.50.0.2"
#define GATEWAY_IP         "192.168.1.1"
#define UDP_TELEMETRY_PORT 9100
#define MQTT_PORT          8883

static const char *external_hosts[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    uint32_t magic;
    uint32_t iteration;
    uint32_t crc;
    uint32_t rotations;
    uint64_t messages_sent;
} agent_state_t;

/* ---------- state ---------- */

static uint64_t rng_state = SEED;
static uint32_t crc_acc = 0;
static uint32_t rotations = 0;
static uint64_t messages_sent = 0;

static char batch[BATCH_MAX][MSG_MAX];
static int batch_count = 0;

/* ---------- small helpers ---------- */

static uint64_t rng_next(void)
{
    rng_state ^= rng_state >> 12;
    rng_state ^= rng_state << 25;
    rng_state ^= rng_state >> 27;
    return rng_state * 2685821657736338717ULL;
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 11) * (1.0 / 9007199254740992.0);
}

static double now_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void sleep_sec(double s)
{
    struct timespec ts;

    if (s <= 0.0)
        return;
    ts.tv_sec = (time_t)s;
    ts.tv_nsec = (long)((s - (double)ts.tv_sec) * 1e9);
    nanosleep(&ts, NULL);
}

static uint32_t crc32_update(uint32_t crc, const void *data, size_t len)
{
    const unsigned char *p = (const unsigned char *)data;
    int k;

    crc = ~crc;
    while (len--) {
        crc ^= *p++;
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

/* ---------- sensor simulation and statistics ---------- */

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a;
    double y = *(const double *)b;
    return (x > y) - (x < y);
}

static void sensor_stats(double *mean, double *var, double *median)
{
    double v[SENSOR_SAMPLES];
    double sorted[SENSOR_SAMPLES];
    double sum = 0.0, sq = 0.0;
    int i;

    for (i = 0; i < SENSOR_SAMPLES; i++) {
        v[i] = 20.0 + 15.0 * rng_unit();   /* synthetic temperature */
        sum += v[i];
    }
    *mean = sum / SENSOR_SAMPLES;

    for (i = 0; i < SENSOR_SAMPLES; i++) {
        double d = v[i] - *mean;
        sq += d * d;
    }
    *var = sq / SENSOR_SAMPLES;

    memcpy(sorted, v, sizeof sorted);
    qsort(sorted, SENSOR_SAMPLES, sizeof sorted[0], cmp_double);
    *median = (sorted[SENSOR_SAMPLES / 2 - 1] + sorted[SENSOR_SAMPLES / 2]) / 2.0;
}

/* ---------- batching and local files ---------- */

static void batch_add(const char *msg)
{
    if (batch_count < BATCH_MAX) {
        snprintf(batch[batch_count], MSG_MAX, "%s", msg);
        batch_count++;
    }
}

static void append_log(const char *buf, size_t len)
{
    FILE *f = fopen(LOG_PATH, "a");

    if (!f)
        return;
    fwrite(buf, 1, len, f);
    fclose(f);
}

static void rotate_log_if_needed(void)
{
    FILE *f = fopen(LOG_PATH, "rb");
    long size;

    if (!f)
        return;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fclose(f);

    if (size < LOG_ROTATE_BYTES)
        return;

    remove(LOG_OLD_PATH);
    if (rename(LOG_PATH, LOG_OLD_PATH) == 0)
        rotations++;
}

/* Read the log back and return a checksum of its contents. */
static uint32_t verify_log(void)
{
    FILE *f = fopen(LOG_PATH, "rb");
    char buf[512];
    uint32_t crc = 0;
    size_t n;

    if (!f)
        return 0;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        crc = crc32_update(crc, buf, n);
    fclose(f);
    return crc;
}

static void save_state(uint32_t iter)
{
    agent_state_t st;
    FILE *f = fopen(STATE_PATH, "wb");

    if (!f)
        return;
    memset(&st, 0, sizeof st);
    st.magic = STATE_MAGIC;
    st.iteration = iter;
    st.crc = crc_acc;
    st.rotations = rotations;
    st.messages_sent = messages_sent;
    fwrite(&st, sizeof st, 1, f);
    fclose(f);
}

static uint32_t load_state(void)
{
    agent_state_t st;
    FILE *f = fopen(STATE_PATH, "rb");
    size_t n;

    if (!f)
        return 0;
    n = fread(&st, sizeof st, 1, f);
    fclose(f);

    if (n != 1 || st.magic != STATE_MAGIC)
        return 0;

    crc_acc = st.crc;
    rotations = st.rotations;
    messages_sent = st.messages_sent;
    return st.iteration;
}

static void file_round(uint32_t iter)
{
    uint32_t readback;

    rotate_log_if_needed();

    if (iter % 10 == 0) {
        readback = verify_log();
        crc_acc = crc32_update(crc_acc, &readback, sizeof readback);
        remove(LOG_OLD_PATH);   /* drop the previous rotated copy */
    }
}

/* ---------- networking (all failures are silent) ---------- */

static void set_io_timeout(int fd)
{
    struct timeval tv;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Non-blocking connect with a bounded wait. Returns a blocking fd or -1. */
static int connect_with_timeout(const struct sockaddr *sa, socklen_t len)
{
    int fd, flags, rc, err = 0;
    socklen_t el = sizeof err;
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
        tv.tv_sec = IO_TIMEOUT_SEC;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

static int udp_send_to(const char *ip, unsigned short port, const void *buf, size_t len)
{
    struct sockaddr_in sin;
    ssize_t n;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    set_io_timeout(fd);

    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sin.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    n = sendto(fd, buf, len, 0, (struct sockaddr *)&sin, sizeof sin);
    close(fd);
    return (n == (ssize_t)len) ? 0 : -1;
}

static void tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sin;
    int fd;

    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sin.sin_addr) != 1)
        return;

    fd = connect_with_timeout((struct sockaddr *)&sin, sizeof sin);
    if (fd >= 0)
        close(fd);
}

static int resolve_ipv4(const char *name, struct in_addr *out)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(name, NULL, &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;

    *out = ((struct sockaddr_in *)res->ai_addr)->sin_addr;
    freeaddrinfo(res);
    return 0;
}

/* Returns the HTTP status code, or -1 on any failure. */
static int http_get(const struct in_addr *addr, const char *host, const char *path)
{
    struct sockaddr_in sin;
    char req[320];
    char resp[256];
    unsigned int code = 0;
    int n, fd, status = -1;
    ssize_t got;

    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = htons(80);
    sin.sin_addr = *addr;

    fd = connect_with_timeout((struct sockaddr *)&sin, sizeof sin);
    if (fd < 0)
        return -1;
    set_io_timeout(fd);

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.1\r\nHost: %s\r\n"
                 "User-Agent: telemetry-agent/1.0\r\nConnection: close\r\n\r\n",
                 path, host);

    if (n > 0 && n < (int)sizeof req && send(fd, req, (size_t)n, 0) == n) {
        got = recv(fd, resp, sizeof resp - 1, 0);
        if (got > 0) {
            resp[got] = '\0';
            if (sscanf(resp, "HTTP/%*s %u", &code) == 1)
                status = (int)code;
        }
    }

    close(fd);
    return status;
}

static void http_get_ip(const char *ip, const char *path)
{
    struct in_addr a;

    if (inet_pton(AF_INET, ip, &a) == 1)
        http_get(&a, ip, path);
}

static void network_round(uint32_t iter)
{
    char hb[96];
    const char *host;
    struct in_addr a;

    /* Internal: heartbeat datagram to the second collector. */
    snprintf(hb, sizeof hb, "{\"topic\":\"dev/gw01/hb\",\"seq\":%u}", (unsigned int)iter);
    udp_send_to(COLLECTOR_IP_2, UDP_TELEMETRY_PORT, hb, strlen(hb));

    /* Internal: TCP connection attempt to the broker port. */
    tcp_probe(COLLECTOR_IP_1, MQTT_PORT);

    /* Internal: simple HTTP status requests. */
    http_get_ip(GATEWAY_IP, "/cgi-bin/status");
    http_get_ip(COLLECTOR_IP_2, "/health");

    /* External: one host per round (round-robin), DNS lookup then GET. */
    host = external_hosts[iter % N_EXTERNAL];
    if (resolve_ipv4(host, &a) == 0)
        http_get(&a, host, "/");
}

/* ---------- main loop ---------- */

static void flush_batch(void)
{
    char pkt[BATCH_MAX * MSG_MAX];
    size_t off = 0, l;
    int i;

    if (batch_count == 0)
        return;

    for (i = 0; i < batch_count; i++) {
        l = strlen(batch[i]);
        memcpy(pkt + off, batch[i], l);
        off += l;
        pkt[off++] = '\n';
    }

    crc_acc = crc32_update(crc_acc, pkt, off);

    if (udp_send_to(COLLECTOR_IP_1, UDP_TELEMETRY_PORT, pkt, off) == 0)
        messages_sent += (uint64_t)batch_count;

    append_log(pkt, off);
    batch_count = 0;
}

int main(void)
{
    double start = now_sec();
    uint32_t iter;

    signal(SIGPIPE, SIG_IGN);

    iter = load_state();
    rng_state ^= (uint64_t)time(NULL);
    if (rng_state == 0)
        rng_state = SEED;

    for (;;) {
        double mean, var, median, remaining;
        char msg[MSG_MAX];

        if (now_sec() - start >= RUN_SECONDS)
            break;

        iter++;

        /* 1. Sample sensors and compute statistics. */
        sensor_stats(&mean, &var, &median);
        snprintf(msg, sizeof msg,
                 "{\"topic\":\"dev/gw01/env\",\"seq\":%u,"
                 "\"mean\":%.2f,\"var\":%.3f,\"median\":%.2f}",
                 (unsigned int)iter, mean, var, median);
        batch_add(msg);

        /* 2. Extra CPU work: checksum over the message. */
        crc_acc = crc32_update(crc_acc, msg, strlen(msg));

        /* 3. Flush when the batch is full or every third iteration. */
        if (batch_count >= BATCH_MAX || iter % 3 == 0)
            flush_batch();

        /* 4. Network activity. */
        network_round(iter);

        /* 5. Local files: rotate, read back, clean up. */
        file_round(iter);

        save_state(iter);

        remaining = RUN_SECONDS - (now_sec() - start);
        if (remaining <= 0.0)
            break;
        sleep_sec(remaining < ITER_SLEEP_SEC ? remaining : ITER_SLEEP_SEC);
    }

    flush_batch();
    save_state(iter);
    return 0;
}
