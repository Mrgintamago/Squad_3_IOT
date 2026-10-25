/*
 * OpenWrt edge telemetry agent (simulated sensors).
 * Simulates temperature/humidity readings, logs them under /tmp,
 * sends periodic telemetry, and exits after about 120 seconds.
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

#define RUN_SECONDS         120
#define ITER_SLEEP_SEC      2
#define CONNECT_TIMEOUT_MS  1000
#define IO_TIMEOUT_MS       1000
#define TELEMETRY_PORT      9000
#define LOG_ROTATE_BYTES    8192
#define SCRATCH_BYTES       4096
#define SEED_STR            "c9e2cb5b4c9e"

#define DATA_DIR            "/tmp/iot_telemetry"
#define LOG_PATH            DATA_DIR "/readings.log"
#define LOG_ROTATED         DATA_DIR "/readings.log.1"
#define STATE_PATH          DATA_DIR "/state.dat"
#define STATE_TMP           DATA_DIR "/state.dat.tmp"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static uint64_t rng_state;

/* xorshift64* pseudo-random generator */
static uint64_t rng_next(void)
{
    uint64_t x = rng_state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng_state = x;
    return x * 2685821657736338717ULL;
}

/* Uniform value in [0, 1) */
static double rng_unit(void)
{
    return (double)(rng_next() >> 11) / 9007199254740992.0;
}

/* Standard CRC-32 (reflected, polynomial 0xEDB88320) */
static uint32_t crc32_update(uint32_t crc, const unsigned char *buf, size_t len)
{
    crc = ~crc;
    for (size_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int k = 0; k < 8; k++) {
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
        }
    }
    return ~crc;
}

static double now_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void set_io_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_MS / 1000;
    tv.tv_usec = (IO_TIMEOUT_MS % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Non-blocking connect bounded by timeout_ms. Returns 0 on success. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t salen, int timeout_ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    int ok = -1;
    if (connect(fd, sa, salen) == 0) {
        ok = 0;
    } else if (errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t el = sizeof err;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;

        if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0 &&
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && err == 0) {
            ok = 0;
        }
    }

    if (fcntl(fd, F_SETFL, flags) < 0)
        return -1;
    return ok;
}

/* Send a small HTTP GET on an already-connected socket. */
static int http_get(int fd, const char *host)
{
    char req[256];
    char resp[512];
    int n = snprintf(req, sizeof req,
                     "GET / HTTP/1.1\r\nHost: %s\r\nUser-Agent: owrt-edge/1.0\r\n"
                     "Connection: close\r\n\r\n", host);
    if (n <= 0 || (size_t)n >= sizeof req)
        return -1;
    if (send(fd, req, (size_t)n, 0) != n)
        return -1;

    ssize_t got = recv(fd, resp, sizeof resp - 1, 0);
    if (got <= 0)
        return -1;
    resp[got] = '\0';
    return strncmp(resp, "HTTP/", 5) == 0 ? 0 : -1;
}

/* Fire-and-forget UDP telemetry datagram to an internal address. */
static void send_udp_telemetry(int udp, const char *ip, const char *payload, size_t len)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;
    sendto(udp, payload, len, 0, (struct sockaddr *)&sa, sizeof sa);
}

/* TCP connection attempt to port 80; HTTP GET if the connection succeeds. */
static void probe_internal(const char *ip)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(80);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return;

    if (connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT_MS) == 0) {
        set_io_timeouts(fd);
        (void)http_get(fd, ip);
    }
    close(fd);
}

/*
 * DNS lookup followed by HTTP GET on port 80.
 * getaddrinfo() is bounded by the resolver timeout in /etc/resolv.conf.
 */
static void external_lookup_and_get(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return;

    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0) {
        if (connect_timeout(fd, res->ai_addr, res->ai_addrlen, CONNECT_TIMEOUT_MS) == 0) {
            set_io_timeouts(fd);
            (void)http_get(fd, host);
        }
        close(fd);
    }
    freeaddrinfo(res);
}

