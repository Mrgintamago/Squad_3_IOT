/*
 * gw_poller.c - CoAP-style status gateway for child IoT devices (OpenWrt, musl).
 * Polls child devices over UDP, probes TCP and HTTP endpoints, keeps simple
 * logs, readings and state files under /tmp, and computes basic statistics.
 * Runs for about RUN_SECONDS, then exits with status 0.
 */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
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

#define RUN_SECONDS      120
#define LOOP_SLEEP_SEC   5
#define NET_TIMEOUT_SEC  2
#define COAP_PORT        5683
#define CHILD_TCP_PORT   "8080"
#define LOG_PATH         "/tmp/gw_status.log"
#define LOG_ROTATED      "/tmp/gw_status.log.1"
#define READINGS_PATH    "/tmp/gw_readings.dat"
#define STATE_PATH       "/tmp/gw_state.cfg"
#define ROTATE_BYTES     4096
#define READINGS_COUNT   16
#define READ_BUF_SIZE    8192

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

/* Non-blocking connect with a bounded wait. Returns a blocking fd or -1. */
static int connect_timeout(const struct sockaddr *sa, socklen_t salen, int secs)
{
    int flags;
    int rc;
    int err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);

    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, salen);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

/* Resolve host (name or IPv4 literal) and open a TCP connection. */
static int tcp_connect_host(const char *host, const char *port)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0 || res == NULL)
        return -1;

    for (ai = res; ai != NULL && fd < 0; ai = ai->ai_next)
        fd = connect_timeout(ai->ai_addr, ai->ai_addrlen, NET_TIMEOUT_SEC);

    freeaddrinfo(res);
    return fd;
}

/* Wait up to NET_TIMEOUT_SEC for data, then read once. */
static ssize_t recv_wait(int fd, void *buf, size_t cap)
{
    fd_set rfds;
    struct timeval tv;

    FD_ZERO(&rfds);
    FD_SET(fd, &rfds);
    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;

    if (select(fd + 1, &rfds, NULL, NULL, &tv) <= 0)
        return -1;
    return recv(fd, buf, cap, 0);
}

/* Simple HTTP/1.0 GET. Returns the status code, or -1 on failure. */
static int http_get(const char *host, const char *path)
{
    char req[512];
    char resp[512];
    int code = 0;
    ssize_t got;
    int n;
    int fd = tcp_connect_host(host, "80");

    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: gw-poller/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n < 0 || (size_t)n >= sizeof req || send(fd, req, (size_t)n, 0) != (ssize_t)n) {
        close(fd);
        return -1;
    }

    got = recv_wait(fd, resp, sizeof resp - 1);
    close(fd);
    if (got <= 0)
        return -1;

    resp[got] = '\0';
    if (sscanf(resp, "HTTP/%*d.%*d %d", &code) != 1)
        return -1;
    return code;
}

