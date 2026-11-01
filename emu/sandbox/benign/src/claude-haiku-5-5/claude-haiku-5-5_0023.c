#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>

#define RUN_SECONDS      120
#define IO_TIMEOUT_SEC   3
#define BATCH_MAX        16
#define MSG_LEN          128
#define LOG_ROTATE_BYTES 4096
#define READINGS_PATH    "/tmp/iot_readings.log"
#define READINGS_OLD     "/tmp/iot_readings.log.1"
#define BATCH_PATH       "/tmp/iot_batch.log"
#define STATE_PATH       "/tmp/iot_state.txt"
#define VARIATION_SEED   "c89f40f30838"

static unsigned int rng_state = 1;
static char batch[BATCH_MAX][MSG_LEN];
static int batch_count = 0;
static unsigned long last_crc = 0;

static unsigned int djb2(const char *s)
{
    unsigned int h = 5381;
    while (*s) {
        h = h * 33u + (unsigned char)*s++;
    }
    return h;
}

static unsigned int rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}

static int rng_range(int lo, int hi)
{
    return lo + (int)(rng_next() % (unsigned int)(hi - lo + 1));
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
    if (s <= 0.0) {
        return;
    }
    ts.tv_sec = (time_t)s;
    ts.tv_nsec = (long)((s - (double)ts.tv_sec) * 1e9);
    nanosleep(&ts, NULL);
}

static unsigned long crc32_buf(const unsigned char *p, size_t n)
{
    unsigned long crc = 0xFFFFFFFFUL;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++) {
            crc = (crc & 1UL) ? ((crc >> 1) ^ 0xEDB88320UL) : (crc >> 1);
        }
    }
    return crc ^ 0xFFFFFFFFUL;
}

static int make_addr(const char *ip, unsigned short port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof(*sa));
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return (inet_pton(AF_INET, ip, &sa->sin_addr) == 1) ? 0 : -1;
}

/* Non-blocking connect bounded by timeout. Returns connected fd or -1. */
static int tcp_connect_timeout(const struct sockaddr_in *sa, int timeout_sec)
{
    int fd, flags, rc, err;
    socklen_t elen = sizeof(err);
    fd_set wfds;
    struct timeval tv;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)sa, sizeof(*sa));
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
        err = 0;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);

    tv.tv_sec = timeout_sec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    return fd;
}

static void udp_send(const char *ip, unsigned short port, const char *data, size_t len)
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
    sendto(fd, data, len, 0, (const struct sockaddr *)&sa, sizeof(sa));
    close(fd);
}

static void tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    const unsigned char pingreq[2] = {0xC0, 0x00};
    int fd;

    if (make_addr(ip, port, &sa) != 0) {
        return;
    }
    fd = tcp_connect_timeout(&sa, IO_TIMEOUT_SEC);
    if (fd < 0) {
        return;
    }
    send(fd, pingreq, sizeof(pingreq), 0);
    close(fd);
}

static void http_get_ip(const char *ip, unsigned short port, const char *host, const char *path)
{
    struct sockaddr_in sa;
    char req[256];
    char resp[256];
    int fd, n;

    if (make_addr(ip, port, &sa) != 0) {
        return;
    }
    fd = tcp_connect_timeout(&sa, IO_TIMEOUT_SEC);
    if (fd < 0) {
        return;
    }
    n = snprintf(req, sizeof(req),
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                 path, host);
    if (n > 0 && n < (int)sizeof(req)) {
        send(fd, req, (size_t)n, 0);
        recv(fd, resp, sizeof(resp), 0);
    }
    close(fd);
}

/* Resolve IPv4 address for a hostname; port is set to 80. */
static int resolve_http_host(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL) {
        return -1;
    }
    memcpy(out, res->ai_addr, sizeof(*out));
    out->sin_port = htons(80);
    freeaddrinfo(res);
    return 0;
}

static void http_get_host(const char *host, const char *path)
{
    struct sockaddr_in sa;
    char req[256];
    char resp[256];
    int fd, n;

    if (resolve_http_host(host, &sa) != 0) {
        return;
    }
    fd = tcp_connect_timeout(&sa, IO_TIMEOUT_SEC);
    if (fd < 0) {
        return;
    }
    n = snprintf(req, sizeof(req),
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                 path, host);
    if (n > 0 && n < (int)sizeof(req)) {
        send(fd, req, (size_t)n, 0);
        recv(fd, resp, sizeof(resp), 0);
    }
    close(fd);
}

static void buffer_message(const char *msg)
{
    if (batch_count < BATCH_MAX) {
        strncpy(batch[batch_count], msg, MSG_LEN - 1);
        batch[batch_count][MSG_LEN - 1] = '\0';
        batch_count++;
    }
}

static void flush_batch(void)
{
    char payload[BATCH_MAX * MSG_LEN];
    size_t used = 0;
    FILE *f;
    int i;

    if (batch_count == 0) {
        return;
    }

    f = fopen(BATCH_PATH, "a");
    if (f != NULL) {
        for (i = 0; i < batch_count; i++) {
            fprintf(f, "%s\n", batch[i]);
        }
        fclose(f);
    }

    for (i = 0; i < batch_count; i++) {
        size_t l = strlen(batch[i]);
        if (used + l + 1 < sizeof(payload)) {
            memcpy(payload + used, batch[i], l);
            used += l;
            payload[used++] = '\n';
        }
    }

    udp_send("172.50.0.1", 5683, payload, used);
    batch_count = 0;
}

