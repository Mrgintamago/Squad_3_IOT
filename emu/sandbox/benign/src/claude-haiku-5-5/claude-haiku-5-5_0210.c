/*
 * iot_telemetry_agent.c
 * Simulated environmental sensor node for an OpenWrt gateway.
 * Reads temperature/humidity, logs and checksums readings under /tmp,
 * reports telemetry to the local collector, and performs connectivity checks.
 * Runs for about RUN_SECONDS and exits with status 0.
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS        120
#define LOOP_SLEEP_S      3
#define CONN_TIMEOUT_MS   1500
#define IO_TIMEOUT_S      2
#define RING_SIZE         32
#define LOG_ROTATE_BYTES  (64 * 1024)
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_OLD_PATH      "/tmp/iot_telemetry.log.1"
#define STATE_PATH        "/tmp/iot_state.dat"
#define DEVICE_SEED       "e23156f8a5e1"

typedef struct {
    double temp_c;
    double humidity;
} reading_t;

static uint32_t rng_state;
static double ring_temp[RING_SIZE];
static double ring_hum[RING_SIZE];
static size_t ring_count;

/* ---------- small helpers ---------- */

static uint32_t seed_from_string(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    return h;
}

static uint32_t rng_next(void)
{
    rng_state = rng_state * 1103515245u + 12345u;
    return (rng_state >> 16) & 0x7fff;
}

static double rng_unit(void)
{
    return rng_next() / 32767.0;
}

static double monotonic_seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec / 1e9;
}

static uint16_t crc16_ccitt(const unsigned char *data, size_t len)
{
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021)
                                 : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

/* ---------- simulated sensors ---------- */

static reading_t read_sensors(double *temp_state, double *hum_state)
{
    reading_t r;

    /* small random walk around the previous value */
    *temp_state += (rng_unit() - 0.5) * 0.6;
    *hum_state  += (rng_unit() - 0.5) * 1.2;

    if (*temp_state < -10.0) *temp_state = -10.0;
    if (*temp_state >  50.0) *temp_state =  50.0;
    if (*hum_state  <  5.0)  *hum_state  =   5.0;
    if (*hum_state  > 100.0) *hum_state  = 100.0;

    r.temp_c   = *temp_state;
    r.humidity = *hum_state;
    return r;
}

/* ---------- CPU work: rolling statistics ---------- */

static void push_ring(const reading_t *r)
{
    size_t idx = ring_count % RING_SIZE;
    ring_temp[idx] = r->temp_c;
    ring_hum[idx]  = r->humidity;
    ring_count++;
}

static void ring_stats(double *t_mean, double *t_std,
                       double *h_min, double *h_max)
{
    size_t n = ring_count < RING_SIZE ? ring_count : RING_SIZE;
    double sum = 0.0, sq = 0.0;
    double lo = 1e9, hi = -1e9;

    if (n == 0) {
        *t_mean = *t_std = *h_min = *h_max = 0.0;
        return;
    }
    for (size_t i = 0; i < n; i++) {
        sum += ring_temp[i];
        if (ring_hum[i] < lo) lo = ring_hum[i];
        if (ring_hum[i] > hi) hi = ring_hum[i];
    }
    *t_mean = sum / n;
    for (size_t i = 0; i < n; i++) {
        double d = ring_temp[i] - *t_mean;
        sq += d * d;
    }
    *t_std = (n > 1) ? sqrt_approx(sq / (n - 1)) : 0.0;
    *h_min = lo;
    *h_max = hi;
}

/* ---------- /tmp log and state files ---------- */

static void rotate_log_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_OLD_PATH);
        rename(LOG_PATH, LOG_OLD_PATH);
    }
}

static int append_log(const char *line)
{
    FILE *fp = fopen(LOG_PATH, "a");
    if (!fp) return -1;
    fputs(line, fp);
    fputc('\n', fp);
    fclose(fp);
    return 0;
}

/* Reads back the last line of the log and returns the number of lines. */
static size_t read_back_log(char *last, size_t last_sz)
{
    FILE *fp = fopen(LOG_PATH, "r");
    size_t lines = 0;
    char buf[256];

    last[0] = '\0';
    if (!fp) return 0;
    while (fgets(buf, sizeof buf, fp)) {
        lines++;
        strncpy(last, buf, last_sz - 1);
        last[last_sz - 1] = '\0';
    }
    fclose(fp);
    return lines;
}

static uint32_t load_state(void)
{
    uint32_t seq = 0;
    FILE *fp = fopen(STATE_PATH, "r");
    if (fp) {
        if (fscanf(fp, "%u", &seq) != 1) seq = 0;
        fclose(fp);
    }
    return seq;
}

static void save_state(uint32_t seq)
{
    FILE *fp = fopen(STATE_PATH, "w");
    if (!fp) return;
    fprintf(fp, "%u\n", seq);
    fclose(fp);
}

/* ---------- networking (all failures are silent) ---------- */

