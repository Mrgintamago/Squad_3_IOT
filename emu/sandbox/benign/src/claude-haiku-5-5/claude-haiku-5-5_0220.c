/* iot_telemetry.c - simulated environmental sensor node (OpenWrt / musl) */
#define _POSIX_C_SOURCE 200809L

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

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    2
#define NET_TIMEOUT_SEC   2
#define TELEMETRY_PORT    5683
#define HTTP_PORT         80
#define DEVICE_ID         "sensor-node-07"
#define VARIATION_SEED    0x745171dc7e20ULL

#define LOG_FILE          "/tmp/iot_telemetry.log"
#define LOG_OLD_FILE      "/tmp/iot_telemetry.log.1"
#define READINGS_FILE     "/tmp/iot_readings.dat"
#define STATE_FILE        "/tmp/iot_state.txt"
#define MAX_LOG_BYTES     16384
#define MAX_READINGS      64
#define HTTP_BUF_SIZE     512
#define PAYLOAD_SIZE      256

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    long   ts;
    double temp;
    double hum;
} reading_t;

static uint64_t rng_state = VARIATION_SEED;

static uint32_t rng_next(void)
{
    /* xorshift64*: small and deterministic */
    rng_state ^= rng_state >> 12;
    rng_state ^= rng_state << 25;
    rng_state ^= rng_state >> 27;
    return (uint32_t)((rng_state * 2685821657736338717ULL) >> 32);
}

static double rng_unit(void)
{
    return rng_next() / 4294967296.0;
}

static long mono_seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec;
}

/* ---------- simulated sensors and CPU work ---------- */

static void sample_sensors(double *temp, double *hum)
{
    /* first-order drift toward a baseline with small noise */
    *temp = 0.92 * (*temp) + 0.08 * 21.0 + (rng_unit() - 0.5) * 0.4;
    *hum  = 0.92 * (*hum)  + 0.08 * 45.0 + (rng_unit() - 0.5) * 1.2;
    if (*hum < 0.0)   *hum = 0.0;
    if (*hum > 100.0) *hum = 100.0;
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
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

static void compute_stats(const reading_t *rs, size_t n, double *mean_t, double *var_t)
{
    double sum = 0.0, sq = 0.0;
    size_t i;

    if (n == 0) {
        *mean_t = 0.0;
        *var_t = 0.0;
        return;
    }
    for (i = 0; i < n; i++)
        sum += rs[i].temp;
    *mean_t = sum / (double)n;

    for (i = 0; i < n; i++) {
        double d = rs[i].temp - *mean_t;
        sq += d * d;
    }
    *var_t = (n > 1) ? sq / (double)(n - 1) : 0.0;
}

/* ---------- local files under /tmp ---------- */

static long file_size(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0)
        return 0;
    return (long)st.st_size;
}

static void append_bytes(const char *path, const char *data, size_t n)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0)
        return;
    if (write(fd, data, n) < 0) {
        /* best effort only */
    }
    close(fd);
}

static void rotate_log_if_needed(void)
{
    if (file_size(LOG_FILE) < MAX_LOG_BYTES)
        return;
    remove(LOG_OLD_FILE);
    rename(LOG_FILE, LOG_OLD_FILE);
}

static void append_reading(const reading_t *r)
{
    char line[96];
    int n = snprintf(line, sizeof line, "%ld %.2f %.2f\n", r->ts, r->temp, r->hum);
    if (n > 0)
        append_bytes(READINGS_FILE, line, (size_t)n);
}

/* Reads back readings, keeping the most recent 'cap' in a ring buffer. */
static size_t load_readings(reading_t *out, size_t cap, size_t *total)
{
    FILE *f = fopen(READINGS_FILE, "r");
    reading_t tmp;
    size_t count = 0, head = 0;

    *total = 0;
    if (!f)
        return 0;
    while (fscanf(f, "%ld %lf %lf", &tmp.ts, &tmp.temp, &tmp.hum) == 3) {
        out[head] = tmp;
        head = (head + 1) % cap;
        if (count < cap)
            count++;
        (*total)++;
    }
    fclose(f);
    return count;
}

static void compact_readings(const reading_t *rs, size_t n)
{
    FILE *f = fopen(READINGS_FILE, "w");
    size_t i;

    if (!f)
        return;
    for (i = 0; i < n; i++)
        fprintf(f, "%ld %.2f %.2f\n", rs[i].ts, rs[i].temp, rs[i].hum);
    fclose(f);
}

static int load_state_iter(void)
{
    FILE *f = fopen(STATE_FILE, "r");
    int iter = 0;

    if (!f)
        return 0;
    if (fscanf(f, "iter=%d", &iter) != 1)
        iter = 0;
    fclose(f);
    return iter;
}

static void save_state(int iter, double temp, double hum, uint32_t crc)
{
    FILE *f = fopen(STATE_FILE, "w");
    if (!f)
        return;
    fprintf(f, "iter=%d\nlast_temp=%.2f\nlast_hum=%.2f\nlast_crc=%08x\n",
            iter, temp, hum, crc);
    fclose(f);
}

