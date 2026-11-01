/* iot_telemetry.c - batched telemetry agent for an OpenWrt-class device */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS        120
#define ITER_SLEEP_SECONDS 5
#define NET_TIMEOUT_MS     2000
#define READINGS_PER_ITER  10
#define BATCH_MAX          8
#define MSG_MAX            128
#define UDP_TELEMETRY_PORT 5683
#define MQTT_PORT          1883
#define HTTP_PORT          80

#define LOG_PATH           "/tmp/iot_readings.csv"
#define LOG_ROTATED_PATH   "/tmp/iot_readings.csv.1"
#define LOG_ROTATE_BYTES   4096
#define STATE_PATH         "/tmp/iot_state.dat"
#define STATE_TMP_PATH     "/tmp/iot_state.tmp"

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

static const char *const internal_ips[] = {
    "172.50.0.1", "172.50.0.2", "192.168.1.1"
};
static const char *const external_hosts[] = {
    "www.google.com", "www.bing.com", "example.com"
};

typedef struct {
    char msgs[BATCH_MAX][MSG_MAX];
    size_t count;
} batch_t;

static uint64_t rng_state = 0x8621cf23887dULL;
static uint32_t crc_table[256];
static double temp_now = 21.5;
static double hum_now = 45.0;

/* ---------- small utilities ---------- */

static void crc_init(void)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : (c >> 1);
        crc_table[i] = c;
    }
}

static uint32_t crc32_buf(const void *data, size_t n)
{
    const unsigned char *p = data;
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++)
        c = crc_table[(c ^ p[i]) & 0xFFu] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

static uint32_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static double rng_unit(void)
{
    return rng_next() / 2147483648.0;
}

static double clamp(double v, double lo, double hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/* ---------- networking (all operations time-bounded) ---------- */

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    int rc = connect(fd, sa, len);
    if (rc < 0) {
        if (errno != EINPROGRESS)
            return -1;
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;
        if (poll(&pfd, 1, ms) <= 0)
            return -1;
        int err = 0;
        socklen_t el = sizeof err;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) < 0 || err != 0)
            return -1;
    }

    if (fcntl(fd, F_SETFL, flags) < 0)
        return -1;
    return 0;
}

static int resolve_host(const char *host, struct in_addr *out)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    /* Lookup is bounded by the resolver's own timeout settings. */
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || res == NULL)
        return -1;

    *out = ((struct sockaddr_in *)res->ai_addr)->sin_addr;
    freeaddrinfo(res);
    return 0;
}

static void udp_send(struct in_addr ip, uint16_t port, const void *data, size_t len)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    sa.sin_addr = ip;

    sendto(fd, data, len, MSG_NOSIGNAL, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/* Returns bytes received (>=0) or -1 on failure. request may be NULL
 * for a connect-only probe; out may be NULL if no response is wanted. */
static ssize_t tcp_session(struct in_addr ip, uint16_t port, const char *request,
                           char *out, size_t outlen)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    sa.sin_addr = ip;

    ssize_t total = -1;
    if (connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_MS) == 0) {
        struct timeval tv;
        tv.tv_sec = NET_TIMEOUT_MS / 1000;
        tv.tv_usec = (NET_TIMEOUT_MS % 1000) * 1000;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

        total = 0;
        if (request != NULL && send(fd, request, strlen(request), MSG_NOSIGNAL) < 0)
            total = -1;

        if (total >= 0 && out != NULL && outlen > 1) {
            ssize_t n;
            while ((size_t)total < outlen - 1 &&
                   (n = recv(fd, out + total, outlen - 1 - (size_t)total, 0)) > 0)
                total += n;
            out[total] = '\0';
        }
    }
    close(fd);
    return total;
}

static void http_get(struct in_addr ip, const char *host, const char *path,
                     char *resp, size_t resp_len)
{
    char req[256];
    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\n"
             "Host: %s\r\n"
             "User-Agent: iot-telemetry/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);
    tcp_session(ip, HTTP_PORT, req, resp, resp_len);
}

/* ---------- batching ---------- */

static void batch_add(batch_t *b, uint32_t seq, long ts, double temp, double hum)
{
    if (b->count >= BATCH_MAX)
        return;
    snprintf(b->msgs[b->count], MSG_MAX,
             "devices/ap-07/telemetry seq=%u ts=%ld temp=%.2f hum=%.1f",
             seq, ts, temp, hum);
    b->count++;
}

static void batch_flush(batch_t *b, const struct in_addr *targets, size_t ntargets,
                        uint32_t *crc_out)
{
    static char payload[BATCH_MAX * MSG_MAX];
    size_t len = 0;

    for (size_t i = 0; i < b->count; i++) {
        size_t n = strlen(b->msgs[i]);
        memcpy(payload + len, b->msgs[i], n);
        len += n;
        payload[len++] = '\n';
    }
    if (len == 0)
        return;

    uint32_t crc = crc32_buf(payload, len);
    char header[64];
    int hl = snprintf(header, sizeof header, "BATCH n=%zu crc=%08x\n", b->count, crc);

    for (size_t t = 0; t < ntargets; t++) {
        udp_send(targets[t], UDP_TELEMETRY_PORT, header, (size_t)hl);
        udp_send(targets[t], UDP_TELEMETRY_PORT, payload, len);
    }

    *crc_out = crc;
    b->count = 0;
}

/* ---------- sensing and CPU work ---------- */