static int connect_with_timeout(const struct sockaddr_in *sa, int timeout_ms)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, (const struct sockaddr *)sa, sizeof *sa);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        fd_set wf;
        FD_ZERO(&wf);
        FD_SET(fd, &wf);
        struct timeval tv;
        tv.tv_sec  = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;

        rc = select(fd + 1, NULL, &wf, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t el = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);

    struct timeval io;
    io.tv_sec  = IO_TIMEOUT_S;
    io.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
    return fd;
}

static void send_udp_telemetry(const char *ip, uint16_t port, const char *payload)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port   = htons(port);
    inet_pton(AF_INET, ip, &sa.sin_addr);

    sendto(fd, payload, strlen(payload), 0,
           (const struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/* Sends a minimal HTTP/1.0 GET and discards up to 512 bytes of reply. */
static void http_get(const struct sockaddr_in *sa, const char *host_hdr,
                     const char *path)
{
    int fd = connect_with_timeout(sa, CONN_TIMEOUT_MS);
    if (fd < 0) return;

    char req[512];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                     path, host_hdr);
    if (n > 0 && (size_t)n < sizeof req) {
        send(fd, req, (size_t)n, 0);
        char resp[512];
        recv(fd, resp, sizeof resp, 0);
    }
    close(fd);
}

static void tcp_probe(const char *ip, uint16_t port, const char *msg)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port   = htons(port);
    inet_pton(AF_INET, ip, &sa.sin_addr);

    int fd = connect_with_timeout(&sa, CONN_TIMEOUT_MS);
    if (fd >= 0) {
        send(fd, msg, strlen(msg), 0);
        close(fd);
    }
}

static void resolve_and_fetch(const char *host)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res) {
        if (res) freeaddrinfo(res);
        return;
    }
    struct sockaddr_in sa;
    memcpy(&sa, res->ai_addr, sizeof sa);
    freeaddrinfo(res);

    http_get(&sa, host, "/");
}

/* ---------- main loop ---------- */

int main(void)
{
    static const char *ext_hosts[] = {
        "www.google.com", "www.bing.com", "example.com"
    };
    const size_t n_ext = sizeof ext_hosts / sizeof ext_hosts[0];

    rng_state = seed_from_string(DEVICE_SEED);
    uint32_t seq = load_state();

    double temp_state = 21.0 + rng_unit() * 4.0;
    double hum_state  = 40.0 + rng_unit() * 20.0;

    double start = monotonic_seconds();
    double elapsed = 0.0;
    unsigned iteration = 0;

    while (elapsed < RUN_SECONDS) {
        reading_t r = read_sensors(&temp_state, &hum_state);
        push_ring(&r);

        seq++;
        char payload[256];
        snprintf(payload, sizeof payload,
                 "seq=%u dev=%s t=%.2f h=%.2f up=%.0f",
                 seq, DEVICE_SEED, r.temp_c, r.humidity, elapsed);

        uint16_t crc = crc16_ccitt((const unsigned char *)payload,
                                   strlen(payload));
        char line[320];
        snprintf(line, sizeof line, "%s crc=%04X", payload, crc);

        rotate_log_if_needed();
        append_log(line);

        char last[256];
        size_t lines = read_back_log(last, sizeof last);

        double t_mean, t_std, h_min, h_max;
        ring_stats(&t_mean, &t_std, &h_min, &h_max);

        /* UDP telemetry to the internal collector */
        send_udp_telemetry("172.50.0.1", 9000, line);

        /* Periodic internal connectivity checks */
        if (iteration % 2 == 0) {
            tcp_probe("172.50.0.2", 8080, "HELLO\n");
        } else {
            struct sockaddr_in gw;
            memset(&gw, 0, sizeof gw);
            gw.sin_family = AF_INET;
            gw.sin_port   = htons(80);
            inet_pton(AF_INET, "192.168.1.1", &gw.sin_addr);
            http_get(&gw, "192.168.1.1", "/status");
        }

        /* One external lookup + GET per iteration, rotating hosts */
        resolve_and_fetch(ext_hosts[iteration % n_ext]);

        save_state(seq);

        /* keep the statistics referenced so they are not optimized away */
        if (iteration % 10 == 0) {
            char summary[160];
            snprintf(summary, sizeof summary,
                     "stats t_mean=%.2f t_std=%.2f h_min=%.2f h_max=%.2f lines=%zu last=%s",
                     t_mean, t_std, h_min, h_max, lines, last[0] ? "ok" : "none");
            append_log(summary);
        }

        /* remove the state file rarely, forcing a fresh start later */
        if (iteration > 0 && iteration % 40 == 0) {
            remove(STATE_PATH);
            seq = 0;
        }

        iteration++;

        elapsed = monotonic_seconds() - start;
        double remaining = RUN_SECONDS - elapsed;
        if (remaining <= 0.0) break;
        unsigned s = remaining < LOOP_SLEEP_S ? (unsigned)(remaining + 1)
                                              : LOOP_SLEEP_S;
        sleep(s);
        elapsed = monotonic_seconds() - start;
    }

    return 0;
}