/* ---------- networking (all operations bounded by timeouts) ---------- */

static void set_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int make_sockaddr(const char *ip, uint16_t port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static int resolve_ipv4(const char *host, struct sockaddr_in *sa)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, NULL, &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;

    memcpy(sa, res->ai_addr, sizeof *sa);
    sa->sin_port = htons(HTTP_PORT);
    freeaddrinfo(res);
    return 0;
}

/* Non-blocking connect with a bounded wait. Returns a connected fd or -1. */
static int connect_timeout(const struct sockaddr_in *sa)
{
    int fd, flags, err = 0, rc;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)sa, sizeof *sa);
    if (rc != 0) {
        if (errno != EINPROGRESS)
            goto fail;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = NET_TIMEOUT_SEC;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0)
            goto fail;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) != 0 || err != 0)
            goto fail;
    }

    fcntl(fd, F_SETFL, flags);   /* back to blocking; SO_*TIMEO applies */
    set_timeouts(fd);
    return fd;

fail:
    close(fd);
    return -1;
}

static void send_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    int fd;

    if (make_sockaddr(ip, TELEMETRY_PORT, &sa) != 0)
        return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    set_timeouts(fd);
    sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static void tcp_probe(const struct sockaddr_in *sa)
{
    int fd = connect_timeout(sa);
    if (fd >= 0)
        close(fd);
}

static int http_get(const struct sockaddr_in *sa, const char *host, const char *path)
{
    char req[256], buf[HTTP_BUF_SIZE];
    int fd, len;
    ssize_t got;

    fd = connect_timeout(sa);
    if (fd < 0)
        return -1;

    len = snprintf(req, sizeof req,
                   "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: %s/1.0\r\nConnection: close\r\n\r\n",
                   path, host, DEVICE_ID);
    if (len <= 0 || send(fd, req, (size_t)len, 0) != (ssize_t)len) {
        close(fd);
        return -1;
    }

    got = recv(fd, buf, sizeof buf - 1, 0);
    close(fd);
    if (got <= 0)
        return -1;
    buf[got] = '\0';
    return 0;
}

/* ---------- main loop ---------- */

int main(void)
{
    long start = mono_seconds();
    int iter = load_state_iter();
    double temp = 21.0, hum = 45.0;
    size_t i;

    for (;;) {
        long elapsed = mono_seconds() - start;
        reading_t cur;
        reading_t hist[MAX_READINGS];
        char line[160], payload[PAYLOAD_SIZE];
        size_t count, total = 0;
        double mean_t, var_t;
        uint32_t crc;
        int n;

        if (elapsed >= RUN_SECONDS)
            break;

        /* sample and format telemetry */
        sample_sensors(&temp, &hum);
        cur.ts = (long)time(NULL);
        cur.temp = temp;
        cur.hum = hum;

        n = snprintf(line, sizeof line,
                     "{\"dev\":\"%s\",\"seq\":%d,\"ts\":%ld,\"temp\":%.2f,\"hum\":%.2f}\n",
                     DEVICE_ID, iter, cur.ts, cur.temp, cur.hum);
        if (n < 0)
            n = 0;
        crc = crc32_buf((const unsigned char *)line, (size_t)n);

        /* local persistence */
        rotate_log_if_needed();
        append_bytes(LOG_FILE, line, (size_t)n);
        append_reading(&cur);

        count = load_readings(hist, MAX_READINGS, &total);
        if (total > 2 * MAX_READINGS)
            compact_readings(hist, count);
        compute_stats(hist, count, &mean_t, &var_t);

        snprintf(payload, sizeof payload,
                 "%s seq=%d t=%.2f h=%.2f mean=%.2f var=%.4f crc=%08x",
                 DEVICE_ID, iter, cur.temp, cur.hum, mean_t, var_t, crc);

        /* internal endpoints */
        for (i = 0; i < N_INTERNAL; i++) {
            struct sockaddr_in sa;

            send_telemetry(internal_hosts[i], payload);
            if (make_sockaddr(internal_hosts[i], HTTP_PORT, &sa) == 0) {
                tcp_probe(&sa);
                if (iter % 3 == 0)
                    http_get(&sa, internal_hosts[i], "/api/telemetry");
            }
        }

        /* external endpoints, every fifth iteration */
        if (iter % 5 == 0) {
            for (i = 0; i < N_EXTERNAL; i++) {
                struct sockaddr_in sa;

                if (resolve_ipv4(external_hosts[i], &sa) == 0)
                    http_get(&sa, external_hosts[i], "/");
            }
        }

        save_state(iter, cur.temp, cur.hum, crc);

        elapsed = mono_seconds() - start;
        if (elapsed < RUN_SECONDS) {
            long left = RUN_SECONDS - elapsed;
            sleep((unsigned)(left < LOOP_SLEEP_SEC ? left : LOOP_SLEEP_SEC));
        }
        iter++;
    }

    return 0;
}