static void maybe_rotate_readings(void)
{
    struct stat st;

    if (stat(READINGS_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        remove(READINGS_OLD);
        rename(READINGS_PATH, READINGS_OLD);
    }
}

static void append_readings(unsigned int iter)
{
    FILE *f;
    int count, i;
    char msg[MSG_LEN];

    maybe_rotate_readings();

    count = rng_range(4, 8);
    f = fopen(READINGS_PATH, "a");
    for (i = 0; i < count; i++) {
        double temp = 18.0 + (double)(rng_next() % 1500u) / 100.0;
        double hum = 30.0 + (double)(rng_next() % 4000u) / 100.0;
        if (f != NULL) {
            fprintf(f, "%u,%.2f,%.2f\n", iter, temp, hum);
        }
        snprintf(msg, sizeof(msg), "iot/sensor/env t=%.2f h=%.2f seq=%u", temp, hum, iter);
        buffer_message(msg);
    }
    if (f != NULL) {
        fclose(f);
    }
}

/* Read back the readings file, compute simple statistics and a checksum. */
static void read_back_stats(void)
{
    static char buf[LOG_ROTATE_BYTES * 2];
    FILE *f;
    size_t n;
    char line[64];
    double sum = 0.0, sumsq = 0.0, mn = 0.0, mx = 0.0;
    int cnt = 0;
    unsigned int it;
    float t, h;
    char *p;

    f = fopen(READINGS_PATH, "rb");
    if (f == NULL) {
        return;
    }
    n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';

    last_crc = crc32_buf((const unsigned char *)buf, n);

    p = buf;
    while (*p != '\0') {
        char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len > 0 && len < sizeof(line)) {
            memcpy(line, p, len);
            line[len] = '\0';
            if (sscanf(line, "%u,%f,%f", &it, &t, &h) == 3) {
                double v = (double)t;
                if (cnt == 0 || v < mn) mn = v;
                if (cnt == 0 || v > mx) mx = v;
                sum += v;
                sumsq += v * v;
                cnt++;
            }
        }
        if (nl == NULL) {
            break;
        }
        p = nl + 1;
    }

    if (cnt > 0) {
        double mean = sum / cnt;
        double var = sumsq / cnt - mean * mean;
        double sd = (var > 0.0) ? var : 0.0;
        char stat[MSG_LEN];
        snprintf(stat, sizeof(stat), "iot/stats n=%d mean=%.2f min=%.2f max=%.2f sd2=%.4f",
                 cnt, mean, mn, mx, sd);
        buffer_message(stat);
    }
}

static void write_state(unsigned int iter, double elapsed)
{
    FILE *f;
    char line[128];
    FILE *rf;

    f = fopen(STATE_PATH, "w");
    if (f != NULL) {
        fprintf(f, "seed=%s iter=%u last_crc=%08lx elapsed=%.1f\n",
                VARIATION_SEED, iter, last_crc, elapsed);
        fclose(f);
    }

    rf = fopen(STATE_PATH, "r");
    if (rf != NULL) {
        if (fgets(line, sizeof(line), rf) != NULL) {
            /* state read back; value is only used for consistency */
        }
        fclose(rf);
    }
}

static void network_round(double start)
{
    static const char *ext_hosts[] = {"www.google.com", "www.bing.com", "example.com"};
    size_t i;
    char telemetry[MSG_LEN];

    snprintf(telemetry, sizeof(telemetry), "iot/telemetry batch=%d", batch_count);
    udp_send("172.50.0.1", 5683, telemetry, strlen(telemetry));

    if (now_sec() - start < RUN_SECONDS) {
        tcp_probe("172.50.0.2", 1883);
    }

    if (now_sec() - start < RUN_SECONDS) {
        http_get_ip("192.168.1.1", 80, "192.168.1.1", "/status");
    }

    for (i = 0; i < sizeof(ext_hosts) / sizeof(ext_hosts[0]); i++) {
        if (now_sec() - start >= RUN_SECONDS) {
            break;
        }
        http_get_host(ext_hosts[i], "/");
    }
}

int main(void)
{
    double start;
    unsigned int iter = 0;

    rng_state = djb2(VARIATION_SEED) ^ (unsigned int)time(NULL);
    if (rng_state == 0) {
        rng_state = 1;
    }

    start = now_sec();

    while ((now_sec() - start) < RUN_SECONDS) {
        double elapsed, remaining, pause;

        iter++;

        append_readings(iter);
        if (batch_count >= BATCH_MAX / 2 || (iter % 3) == 0) {
            flush_batch();
        }

        read_back_stats();
        elapsed = now_sec() - start;
        write_state(iter, elapsed);

        network_round(start);

        flush_batch();

        remaining = RUN_SECONDS - (now_sec() - start);
        if (remaining <= 0.0) {
            break;
        }
        pause = (double)rng_range(2, 5);
        if (pause > remaining) {
            pause = remaining;
        }
        sleep_sec(pause);
    }

    flush_batch();
    return 0;
}
