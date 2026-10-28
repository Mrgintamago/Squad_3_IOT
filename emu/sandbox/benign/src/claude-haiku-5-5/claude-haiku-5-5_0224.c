#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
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
#define ITER_SLEEP_SECONDS  2
#define LOG_PATH            "/tmp/gw_telemetry.log"
#define LOG_ROTATED_PATH    "/tmp/gw_telemetry.log.1"
#define STATE_PATH          "/tmp/gw_state.dat"
#define LOG_ROTATE_BYTES    8192
#define COAP_PORT           "5683"
#define TELEMETRY_PORT      "9000"
#define HTTP_PORT           "80"
#define CONNECT_TIMEOUT_MS  1500
#define IO_TIMEOUT_MS      1500
#define READINGS_PER_ITER   16
#define SEED                0xa1b77eea05a1ULL

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

static unsigned long long lcg_state = SEED;

/* Deterministic pseudo-random sensor values (Numerical Recipes LCG). */
static unsigned int lcg_next(void)
{
    lcg_state = lcg_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (unsigned int)(lcg_state >> 33);
}

static long monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)(ts.tv_sec * 1000L + ts.tv_nsec / 1000000L);
}

static void set_io_timeout(int fd, int ms)
{
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Non-blocking TCP connect with a bounded wait. Returns fd or -1. */
static int tcp_connect(const char *host, const char *port, int timeout_ms)
{
    struct addrinfo hints, *res = NULL, *rp;
    int result_fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0 || res == NULL)
        return -1;

    for (rp = res; rp != NULL; rp = rp->ai_next) {
        int fd = socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
        int flags, rc, connected = 0;

        if (fd < 0)
            continue;

        flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);

        rc = connect(fd, rp->ai_addr, rp->ai_addrlen);
        if (rc == 0) {
            connected = 1;
        } else if (errno == EINPROGRESS) {
            fd_set wfds;
            struct timeval tv;
            int sel;

            FD_ZERO(&wfds);
            FD_SET(fd, &wfds);
            tv.tv_sec = timeout_ms / 1000;
            tv.tv_usec = (timeout_ms % 1000) * 1000;

            sel = select(fd + 1, NULL, &wfds, NULL, &tv);
            if (sel > 0) {
                int err = 0;
                socklen_t len = sizeof err;
                getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
                connected = (err == 0);
            }
        }

        if (connected) {
            fcntl(fd, F_SETFL, flags); /* back to blocking, with timeouts */
            set_io_timeout(fd, IO_TIMEOUT_MS);
            result_fd = fd;
            break;
        }
        close(fd);
    }

    freeaddrinfo(res);
    return result_fd;
}

/* Send a minimal HTTP/1.1 GET and read the status line. Returns 1 on success. */
static int http_get(int fd, const char *host)
{
    char req[256];
    char buf[256];
    ssize_t n;
    int len;

    len = snprintf(req, sizeof req,
                   "GET / HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n", host);
    if (len <= 0 || (size_t)len >= sizeof req)
        return 0;

    if (send(fd, req, (size_t)len, 0) != len)
        return 0;

    n = recv(fd, buf, sizeof buf - 1, 0);
    if (n <= 0)
        return 0;

    buf[n] = '\0';
    return strncmp(buf, "HTTP/", 5) == 0;
}

/* Send a small CoAP-style confirmable GET for /status to a child device. */
static int coap_poll_child(const char *ip)
{
    unsigned char pkt[16];
    unsigned char resp[64];
    struct addrinfo hints, *res = NULL;
    int fd, ok = 0;
    size_t n = 0;

    /* Header: ver=1, type=CON, TKL=0 | code=GET | message id */
    pkt[n++] = 0x40;
    pkt[n++] = 0x01;
    pkt[n++] = 0x12;
    pkt[n++] = 0x34;
    /* Option Uri-Path (11), length 6, value "status" */
    pkt[n++] = 0xB6;
    memcpy(pkt + n, "status", 6);
    n += 6;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;

    if (getaddrinfo(ip, COAP_PORT, &hints, &res) != 0 || res == NULL)
        return 0;

    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0) {
        set_io_timeout(fd, IO_TIMEOUT_MS);
        if (sendto(fd, pkt, n, 0, res->ai_addr, res->ai_addrlen) == (ssize_t)n) {
            ssize_t r = recvfrom(fd, resp, sizeof resp, 0, NULL, NULL);
            ok = (r > 0);
        }
        close(fd);
    }
    freeaddrinfo(res);
    return ok;
}

/* Fire-and-forget UDP telemetry datagram. */
static int udp_telemetry(const char *ip, const char *payload)
{
    struct addrinfo hints, *res = NULL;
    int fd, ok = 0;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;

    if (getaddrinfo(ip, TELEMETRY_PORT, &hints, &res) != 0 || res == NULL)
        return 0;

    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0) {
        ok = sendto(fd, payload, strlen(payload), 0,
                    res->ai_addr, res->ai_addrlen) > 0;
        close(fd);
    }
    freeaddrinfo(res);
    return ok;
}