/* CoAP-like confirmable GET for "status" over UDP. Returns reply length or -1. */
static int coap_poll(const char *ip, uint16_t mid)
{
    uint8_t pkt[32];
    uint8_t reply[128];
    struct sockaddr_in sa;
    struct timeval tv;
    ssize_t got;
    size_t n = 0;
    int fd;

    pkt[n++] = 0x42;                    /* version 1, CON, token length 2 */
    pkt[n++] = 0x01;                    /* code 0.01 (GET) */
    pkt[n++] = (uint8_t)(mid >> 8);
    pkt[n++] = (uint8_t)(mid & 0xFF);
    pkt[n++] = 0xA5;                    /* token */
    pkt[n++] = 0x5A;
    pkt[n++] = 0xB6;                    /* option 11 (Uri-Path), length 6 */
    memcpy(pkt + n, "status", 6);
    n += 6;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(COAP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;

    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

    if (sendto(fd, pkt, n, 0, (struct sockaddr *)&sa, sizeof sa) < 0) {
        close(fd);
        return -1;
    }

    got = recvfrom(fd, reply, sizeof reply, 0, NULL, NULL);
    close(fd);
    return got > 0 ? (int)got : -1;
}

/* Fire-and-forget UDP telemetry datagram. */
static void udp_telemetry(const char *ip, const char *msg)
{
    struct sockaddr_in sa;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(COAP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    (void)sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static void append_line(const char *path, const char *line)
{
    FILE *f = fopen(path, "a");

    if (f == NULL)
        return;
    fputs(line, f);
    fclose(f);
}

/* Rotate the log once it grows past ROTATE_BYTES. */
static void rotate_if_big(const char *path, const char *rotated)
{
    struct stat st;

    if (stat(path, &st) != 0 || st.st_size <= ROTATE_BYTES)
        return;
    rename(path, rotated);
}

/* Simple Fletcher-16 checksum. */
static uint16_t fletcher16(const unsigned char *data, size_t n)
{
    uint32_t s1 = 0;
    uint32_t s2 = 0;
    size_t i;

    for (i = 0; i < n; i++) {
        s1 = (s1 + data[i]) % 255;
        s2 = (s2 + s1) % 255;
    }
    return (uint16_t)((s2 << 8) | s1);
}

/* Write a fresh batch of pseudo-random readings from a small LCG. */
static void write_readings(unsigned long *lcg)
{
    FILE *f = fopen(READINGS_PATH, "w");
    int i;

    if (f == NULL)
        return;
    for (i = 0; i < READINGS_COUNT; i++) {
        double value;

        *lcg = (*lcg * 1103515245UL + 12345UL) & 0x7fffffffUL;
        value = 20.0 + (double)(*lcg % 1000) / 100.0;
        fprintf(f, "%.3f\n", value);
    }
    fclose(f);
}

/* Read the readings back, checksum them, and compute mean and variance. */
static void analyse_readings(double *mean, double *variance, uint16_t *csum)
{
    FILE *f = fopen(READINGS_PATH, "rb");
    char *buf;
    char *p;
    size_t n;
    double sum = 0.0;
    double sumsq = 0.0;
    size_t count = 0;

    *mean = 0.0;
    *variance = 0.0;
    *csum = 0;

    if (f == NULL)
        return;

    buf = malloc(READ_BUF_SIZE + 1);
    if (buf == NULL) {
        fclose(f);
        return;
    }

    n = fread(buf, 1, READ_BUF_SIZE, f);
    fclose(f);
    buf[n] = '\0';
    *csum = fletcher16((const unsigned char *)buf, n);

    p = buf;
    while (*p != '\0') {
        char *end;
        double v = strtod(p, &end);

        if (end == p) {
            p++;
            continue;
        }
        sum += v;
        sumsq += v * v;
        count++;
        p = end;
    }

    if (count > 0) {
        *mean = sum / (double)count;
        *variance = sumsq / (double)count - (*mean) * (*mean);
        if (*variance < 0.0)
            *variance = 0.0;
    }
    free(buf);
}

int main(void)
{
    static const unsigned long long variation_seed = 0x9393d52d589dULL;
    unsigned long lcg = (unsigned long)(variation_seed & 0x7fffffffULL);
    time_t start = time(NULL);
    unsigned int iteration = 0;

    for (;;) {
        time_t now = time(NULL);
        long elapsed = (long)(now - start);
        char line[256];
        double mean;
        double variance;
        uint16_t csum;
        int ext_ok = 0;
        size_t i;

        if (elapsed >= RUN_SECONDS)
            break;

        iteration++;

        /* Poll child devices: CoAP-style GET, telemetry datagram, TCP probe. */
        for (i = 0; i < N_INTERNAL; i++) {
            uint16_t mid = (uint16_t)(iteration * 16u + (unsigned int)i);
            int fd;
            int reply;

            reply = coap_poll(internal_hosts[i], mid);

            snprintf(line, sizeof line, "gw=%u it=%u seq=%u\n",
                     (unsigned int)i, iteration, (unsigned int)mid);
            udp_telemetry(internal_hosts[i], line);

            fd = tcp_connect_host(internal_hosts[i], CHILD_TCP_PORT);
            if (fd >= 0)
                close(fd);

            snprintf(line, sizeof line, "it=%u dev=%s coap=%d tcp=%d\n",
                     iteration, internal_hosts[i], reply, fd >= 0 ? 1 : 0);
            append_line(LOG_PATH, line);
        }

        /* Simple HTTP status request to the local gateway. */
        {
            int code = http_get("192.168.1.1", "/status");
            snprintf(line, sizeof line, "it=%u local_http=%d\n", iteration, code);
            append_line(LOG_PATH, line);
        }

        /* Resolve and fetch external hosts over HTTP. */
        for (i = 0; i < N_EXTERNAL; i++) {
            int code = http_get(external_hosts[i], "/");
            if (code > 0)
                ext_ok++;
            snprintf(line, sizeof line, "it=%u ext=%s http=%d\n",
                     iteration, external_hosts[i], code);
            append_line(LOG_PATH, line);
        }

        /* File activity: rotate, record readings, analyse and checksum them. */
        rotate_if_big(LOG_PATH, LOG_ROTATED);
        write_readings(&lcg);
        analyse_readings(&mean, &variance, &csum);

        snprintf(line, sizeof line,
                 "it=%u ext_ok=%d mean=%.3f var=%.4f fletcher=%04x\n",
                 iteration, ext_ok, mean, variance, (unsigned int)csum);
        append_line(LOG_PATH, line);

        {
            FILE *sf = fopen(STATE_PATH, "w");
            if (sf != NULL) {
                fprintf(sf, "iteration=%u\nlcg=%lu\n", iteration, lcg);
                fclose(sf);
            }
        }

        /* Occasionally delete the rotated log. */
        if (iteration % 5u == 0u)
            unlink(LOG_ROTATED);

        {
            long remaining = RUN_SECONDS - (long)(time(NULL) - start);
            if (remaining <= 0)
                break;
            sleep((unsigned int)(remaining < LOOP_SLEEP_SEC ? remaining : LOOP_SLEEP_SEC));
        }
    }

    return 0;
}
