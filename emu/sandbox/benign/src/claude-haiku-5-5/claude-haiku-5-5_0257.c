#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <inttypes.h>
#include <time.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS        120
#define SLEEP_SECONDS      2
#define NET_TIMEOUT_SEC    2
#define TELEMETRY_PORT     9100
#define MQTT_PROBE_PORT    1883
#define HTTP_PORT          80
#define READINGS_PER_ITER  32
#define LOG_ROTATE_BYTES   (64 * 1024)
#define LOG_PATH           "/tmp/iotdev_telemetry.log"
#define LOG_ARCHIVE_PATH   "/tmp/iotdev_telemetry.log.1"
#define STATE_PATH         "/tmp/iotdev_state.dat"

static const char *SEED_HEX = "54778b85af2a";

static const char *INTERNAL_HOSTS[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *EXTERNAL_HOSTS[] = {"www.google.com", "www.bing.com", "example.com"};

/* ---------- PRNG (xorshift64) seeded from the variation seed ---------- */

static uint64_t rng_state = 0x9E3779B97F4A7C15ULL;

static void rng_init_from_seed(const char *hex)
{
    uint64_t s = strtoull(hex, NULL, 16);
    rng_state = s ? s : 0x9E3779B97F4A7C15ULL;
}

static uint64_t rng_next(void)
{
    uint64_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    rng_state = x;
    return x;
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 11) / 9007199254740992.0;
}

/* ---------- Checksums ---------- */

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++) {
            if (crc & 1u)
                crc = (crc >> 1) ^ 0xEDB88320u;
            else
                crc >>= 1;
        }
    }
    return ~crc;
}

static uint16_t fletcher16(const unsigned char *p, size_t n)
{
    uint16_t s1 = 0, s2 = 0;
    for (size_t i = 0; i < n; i++) {
        s1 = (uint16_t)((s1 + p[i]) % 255);
        s2 = (uint16_t)((s2 + s1) % 255);
    }
    return (uint16_t)((s2 << 8) | s1);
}

/* ---------- Simple statistics ---------- */

typedef struct {
    double mean;
    double stddev;
    double min;
    double max;
} stats_t;

static void compute_stats(const double *v, size_t n, stats_t *out)
{
    double sum = 0.0, sq = 0.0;
    out->min = v[0];
    out->max = v[0];
    for (size_t i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < out->min) out->min = v[i];
        if (v[i] > out->max) out->max = v[i];
    }
    out->mean = sum / (double)n;
    for (size_t i = 0; i < n; i++) {
        double d = v[i] - out->mean;
        sq += d * d;
    }
    out->stddev = (n > 1) ? __builtin_sqrt(sq / (double)(n - 1)) : 0.0;
}

/* ---------- Sensor simulation ---------- */

static void sample_sensors(double *temp, double *hum, double *press, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        temp[i]  = 21.0 + 4.0 * rng_unit() - 2.0;
        hum[i]   = 45.0 + 10.0 * rng_unit() - 5.0;
        press[i] = 1013.0 + 3.0 * rng_unit() - 1.5;
    }
}

/* ---------- Networking helpers ---------- */

static void set_socket_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int udp_send_telemetry(const char *ip, uint16_t port, const char *msg, size_t len)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    set_socket_timeouts(fd);

    ssize_t r = sendto(fd, msg, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return (r < 0) ? -1 : 0;
}

/* Non-blocking connect bounded by timeout_sec. Returns a blocking fd or -1. */
static int tcp_connect_timeout(const struct sockaddr *sa, socklen_t slen, int timeout_sec)
{
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        return -1;
    }

    int rc = connect(fd, sa, slen);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv;
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }

        int err = 0;
        socklen_t el = sizeof err;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) < 0 || err != 0) {
            close(fd);
            return -1;
        }
    }

    if (fcntl(fd, F_SETFL, flags) < 0) {
        close(fd);
        return -1;
    }
    set_socket_timeouts(fd);
    return fd;
}

/* Sends a minimal HTTP/1.0 GET on an connected socket; returns HTTP status or -1. */
static int http_get_on_fd(int fd, const char *host, const char *path)
{
    char req[512];
    char resp[512];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iotdev/1.0\r\n"
                     "Connection: close\r\n\r\n",
                     path, host);
    if (n < 0 || (size_t)n >= sizeof req)
        return -1;
    if (send(fd, req, (size_t)n, 0) < 0)
        return -1;

    size_t total = 0;
    while (total < sizeof resp - 1) {
        ssize_t r = recv(fd, resp + total, sizeof resp - 1 - total, 0);
        if (r <= 0)
            break;
        total += (size_t)r;
    }
    resp[total] = '\0';

    int status = -1;
    if (total > 12 && strncmp(resp, "HTTP/", 5) == 0)
        sscanf(resp, "HTTP/%*d.%*d %d", &status);
    return status;
}

