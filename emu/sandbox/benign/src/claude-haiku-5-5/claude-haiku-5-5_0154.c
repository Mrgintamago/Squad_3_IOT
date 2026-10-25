/*
 * iot_gateway_poll.c - CoAP-style status poller for an OpenWrt child-device gateway.
 * Build: gcc -std=c99 -Os -o iot_gateway_poll iot_gateway_poll.c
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
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/select.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define RUN_SECONDS         120
#define LOOP_SLEEP_SEC      5
#define CONNECT_TIMEOUT_MS  800
#define IO_TIMEOUT_SEC      1
#define COAP_PORT           5683
#define TELEMETRY_PORT      9000
#define HTTP_PORT           80
#define LOG_PATH            "/tmp/gw_readings.log"
#define ROTATED_PATH        "/tmp/gw_readings.log.1"
#define STATE_PATH          "/tmp/gw_state.dat"
#define LOG_ROTATE_BYTES    4096
#define VARIATION_SEED      0xffbf52258a1cULL

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

static uint64_t rng_state;

static uint32_t rng_next(void)
{
    /* xorshift64*, deterministic for a given seed */
    rng_state ^= rng_state >> 12;
    rng_state ^= rng_state << 25;
    rng_state ^= rng_state >> 27;
    return (uint32_t)((rng_state * 2685821657736338717ULL) >> 32);
}

static int resolve_addr(const char *host, int port, int socktype, struct addrinfo **out)
{
    struct addrinfo hints;
    char portstr[8];

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = socktype;
    snprintf(portstr, sizeof portstr, "%d", port);
    return getaddrinfo(host, portstr, &hints, out);
}

static void set_io_timeout(int fd)
{
    struct timeval tv;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Non-blocking connect bounded by ms milliseconds. Returns 0 on success. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;
    if (connect(fd, sa, len) < 0 && errno != EINPROGRESS)
        return -1;

    FD_ZERO(&wfds);
    FD_SET(fd, &wfds);
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0)
        return -1;
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0)
        return -1;

    fcntl(fd, F_SETFL, flags);
    return 0;
}

/* Send a minimal CoAP GET /status and return the response code byte, or -1. */
static int coap_poll(const char *host, uint16_t msg_id)
{
    struct addrinfo *res = NULL;
    unsigned char pkt[16];
    unsigned char rsp[64];
    size_t n = 0;
    ssize_t r;
    int fd, code = -1;

    if (resolve_addr(host, COAP_PORT, SOCK_DGRAM, &res) != 0)
        return -1;
    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        freeaddrinfo(res);
        return -1;
    }
    set_io_timeout(fd);

    pkt[n++] = 0x40;                              /* ver 1, CON, TKL 0 */
    pkt[n++] = 0x01;                              /* GET */
    pkt[n++] = (unsigned char)(msg_id >> 8);
    pkt[n++] = (unsigned char)(msg_id & 0xff);
    pkt[n++] = 0xB6;                              /* option 11 (Uri-Path), length 6 */
    memcpy(pkt + n, "status", 6);
    n += 6;

    if (sendto(fd, pkt, n, 0, res->ai_addr, res->ai_addrlen) == (ssize_t)n) {
        r = recvfrom(fd, rsp, sizeof rsp, 0, NULL, NULL);
        if (r >= 2)
            code = rsp[1];
    }

    close(fd);
    freeaddrinfo(res);
    return code;
}

/* Fire-and-forget UDP telemetry datagram. */
static void send_telemetry(const char *text)
{
    struct addrinfo *res = NULL;
    int fd;

    if (resolve_addr("172.50.0.1", TELEMETRY_PORT, SOCK_DGRAM, &res) != 0)
        return;
    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0) {
        set_io_timeout(fd);
        sendto(fd, text, strlen(text), 0, res->ai_addr, res->ai_addrlen);
        close(fd);
    }
    freeaddrinfo(res);
}

/* TCP connection attempt. Returns 0 if the connection was established. */
static int tcp_probe(const char *host, int port)
{
    struct addrinfo *res = NULL;
    int fd, ok = -1;

    if (resolve_addr(host, port, SOCK_STREAM, &res) != 0)
        return -1;
    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0) {
        set_io_timeout(fd);
        if (connect_timeout(fd, res->ai_addr, res->ai_addrlen, CONNECT_TIMEOUT_MS) == 0)
            ok = 0;
        close(fd);
    }
    freeaddrinfo(res);
    return ok;
}

/* Resolve a host name. Returns 0 if the name resolved. */
static int dns_probe(const char *host)
{
    struct addrinfo *res = NULL;
    int rc = resolve_addr(host, HTTP_PORT, SOCK_STREAM, &res);

    if (res)
        freeaddrinfo(res);
    return rc;
}

