/*
 * owrt_telemetry.c - sensor telemetry batcher for an OpenWrt edge node.
 *
 * Builds MQTT-style PUBLISH frames from simulated sensor readings, sends them
 * in batches, keeps a rotating local log under /tmp, and performs periodic
 * connectivity checks. Runs for about RUN_SECONDS and exits with status 0.
 */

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
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS        120
#define LOOP_SLEEP_SEC     3
#define NET_TIMEOUT_SEC    2
#define MAX_BATCH          8
#define MSG_MAX            160
#define HISTORY_LEN        16
#define LOG_ROTATE_BYTES   4096

#define LOG_PATH           "/tmp/telemetry_readings.log"
#define LOG_ROT_PATH       "/tmp/telemetry_readings.log.1"
#define STATE_PATH         "/tmp/telemetry_state.txt"

#define DEVICE_ID          "owrt-node-01"
#define TELEMETRY_PORT     9001
#define MQTT_PORT          1883

static const char *INTERNAL_UDP_HOST = "172.50.0.1";
static const char *INTERNAL_TCP_HOST = "172.50.0.2";
static const char *INTERNAL_HTTP_HOST = "192.168.1.1";

static const char *EXTERNAL_HOSTS[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define EXTERNAL_COUNT (sizeof(EXTERNAL_HOSTS) / sizeof(EXTERNAL_HOSTS[0]))

/* ---------- CPU helpers ---------- */

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            if (crc & 1u)
                crc = (crc >> 1) ^ 0xEDB88320u;
            else
                crc >>= 1;
        }
    }
    return ~crc;
}

typedef struct {
    double values[HISTORY_LEN];
    int    count;
    int    next;
} History;

static void history_push(History *h, double v)
{
    h->values[h->next] = v;
    h->next = (h->next + 1) % HISTORY_LEN;
    if (h->count < HISTORY_LEN)
        h->count++;
}

static void history_stats(const History *h, double *mean, double *variance)
{
    double sum = 0.0, sq = 0.0;
    if (h->count == 0) {
        *mean = 0.0;
        *variance = 0.0;
        return;
    }
    for (int i = 0; i < h->count; i++)
        sum += h->values[i];
    *mean = sum / h->count;
    for (int i = 0; i < h->count; i++) {
        double d = h->values[i] - *mean;
        sq += d * d;
    }
    *variance = sq / h->count;
}

static double sample_reading(void)
{
    /* Simulated temperature sensor: base value plus small noise. */
    double noise = ((double)rand() / (double)RAND_MAX) - 0.5;
    return 21.5 + 2.0 * noise;
}

/* ---------- MQTT-style framing ---------- */

/* Builds a minimal MQTT PUBLISH packet (QoS 0). Returns total length or 0. */
static size_t build_publish(unsigned char *out, size_t outcap,
                            const char *topic, const char *payload)
{
    size_t tlen = strlen(topic);
    size_t plen = strlen(payload);
    size_t rem  = 2 + tlen + plen;

    if (rem > 127 || (2 + rem) > outcap)
        return 0;

    out[0] = 0x30;                          /* PUBLISH, QoS 0 */
    out[1] = (unsigned char)rem;            /* remaining length (single byte) */
    out[2] = (unsigned char)(tlen >> 8);
    out[3] = (unsigned char)(tlen & 0xFF);
    memcpy(out + 4, topic, tlen);
    memcpy(out + 4 + tlen, payload, plen);
    return 2 + rem;
}

/* ---------- Socket helpers ---------- */

static int make_inet_addr(struct sockaddr_in *sa, const char *ip, unsigned short port)
{
    memset(sa, 0, sizeof(*sa));
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return (inet_pton(AF_INET, ip, &sa->sin_addr) == 1) ? 0 : -1;
}

static void set_io_timeout(int fd, int seconds)
{
    struct timeval tv;
    tv.tv_sec = seconds;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

/* Non-blocking connect bounded by timeout_sec. Returns 0 on success. */
static int connect_with_timeout(int fd, const struct sockaddr *sa,
                                socklen_t len, int timeout_sec)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    int rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        fcntl(fd, F_SETFL, flags);
        return -1;
    }

    if (rc < 0) {
        fd_set wfds;
        struct timeval tv;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }

        int err = 0;
        socklen_t elen = sizeof(err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0) {
            fcntl(fd, F_SETFL, flags);
            errno = err;
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return 0;
}

