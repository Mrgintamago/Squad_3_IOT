/*
 * iot_telemetry.c - simulated sensor telemetry task for an OpenWrt device.
 * Reads simulated temperature/humidity, logs and checksums readings under /tmp,
 * sends light telemetry and HTTP requests, and runs for about 120 seconds.
 */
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
#define NET_TIMEOUT_SEC   3
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_ROTATED_PATH  "/tmp/iot_telemetry.log.1"
#define STATE_PATH        "/tmp/iot_state.dat"
#define STATS_PATH        "/tmp/iot_stats.txt"
#define LOG_MAX_BYTES     16384
#define DEVICE_ID         "gw-4f2089801c9a"
#define UDP_PORT          9000
#define TCP_PORT          8080
#define HTTP_PORT         80

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    double temp_c;
    double humidity;
} reading_t;

/* ---- PRNG (xorshift64) ---- */
static uint64_t rng_state = 0x4f2089801c9aULL;

static uint32_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state >> 32);
}

static double rng_uniform(void)
{
    return rng_next() / 4294967296.0;
}

static double clampd(double v, double lo, double hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/* ---- Sensors (simulated) ---- */
static reading_t read_sensors(double prev_temp, double prev_hum)
{
    reading_t r;
    r.temp_c   = clampd(prev_temp + (rng_uniform() - 0.5) * 0.6, -10.0, 50.0);
    r.humidity = clampd(prev_hum + (rng_uniform() - 0.5) * 1.5, 10.0, 95.0);
    return r;
}

/* ---- Checksum ---- */
static uint16_t fletcher16(const unsigned char *data, size_t len)
{
    uint32_t c0 = 0, c1 = 0;
    size_t i;
    for (i = 0; i < len; i++) {
        c0 = (c0 + data[i]) % 255;
        c1 = (c1 + c0) % 255;
    }
    return (uint16_t)((c1 << 8) | c0);
}

/* ---- State file ---- */
static void load_state(unsigned *seq, double *temp, double *hum)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned s = 0;
    double t = 0.0, h = 0.0;
    if (!f) return;
    if (fscanf(f, "%u %lf %lf", &s, &t, &h) == 3) {
        *seq = s;
        *temp = t;
        *hum = h;
    }
    fclose(f);
}

static void save_state(unsigned seq, double temp, double hum)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) return;
    fprintf(f, "%u %.3f %.3f\n", seq, temp, hum);
    fclose(f);
}

/* ---- Log handling (all files under /tmp) ---- */
static void rotate_log_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) != 0) return;
    if (st.st_size < LOG_MAX_BYTES) return;
    remove(LOG_ROTATED_PATH);
    rename(LOG_PATH, LOG_ROTATED_PATH);
}

static void append_telemetry(unsigned seq, const reading_t *r)
{
    char body[200], line[240];
    time_t now = time(NULL);
    FILE *f;
    int n = snprintf(body, sizeof body, "ts=%ld dev=%s seq=%u temp=%.2f hum=%.2f",
                     (long)now, DEVICE_ID, seq, r->temp_c, r->humidity);
    uint16_t crc;

    if (n <= 0 || (size_t)n >= sizeof body) return;
    crc = fletcher16((const unsigned char *)body, (size_t)n);
    snprintf(line, sizeof line, "%s crc=%04x\n", body, (unsigned)crc);

    rotate_log_if_needed();
    f = fopen(LOG_PATH, "a");
    if (f) {
        fputs(line, f);
        fclose(f);
    }
}

/* Read the log back, verify checksums, and write summary statistics. */
static void analyze_log(void)
{
    char buf[256];
    FILE *f = fopen(LOG_PATH, "r");
    double sum = 0.0, sumsq = 0.0, tmin = 0.0, tmax = 0.0, hsum = 0.0;
    unsigned count = 0, bad = 0;

    if (!f) return;
    while (fgets(buf, sizeof buf, f) != NULL) {
        double t = 0.0, h = 0.0;
        unsigned crc_file = 0;
        char *crc_pos = strstr(buf, " crc=");

        if (crc_pos == NULL || sscanf(crc_pos, " crc=%x", &crc_file) != 1) {
            bad++;
            continue;
        }
        if (sscanf(buf, "ts=%*ld dev=%*s seq=%*u temp=%lf hum=%lf", &t, &h) != 2) {
            bad++;
            continue;
        }
        if (fletcher16((const unsigned char *)buf, (size_t)(crc_pos - buf)) != crc_file) {
            bad++;
            continue;
        }
        if (count == 0 || t < tmin) tmin = t;
        if (count == 0 || t > tmax) tmax = t;
        sum += t;
        sumsq += t * t;
        hsum += h;
        count++;
    }
    fclose(f);

    if (count > 0) {
        double mean = sum / count;
        double var = sumsq / count - mean * mean;
        FILE *out;
        if (var < 0.0) var = 0.0;
        out = fopen(STATS_PATH, "w");
        if (out) {
            fprintf(out, "samples=%u bad=%u temp_mean=%.3f temp_var=%.5f "
                         "temp_min=%.2f temp_max=%.2f hum_mean=%.3f\n",
                    count, bad, mean, var, tmin, tmax, hsum / count);
            fclose(out);
        }
    }
}