/* Simple HTTP/1.0 GET. Returns the status code or -1; *rx receives bytes read. */
static int http_get(const char *host, const char *path, size_t *rx)
{
    struct addrinfo *res = NULL;
    char req[256];
    char buf[512];
    int fd, len, status = -1;
    ssize_t r;
    size_t total = 0;

    *rx = 0;
    if (resolve_addr(host, HTTP_PORT, SOCK_STREAM, &res) != 0)
        return -1;
    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        freeaddrinfo(res);
        return -1;
    }
    set_io_timeout(fd);

    if (connect_timeout(fd, res->ai_addr, res->ai_addrlen, CONNECT_TIMEOUT_MS) == 0) {
        len = snprintf(req, sizeof req,
                       "GET %s HTTP/1.0\r\nHost: %s\r\n"
                       "User-Agent: iot-gateway/1.0\r\nConnection: close\r\n\r\n",
                       path, host);
        if (send(fd, req, (size_t)len, 0) == (ssize_t)len) {
            while (total < 4096 && (r = recv(fd, buf, sizeof buf - 1, 0)) > 0) {
                if (total == 0) {
                    buf[r] = '\0';
                    if (sscanf(buf, "HTTP/%*d.%*d %d", &status) != 1)
                        status = -1;
                }
                total += (size_t)r;
            }
        }
    }

    *rx = total;
    close(fd);
    freeaddrinfo(res);
    return status;
}

/* CRC-32 over a buffer (bitwise, no table). */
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

/* Generate 16 synthetic child-device readings and compute mean and variance. */
static void sample_stats(double *mean, double *var)
{
    double s[16];
    double sum = 0.0, sq = 0.0;
    int i;

    for (i = 0; i < 16; i++) {
        s[i] = (rng_next() % 10000) / 100.0;
        sum += s[i];
    }
    *mean = sum / 16.0;
    for (i = 0; i < 16; i++) {
        double d = s[i] - *mean;
        sq += d * d;
    }
    *var = sq / 16.0;
}

static void log_append(const char *line)
{
    FILE *fp;
    struct stat st;

    fp = fopen(LOG_PATH, "a");
    if (fp) {
        fputs(line, fp);
        fclose(fp);
    }

    /* Rotate once the log grows past the limit; keep one old generation. */
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        remove(ROTATED_PATH);
        rename(LOG_PATH, ROTATED_PATH);
    }
}

/* Read the log back and compute an Adler-32 style checksum over it. */
static uint32_t log_readback_checksum(void)
{
    FILE *fp = fopen(LOG_PATH, "r");
    char line[256];
    uint32_t a = 1, b = 0;
    size_t i, n;

    if (!fp)
        return 0;
    while (fgets(line, sizeof line, fp)) {
        n = strlen(line);
        for (i = 0; i < n; i++) {
            a = (a + (unsigned char)line[i]) % 65521u;
            b = (b + a) % 65521u;
        }
    }
    fclose(fp);
    return (b << 16) | a;
}

/* Write the state file and read it back to confirm it was written. */
static int state_save_and_verify(unsigned iter, long uptime, uint32_t logsum)
{
    FILE *fp = fopen(STATE_PATH, "w");
    char buf[128];
    int ok = 0;

    if (!fp)
        return -1;
    fprintf(fp, "iter=%u\nuptime=%ld\nlogsum=%08lx\n",
            iter, uptime, (unsigned long)logsum);
    fclose(fp);

    fp = fopen(STATE_PATH, "r");
    if (fp) {
        if (fgets(buf, sizeof buf, fp) && strncmp(buf, "iter=", 5) == 0)
            ok = 1;
        fclose(fp);
    }
    return ok ? 0 : -1;
}

int main(void)
{
    time_t start = time(NULL);
    time_t now;
    unsigned iter = 0;
    unsigned i;
    char line[256];
    char codes[128];
    double mean, var;
    uint32_t crc, logsum;
    size_t rx;
    int code, n;
    long elapsed, remaining;

    rng_state = VARIATION_SEED;

    for (;;) {
        now = time(NULL);
        elapsed = (long)difftime(now, start);
        if (elapsed >= RUN_SECONDS)
            break;
        iter++;

        /* Local sensor statistics and a log record with its checksum. */
        sample_stats(&mean, &var);
        n = snprintf(line, sizeof line, "iter=%u t=%ld mean=%.2f var=%.2f\n",
                     iter, elapsed, mean, var);
        crc = crc32_buf((const unsigned char *)line, (size_t)n);
        log_append(line);

        /* CoAP-style status polling of child devices. */
        codes[0] = '\0';
        for (i = 0; i < N_INTERNAL; i++) {
            code = coap_poll(internal_hosts[i], (uint16_t)(iter * 7u + i));
            n = (int)strlen(codes);
            snprintf(codes + n, sizeof codes - (size_t)n, " %s=%d",
                     internal_hosts[i], code);
        }
        log_append(codes);
        log_append("\n");

        /* Telemetry datagram, TCP probe, and HTTP status request. */
        snprintf(line, sizeof line, "telemetry iter=%u crc=%08lx\n",
                 iter, (unsigned long)crc);
        send_telemetry(line);
        tcp_probe("172.50.0.2", 80);
        http_get("192.168.1.1", "/status", &rx);

        /* External DNS lookup, then HTTP GET. Failures are ignored quietly. */
        for (i = 0; i < N_EXTERNAL; i++) {
            if (dns_probe(external_hosts[i]) == 0)
                http_get(external_hosts[i], "/", &rx);
        }

        /* Read back the log, save state, and verify it. */
        logsum = log_readback_checksum();
        state_save_and_verify(iter, elapsed, logsum);

        /* Sleep between iterations without exceeding the total run time. */
        remaining = RUN_SECONDS - (long)difftime(time(NULL), start);
        if (remaining <= 0)
            break;
        sleep((unsigned)(remaining < LOOP_SLEEP_SEC ? remaining : LOOP_SLEEP_SEC));
    }

    return 0;
}