static void ensure_data_dir(void)
{
    (void)mkdir(DATA_DIR, 0755);  /* EEXIST is expected */
}

static int append_line(const char *path, const char *line)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0)
        return -1;
    ssize_t w = write(fd, line, strlen(line));
    close(fd);
    return w < 0 ? -1 : 0;
}

/* Rotate the log when it grows past the limit (only inside DATA_DIR). */
static void rotate_log_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        unlink(LOG_ROTATED);
        rename(LOG_PATH, LOG_ROTATED);
    }
}

/* Re-read the log and compute the mean of logged temperatures. */
static void readback_stats(double *mean_out, unsigned long *count_out)
{
    char line[256];
    double sum = 0.0;
    unsigned long n = 0;

    FILE *f = fopen(LOG_PATH, "r");
    if (!f) {
        *mean_out = 0.0;
        *count_out = 0;
        return;
    }
    while (fgets(line, sizeof line, f)) {
        unsigned seq;
        double t, h;
        if (sscanf(line, "seq=%u t=%lf h=%lf", &seq, &t, &h) == 3) {
            sum += t;
            n++;
        }
    }
    fclose(f);

    *count_out = n;
    *mean_out = n ? sum / (double)n : 0.0;
}

/* Atomically replace the small state file. */
static void write_state(unsigned seq, double mean, unsigned long n)
{
    FILE *f = fopen(STATE_TMP, "w");
    if (!f)
        return;
    fprintf(f, "seq=%u count=%lu mean=%.3f\n", seq, n, mean);
    fclose(f);
    rename(STATE_TMP, STATE_PATH);
}

int main(void)
{
    unsigned char scratch[SCRATCH_BYTES];
    char payload[160];
    char line[256];
    double start;
    unsigned seq = 0;
    int udp;

    rng_state = strtoull(SEED_STR, NULL, 16);
    if (rng_state == 0)
        rng_state = 0x9E3779B97F4A7C15ULL;

    ensure_data_dir();
    udp = socket(AF_INET, SOCK_DGRAM, 0);

    start = now_sec();
    while (now_sec() - start < RUN_SECONDS) {
        double temp, hum;
        int n;
        uint32_t crc;
        double mean = 0.0;
        unsigned long count = 0;

        seq++;

        /* Simulated sensors */
        temp = 21.0 + ((double)(seq % 40) - 20.0) * 0.05 + (rng_unit() - 0.5) * 0.6;
        hum  = 45.0 + (rng_unit() - 0.5) * 10.0 + (double)(seq % 25) * 0.1;

        /* Build the reading and its checksum */
        n = snprintf(payload, sizeof payload, "seq=%u t=%.2f h=%.2f", seq, temp, hum);
        if (n <= 0 || (size_t)n >= sizeof payload)
            n = 0;
        crc = crc32_update(0, (const unsigned char *)payload, (size_t)n);
        snprintf(line, sizeof line, "%s crc=%08x\n", payload, crc);

        /* Local storage */
        rotate_log_if_needed();
        (void)append_line(LOG_PATH, line);
        readback_stats(&mean, &count);
        write_state(seq, mean, count);

        /* CPU work: checksum over a pseudo-random scratch buffer */
        for (size_t i = 0; i < sizeof scratch; i++)
            scratch[i] = (unsigned char)(rng_next() & 0xFFu);
        (void)crc32_update(crc, scratch, sizeof scratch);

        /* Internal network traffic */
        for (size_t i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
            if (udp >= 0)
                send_udp_telemetry(udp, internal_hosts[i], line, strlen(line));
            probe_internal(internal_hosts[i]);
        }

        /* External lookups every third iteration to limit resolver load */
        if (seq % 3 == 0) {
            for (size_t i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++)
                external_lookup_and_get(external_hosts[i]);
        }

        /* Occasionally drop the rotated log */
        if (seq % 20 == 0)
            unlink(LOG_ROTATED);

        sleep(ITER_SLEEP_SEC);
    }

    if (udp >= 0)
        close(udp);

    return 0;
}