/* ---- Networking helpers (short timeouts, failures ignored) ---- */
static void set_socket_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int make_addr(const char *ip, uint16_t port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

/* Resolves a host name with the system resolver (getaddrinfo). */
static int resolve_ipv4(const char *host, uint16_t port, struct sockaddr_in *sa)
{
    struct addrinfo hints, *res = NULL;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || res == NULL)
        return -1;
    if (res->ai_addrlen < sizeof *sa) {
        freeaddrinfo(res);
        return -1;
    }
    memcpy(sa, res->ai_addr, sizeof *sa);
    sa->sin_port = htons(port);
    freeaddrinfo(res);
    return 0;
}

/* Non-blocking connect bounded by a select() timeout. Returns fd or -1. */
static int connect_with_timeout(const struct sockaddr_in *sa, int secs)
{
    int flags, rc, fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)sa, sizeof *sa);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t len = sizeof err;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    set_socket_timeouts(fd);
    return fd;
}

static void udp_send(const struct sockaddr_in *sa, const char *payload, size_t len)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;
    set_socket_timeouts(fd);
    (void)sendto(fd, payload, len, 0, (const struct sockaddr *)sa, sizeof *sa);
    close(fd);
}

static void http_get(const struct sockaddr_in *sa, const char *host)
{
    char req[256], resp[512];
    int n, fd = connect_with_timeout(sa, NET_TIMEOUT_SEC);
    ssize_t got;

    if (fd < 0) return;
    n = snprintf(req, sizeof req,
                 "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: %s\r\nConnection: close\r\n\r\n",
                 host, DEVICE_ID);
    if (n > 0 && (size_t)n < sizeof req) {
        if (send(fd, req, (size_t)n, 0) > 0) {
            got = recv(fd, resp, sizeof resp, 0);
            (void)got;
        }
    }
    close(fd);
}

static void network_cycle(unsigned iter, const reading_t *r)
{
    char payload[200];
    struct sockaddr_in sa;
    size_t i;

    snprintf(payload, sizeof payload, "dev=%s seq=%u temp=%.2f hum=%.2f",
             DEVICE_ID, iter, r->temp_c, r->humidity);

    /* UDP telemetry to internal addresses */
    for (i = 0; i < N_INTERNAL; i++) {
        if (make_addr(internal_hosts[i], UDP_PORT, &sa) == 0)
            udp_send(&sa, payload, strlen(payload));
    }

    /* TCP connection attempt to one internal address */
    if (make_addr(internal_hosts[iter % N_INTERNAL], TCP_PORT, &sa) == 0) {
        int fd = connect_with_timeout(&sa, NET_TIMEOUT_SEC);
        if (fd >= 0) close(fd);
    }

    /* Simple HTTP request to the internal gateway */
    if (make_addr("192.168.1.1", HTTP_PORT, &sa) == 0)
        http_get(&sa, "192.168.1.1");

    /* DNS lookup, then HTTP GET, one external host per cycle.
     * getaddrinfo is governed by the system resolver's own timeouts. */
    {
        const char *host = external_hosts[iter % N_EXTERNAL];
        if (resolve_ipv4(host, HTTP_PORT, &sa) == 0)
            http_get(&sa, host);
    }
}

int main(void)
{
    time_t start = time(NULL);
    unsigned seq = 0;
    double temp = 22.0, hum = 45.0;

    load_state(&seq, &temp, &hum);

    for (;;) {
        long elapsed = (long)difftime(time(NULL), start);
        long remaining = RUN_SECONDS - elapsed;
        reading_t r;
        unsigned pause;

        if (remaining <= 0) break;

        r = read_sensors(temp, hum);
        temp = r.temp_c;
        hum = r.humidity;
        seq++;

        append_telemetry(seq, &r);
        analyze_log();
        network_cycle(seq, &r);
        save_state(seq, temp, hum);

        pause = 2 + rng_next() % 3;
        if ((long)pause > remaining)
            pause = (unsigned)remaining;
        sleep(pause);
    }

    return 0;
}