/* Append one event line to the telemetry log. */
static void log_event(const char *target, const char *op, int ok, long rtt_ms)
{
    struct stat st;
    FILE *f;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_ROTATED_PATH);
        rename(LOG_PATH, LOG_ROTATED_PATH);
    }

    f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%ld,%s,%s,%d,%ld\n", (long)time(NULL), target, op, ok, rtt_ms);
    fclose(f);
}

/* CRC-32 (IEEE 802.3), bitwise. */
static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        c ^= p[i];
        for (k = 0; k < 8; k++)
            c = (c & 1u) ? (c >> 1) ^ 0xEDB88320u : (c >> 1);
    }
    return ~c;
}

/* Generate readings, compute statistics and checksum, persist state. */
static void process_readings(unsigned long iter)
{
    double values[READINGS_PER_ITER];
    unsigned char text[READINGS_PER_ITER * 16];
    size_t off = 0;
    double sum = 0.0, sq = 0.0, mean, var;
    uint32_t crc;
    FILE *f;
    int i;

    for (i = 0; i < READINGS_PER_ITER; i++) {
        values[i] = 20.0 + (double)(lcg_next() % 1000) / 100.0;
        sum += values[i];
        sq += values[i] * values[i];
        off += (size_t)snprintf((char *)text + off, sizeof text - off,
                                "%.2f;", values[i]);
    }

    mean = sum / READINGS_PER_ITER;
    var = sq / READINGS_PER_ITER - mean * mean;
    if (var < 0.0)
        var = 0.0;
    crc = crc32_buf(text, off);

    f = fopen(STATE_PATH, "w");
    if (f) {
        fprintf(f, "iteration=%lu\nmean=%.3f\nvariance=%.3f\ncrc=%08lx\n",
                iter, mean, var, (unsigned long)crc);
        fclose(f);
    }
}

/* Read the log back and compute the average RTT of successful events. */
static void summarize_log(void)
{
    FILE *f = fopen(LOG_PATH, "r");
    char line[256];
    long total_rtt = 0, count = 0, lines = 0;

    if (!f)
        return;

    while (fgets(line, sizeof line, f)) {
        long ts, rtt;
        int ok;
        lines++;
        if (sscanf(line, "%ld,%*[^,],%*[^,],%d,%ld", &ts, &ok, &rtt) == 3 && ok) {
            total_rtt += rtt;
            count++;
        }
    }
    fclose(f);

    if (count > 0)
        (void)(total_rtt / count); /* average successful RTT in ms */
    (void)lines;
}

static void probe_internal(void)
{
    size_t i;
    char payload[64];

    for (i = 0; i < N_INTERNAL; i++) {
        const char *ip = internal_hosts[i];
        long t0 = monotonic_ms();
        int ok = coap_poll_child(ip);
        log_event(ip, "coap", ok, monotonic_ms() - t0);

        snprintf(payload, sizeof payload, "telemetry,gw=1,dev=%u", lcg_next() % 1000);
        ok = udp_telemetry(ip, payload);
        log_event(ip, "udp", ok, 0);

        t0 = monotonic_ms();
        {
            int fd = tcp_connect(ip, HTTP_PORT, CONNECT_TIMEOUT_MS);
            ok = 0;
            if (fd >= 0) {
                if (i == 2) /* 192.168.1.1 also gets a simple HTTP request */
                    ok = http_get(fd, ip);
                else
                    ok = 1;
                close(fd);
            }
            log_event(ip, "tcp", ok, monotonic_ms() - t0);
        }
    }
}

static void probe_external(void)
{
    size_t i;

    for (i = 0; i < N_EXTERNAL; i++) {
        const char *host = external_hosts[i];
        long t0 = monotonic_ms();
        int fd = tcp_connect(host, HTTP_PORT, CONNECT_TIMEOUT_MS); /* resolves host */
        int ok = 0;

        if (fd >= 0) {
            ok = http_get(fd, host);
            close(fd);
        }
        log_event(host, "http", ok, monotonic_ms() - t0);
    }
}

static void cleanup_files(void)
{
    remove(LOG_PATH);
    remove(LOG_ROTATED_PATH);
    remove(STATE_PATH);
}

int main(void)
{
    long start = monotonic_ms();
    unsigned long iter = 0;

    while (1) {
        long elapsed = (monotonic_ms() - start) / 1000;
        long remaining;

        if (elapsed >= RUN_SECONDS)
            break;

        iter++;
        probe_internal();
        probe_external();
        process_readings(iter);
        summarize_log();

        elapsed = (monotonic_ms() - start) / 1000;
        remaining = RUN_SECONDS - elapsed;
        if (remaining <= 0)
            break;
        sleep(remaining < ITER_SLEEP_SECONDS ? (unsigned int)remaining
                                             : ITER_SLEEP_SECONDS);
    }

    cleanup_files();
    return 0;
}