/* Sends one batch of PUBLISH frames over UDP to the telemetry collector. */
static void send_batch_udp(char batch[][MSG_MAX], int count)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    struct sockaddr_in dst;
    if (make_inet_addr(&dst, INTERNAL_UDP_HOST, TELEMETRY_PORT) == 0) {
        for (int i = 0; i < count; i++) {
            unsigned char frame[160];
            char topic[48];
            snprintf(topic, sizeof(topic), "devices/%s/telemetry", DEVICE_ID);

            size_t n = build_publish(frame, sizeof(frame), topic, batch[i]);
            if (n > 0)
                sendto(fd, frame, n, MSG_NOSIGNAL,
                       (const struct sockaddr *)&dst, sizeof(dst));
        }
    }

    close(fd);
}

/* Attempts a TCP connection to the MQTT broker address. Returns 0 on success. */
static int tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in dst;
    if (make_inet_addr(&dst, ip, port) != 0)
        return -1;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    set_io_timeout(fd, NET_TIMEOUT_SEC);
    int rc = connect_with_timeout(fd, (const struct sockaddr *)&dst,
                                  sizeof(dst), NET_TIMEOUT_SEC);
    close(fd);
    return rc;
}

/*
 * Sends an HTTP/1.0 GET and returns the status code, or -1 on failure.
 * Response body is read in small chunks and discarded.
 */
static int http_get(const struct sockaddr_in *dst, const char *host, const char *path)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    set_io_timeout(fd, NET_TIMEOUT_SEC);
    if (connect_with_timeout(fd, (const struct sockaddr *)dst,
                             sizeof(*dst), NET_TIMEOUT_SEC) != 0) {
        close(fd);
        return -1;
    }

    char req[256];
    int reqlen = snprintf(req, sizeof(req),
                          "GET %s HTTP/1.0\r\n"
                          "Host: %s\r\n"
                          "User-Agent: owrt-telemetry/1.0\r\n"
                          "Connection: close\r\n"
                          "\r\n",
                          path, host);
    if (reqlen <= 0 || reqlen >= (int)sizeof(req)) {
        close(fd);
        return -1;
    }

    ssize_t sent = 0;
    while (sent < reqlen) {
        ssize_t w = send(fd, req + sent, (size_t)(reqlen - sent), MSG_NOSIGNAL);
        if (w <= 0) {
            close(fd);
            return -1;
        }
        sent += w;
    }

    char buf[512];
    int status = -1;
    int first = 1;
    size_t total = 0;
    for (;;) {
        ssize_t r = recv(fd, buf, sizeof(buf) - 1, 0);
        if (r <= 0)
            break;
        if (first) {
            buf[r] = '\0';
            int code = 0;
            if (sscanf(buf, "HTTP/%*d.%*d %d", &code) == 1)
                status = code;
            first = 0;
        }
        total += (size_t)r;
        if (total > 8192)  /* do not read unbounded bodies */
            break;
    }

    close(fd);
    return status;
}

/* Resolves a host name to an IPv4 socket address (port left at 0). */
static int resolve_ipv4(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    int rc = getaddrinfo(host, NULL, &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;

    memcpy(out, res->ai_addr, sizeof(*out));
    freeaddrinfo(res);
    return 0;
}

/* ---------- Local file activity (all under /tmp) ---------- */

static void append_reading(int seq, double value)
{
    FILE *fp = fopen(LOG_PATH, "a");
    if (!fp)
        return;
    fprintf(fp, "%d,%.3f\n", seq, value);
    fclose(fp);
}

static void rotate_log_if_needed(int seq)
{
    struct stat st;
    if (stat(LOG_PATH, &st) != 0)
        return;

    if (st.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_ROT_PATH);
        rename(LOG_PATH, LOG_ROT_PATH);
    }

    /* Periodically drop the old rotated file. */
    if (seq % 10 == 0)
        remove(LOG_ROT_PATH);
}