static int probe_internal(const char *ip, int *tcp_ok, int *http_status)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    *tcp_ok = 0;
    *http_status = -1;

    /* TCP connection attempt to an MQTT-style port (quiet on failure). */
    sa.sin_port = htons(MQTT_PROBE_PORT);
    int fd = tcp_connect_timeout((struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_SEC);
    if (fd >= 0) {
        *tcp_ok = 1;
        close(fd);
    }

    /* HTTP GET on port 80. */
    sa.sin_port = htons(HTTP_PORT);
    fd = tcp_connect_timeout((struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_SEC);
    if (fd >= 0) {
        *http_status = http_get_on_fd(fd, ip, "/status");
        close(fd);
    }
    return 0;
}

static int probe_external(const char *host, int *http_status)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    *http_status = -1;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return -1;

    int fd = tcp_connect_timeout(res->ai_addr, res->ai_addrlen, NET_TIMEOUT_SEC);
    if (fd >= 0) {
        *http_status = http_get_on_fd(fd, host, "/");
        close(fd);
    }
    freeaddrinfo(res);
    return 0;
}

/* ---------- Local file handling under /tmp ---------- */

static void log_append(const char *line)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_ARCHIVE_PATH);

    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

/* Reads back the live log and averages the temperatures it recorded. */
static long readback_mean_temp(double *mean)
{
    FILE *f = fopen(LOG_PATH, "r");
    if (!f)
        return 0;

    char buf[512];
    double sum = 0.0;
    long n = 0;
    while (fgets(buf, sizeof buf, f)) {
        const char *p = strstr(buf, "temp=");
        double t;
        if (p && sscanf(p, "temp=%lf", &t) == 1) {
            sum += t;
            n++;
        }
    }
    fclose(f);

    if (n > 0)
        *mean = sum / (double)n;
    return n;
}

static void state_save(unsigned long iter, uint32_t crc, double mean)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iter=%lu\ncrc=%08" PRIx32 "\nmean=%.3f\n", iter, crc, mean);
    fclose(f);
}

static void state_load(unsigned long *iter)
{
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return;
    unsigned long v = 0;
    if (fscanf(f, "iter=%lu", &v) == 1)
        *iter = v;
    fclose(f);
}

/* ---------- Main loop ---------- */

int main(void)
{
    static double temps[READINGS_PER_ITER];
    static double hums[READINGS_PER_ITER];
    static double press[READINGS_PER_ITER];

    rng_init_from_seed(SEED_HEX);

    unsigned long iter = 0;
    state_load(&iter);

    time_t start = time(NULL);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        iter++;

        /* CPU work: sample, compute statistics and checksums. */
        sample_sensors(temps, hums, press, READINGS_PER_ITER);

        stats_t st_t, st_h, st_p;
        compute_stats(temps, READINGS_PER_ITER, &st_t);
        compute_stats(hums, READINGS_PER_ITER, &st_h);
        compute_stats(press, READINGS_PER_ITER, &st_p);

        char payload[320];
        int plen = snprintf(payload, sizeof payload,
                            "{\"dev\":\"node-%s\",\"seq\":%lu,\"temp\":%.2f,"
                            "\"hum\":%.2f,\"press\":%.2f,\"tsd\":%.3f,\"hsd\":%.3f}",
                            SEED_HEX, iter, st_t.mean, st_h.mean, st_p.mean,
                            st_t.stddev, st_h.stddev);
        if (plen < 0)
            plen = 0;
        if ((size_t)plen >= sizeof payload)
            plen = (int)sizeof payload - 1;

        uint32_t crc = crc32_buf((const unsigned char *)payload, (size_t)plen);
        uint16_t fl = fletcher16((const unsigned char *)payload, (size_t)plen);

        /* Network: UDP telemetry, TCP/HTTP probes to internal devices. */
        int ok = 0, fail = 0;
        for (size_t i = 0; i < sizeof INTERNAL_HOSTS / sizeof INTERNAL_HOSTS[0]; i++) {
            if (udp_send_telemetry(INTERNAL_HOSTS[i], TELEMETRY_PORT, payload, (size_t)plen) == 0)
                ok++;
            else
                fail++;

            int tcp_ok = 0, http_status = -1;
            probe_internal(INTERNAL_HOSTS[i], &tcp_ok, &http_status);
            if (tcp_ok || http_status > 0) ok++; else fail++;
        }

        /* Network: DNS lookup then HTTP GET for external hosts (fails quietly offline). */
        for (size_t i = 0; i < sizeof EXTERNAL_HOSTS / sizeof EXTERNAL_HOSTS[0]; i++) {
            int http_status = -1;
            if (probe_external(EXTERNAL_HOSTS[i], &http_status) == 0 && http_status > 0)
                ok++;
            else
                fail++;
        }

        /* Disk: append a reading line to the log. */
        char line[384];
        snprintf(line, sizeof line,
                 "ts=%ld seq=%lu temp=%.2f hum=%.2f crc=%08" PRIx32 " fl=%04x "
                 "net_ok=%d net_fail=%d\n",
                 (long)time(NULL), iter, st_t.mean, st_h.mean,
                 crc, (unsigned)fl, ok, fail);
        log_append(line);

        /* Disk: read back every few iterations and summarise. */
        double readback_mean = 0.0;
        if (iter % 5 == 0)
            readback_mean_temp(&readback_mean);

        /* Occasionally delete the rotated archive (only inside /tmp). */
        if (iter % 7 == 0)
            remove(LOG_ARCHIVE_PATH);

        state_save(iter, crc, readback_mean);

        /* Sleep between iterations without overrunning the run window. */
        double left = RUN_SECONDS - difftime(time(NULL), start);
        if (left > 0) {
            unsigned int s = (left < SLEEP_SECONDS) ? (unsigned int)left : SLEEP_SECONDS;
            if (s > 0)
                sleep(s);
        }
    }

    return 0;
}