static void generate_reading(double *temp, double *hum)
{
    temp_now = clamp(temp_now + (rng_unit() - 0.5) * 0.4, 15.0, 35.0);
    hum_now = clamp(hum_now + (rng_unit() - 0.5) * 1.2, 20.0, 90.0);
    *temp = temp_now;
    *hum = hum_now;
}

/* Exponential smoothing over a series; returns the final smoothed value. */
static double smooth_series(const double *v, size_t n, double alpha)
{
    if (n == 0)
        return 0.0;
    double s = v[0];
    for (size_t i = 1; i < n; i++)
        s = alpha * v[i] + (1.0 - alpha) * s;
    return s;
}

/* ---------- files under /tmp ---------- */

static void log_append_readings(long ts, uint32_t seq0,
                                const double *temps, const double *hums, size_t n)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (f == NULL)
        return;
    for (size_t i = 0; i < n; i++)
        fprintf(f, "%ld,%u,%.2f,%.1f\n", ts, seq0 + (uint32_t)i, temps[i], hums[i]);
    fclose(f);
}

static void rotate_log_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_ROTATED_PATH);
        rename(LOG_PATH, LOG_ROTATED_PATH);
    }
}

/* Reads the log back and computes temperature mean and standard deviation. */
static int readback_stats(double *mean_out, double *sd_out)
{
    FILE *f = fopen(LOG_PATH, "r");
    if (f == NULL)
        return -1;

    char line[128];
    double sum = 0.0, sumsq = 0.0;
    size_t n = 0;

    while (fgets(line, sizeof line, f) != NULL) {
        long ts;
        unsigned int seq;
        double t, h;
        if (sscanf(line, "%ld,%u,%lf,%lf", &ts, &seq, &t, &h) == 4) {
            sum += t;
            sumsq += t * t;
            n++;
        }
    }
    fclose(f);

    if (n == 0)
        return -1;

    double mean = sum / (double)n;
    double var = sumsq / (double)n - mean * mean;
    if (var < 0.0)
        var = 0.0;

    *mean_out = mean;
    *sd_out = sqrt_approx(var);
    return 0;
}

static void write_state(int iter, uint32_t seq, uint32_t batch_crc,
                        double mean, double sd, long ts)
{
    FILE *f = fopen(STATE_TMP_PATH, "w");
    if (f == NULL)
        return;
    fprintf(f,
            "iter=%d\nseq=%u\nbatch_crc=%08x\n"
            "temp_mean=%.3f\ntemp_sd=%.3f\nupdated=%ld\n",
            iter, seq, batch_crc, mean, sd, ts);
    fclose(f);
    rename(STATE_TMP_PATH, STATE_PATH);
}

/* ---------- main ---------- */

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    crc_init();

    struct in_addr internal[3];
    for (size_t i = 0; i < 3; i++)
        inet_pton(AF_INET, internal_ips[i], &internal[i]);

    time_t start = time(NULL);
    batch_t batch;
    batch.count = 0;

    uint32_t seq = 0;
    uint32_t last_batch_crc = 0;
    int iter = 0;

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        iter++;
        long ts = (long)time(NULL);

        /* 1. Sensor readings and smoothing (CPU work) */
        double temps[READINGS_PER_ITER], hums[READINGS_PER_ITER];
        for (size_t i = 0; i < READINGS_PER_ITER; i++)
            generate_reading(&temps[i], &hums[i]);
        double smoothed = smooth_series(temps, READINGS_PER_ITER, 0.3);

        /* 2. Queue MQTT-style messages and flush full batches */
        for (size_t i = 0; i < READINGS_PER_ITER; i++) {
            batch_add(&batch, seq + (uint32_t)i, ts, temps[i], hums[i]);
            if (batch.count >= BATCH_MAX)
                batch_flush(&batch, internal, 2, &last_batch_crc);
        }

        /* 3. Persist readings and rotate if the log grew too large */
        log_append_readings(ts, seq, temps, hums, READINGS_PER_ITER);
        seq += READINGS_PER_ITER;
        rotate_log_if_needed();

        /* 4. Network activity: internal targets */
        batch_flush(&batch, internal, 2, &last_batch_crc);

        {
            char status[256];
            /* Plain TCP connect probe to the MQTT port */
            tcp_session(internal[2], MQTT_PORT, NULL, NULL, 0);
            /* Simple HTTP GET to the local gateway */
            http_get(internal[2], "192.168.1.1", "/status", status, sizeof status);
        }

        /* 5. Network activity: external hosts (DNS lookup, then HTTP GET) */
        for (size_t h = 0; h < sizeof external_hosts / sizeof external_hosts[0]; h++) {
            struct in_addr ip;
            if (resolve_host(external_hosts[h], &ip) == 0) {
                char resp[512];
                http_get(ip, external_hosts[h], "/", resp, sizeof resp);
            }
        }

        /* 6. Read the log back and derive statistics */
        double mean = 0.0, sd = 0.0;
        if (readback_stats(&mean, &sd) != 0) {
            mean = smoothed;
            sd = 0.0;
        }

        /* 7. Update the small state file */
        write_state(iter, seq, last_batch_crc, mean, sd, (long)time(NULL));

        /* 8. Sleep between iterations, never past the run budget */
        long elapsed = (long)difftime(time(NULL), start);
        long left = RUN_SECONDS - elapsed;
        if (left > 0)
            sleep((unsigned int)(left < ITER_SLEEP_SECONDS ? left : ITER_SLEEP_SECONDS));
    }

    return 0;
}