/* Reads the log back, computes a checksum and mean of stored values. */
static void read_back_stats(double *mean_out, uint32_t *crc_out)
{
    FILE *fp = fopen(LOG_PATH, "r");
    *mean_out = 0.0;
    *crc_out = 0;
    if (!fp)
        return;

    char line[64];
    double sum = 0.0;
    int n = 0;
    uint32_t crc = 0;

    while (fgets(line, sizeof(line), fp)) {
        int seq = 0;
        double val = 0.0;
        if (sscanf(line, "%d,%lf", &seq, &val) == 2) {
            sum += val;
            n++;
        }
        crc ^= crc32_buf((const unsigned char *)line, strlen(line));
    }

    fclose(fp);
    if (n > 0)
        *mean_out = sum / n;
    *crc_out = crc;
}

static void write_state(int seq, uint32_t crc, double mean)
{
    FILE *fp = fopen(STATE_PATH, "w");
    if (!fp)
        return;
    fprintf(fp, "device=%s\nseq=%d\ncrc=%08lx\nmean=%.3f\nts=%ld\n",
            DEVICE_ID, seq, (unsigned long)crc, mean, (long)time(NULL));
    fclose(fp);
}

/* ---------- Periodic network checks ---------- */

static void internal_checks(void)
{
    struct sockaddr_in dst;

    /* Simple HTTP status request to the local gateway. */
    if (make_inet_addr(&dst, INTERNAL_HTTP_HOST, 80) == 0)
        http_get(&dst, INTERNAL_HTTP_HOST, "/");

    /* TCP connection attempt to the broker address. */
    tcp_probe(INTERNAL_TCP_HOST, MQTT_PORT);
}

static void external_checks(void)
{
    for (size_t i = 0; i < EXTERNAL_COUNT; i++) {
        struct sockaddr_in dst;
        /* getaddrinfo honours the system resolver timeout settings. */
        if (resolve_ipv4(EXTERNAL_HOSTS[i], &dst) != 0)
            continue;

        dst.sin_port = htons(80);
        http_get(&dst, EXTERNAL_HOSTS[i], "/");
    }
}

/* ---------- Main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    unsigned int seed = (unsigned int)start ^ 0x146c3d3eu;
    srand(seed);

    History history;
    memset(&history, 0, sizeof(history));

    char batch[MAX_BATCH][MSG_MAX];
    int batch_count = 0;
    int seq = 0;

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        seq++;

        double value = sample_reading();
        history_push(&history, value);

        double mean, variance;
        history_stats(&history, &mean, &variance);

        append_reading(seq, value);

        /* Queue a telemetry payload for batched transmission. */
        snprintf(batch[batch_count], MSG_MAX,
                 "seq=%d;t=%.2f;mean=%.2f;var=%.4f",
                 seq, value, mean, variance);
        batch_count++;

        if (batch_count == MAX_BATCH || seq % 3 == 0) {
            send_batch_udp(batch, batch_count);
            batch_count = 0;
        }

        /* Every few iterations, exercise the network paths. */
        if (seq % 2 == 0)
            internal_checks();

        if (seq % 4 == 0)
            external_checks();

        /* Local file maintenance and read-back. */
        rotate_log_if_needed(seq);

        if (seq % 5 == 0) {
            double log_mean;
            uint32_t log_crc;
            read_back_stats(&log_mean, &log_crc);
            write_state(seq, log_crc, log_mean);
        }

        /* Sleep, but never past the total run window. */
        double elapsed = difftime(time(NULL), start);
        double remaining = RUN_SECONDS - elapsed;
        if (remaining > 0) {
            unsigned int nap = (remaining < LOOP_SLEEP_SEC)
                                   ? (unsigned int)remaining
                                   : LOOP_SLEEP_SEC;
            if (nap > 0)
                sleep(nap);
        }
    }

    /* Flush anything still queued before exiting. */
    if (batch_count > 0)
        send_batch_udp(batch, batch_count);

    return 0;
}
