/* gateway_poll.c - CoAP-style status poller for an OpenWrt child-device gateway.
 * Polls child devices, probes external reachability, logs readings to /tmp,
 * and runs for RUN_SECONDS before exiting with status 0. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <time.h>
#include <errno.h>
#include <signal.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS          120
#define VARIATION_SEED       0x53fe6e5345a2ULL
#define COAP_PORT            5683
#define HTTP_PORT            80
#define UDP_RECV_TIMEOUT_US  500000
#define CONNECT_TIMEOUT_MS   1000
#define IO_TIMEOUT_SEC       2
#define HTTP_BUF_SIZE        512
#define SAMPLE_COUNT         256
#define LOG_PATH             "/tmp/gw_readings.log"
#define LOG_ROTATED_PATH     "/tmp/gw_readings.log.1"
#define STATE_PATH           "/tmp/gw_state.dat"
#define MAX_LOG_BYTES        (16 * 1024)
#define MIN_SLEEP_MS         2000
#define MAX_SLEEP_MS         4000

static const char *child_devices[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define NUM_CHILDREN (sizeof(child_devices) / sizeof(child_devices[0]))
#define NUM_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

static uint64_t rng_state = VARIATION_SEED;

/* xorshift64* pseudo-random generator, seeded from the variation seed */
static uint64_t rng_next(void)
{
    rng_state ^= rng_state >> 12;
    rng_state ^= rng_state << 25;
    rng_state ^= rng_state >> 27;
    return rng_state * 2685821657736338717ULL;
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 11) / 9007199254740992.0;
}

static double elapsed_seconds(const struct timespec *start)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)(now.tv_sec - start->tv_sec) +
           (double)(now.tv_nsec - start->tv_nsec) / 1e9;
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

/* Standard CRC-32 (reflected, polynomial 0xEDB88320) */
static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int k = 0; k < 8; k++) {
            if (crc & 1u)
                crc = (crc >> 1) ^ 0xEDB88320u;
            else
                crc >>= 1;
        }
    }
    return ~crc;
}

static void set_io_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Connect with a bounded wait. Returns a connected blocking fd, or -1. */
static int tcp_connect_timeout(const struct sockaddr_in *addr, int timeout_ms)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, (const struct sockaddr *)addr, sizeof(*addr));
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv;
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t elen = sizeof(err);
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    set_io_timeouts(fd);
    return fd;
}

/* Send a small CoAP-like confirmable GET to a child device and wait briefly for a reply.
 * Returns the reply length, or 0 if nothing came back. */
static ssize_t coap_status_poll(const char *ip, uint16_t msgid)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return 0;

    struct timeval tv;
    tv.tv_sec = 0;
    tv.tv_usec = UDP_RECV_TIMEOUT_US;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

    struct sockaddr_in dst;
    memset(&dst, 0, sizeof dst);
    dst.sin_family = AF_INET;
    dst.sin_port = htons(COAP_PORT);
    if (inet_pton(AF_INET, ip, &dst.sin_addr) != 1) {
        close(fd);
        return 0;
    }

    unsigned char pkt[9];
    pkt[0] = 0x40;                              /* version 1, confirmable */
    pkt[1] = 0x01;                              /* code: GET */
    pkt[2] = (unsigned char)(msgid >> 8);
    pkt[3] = (unsigned char)(msgid & 0xFF);
    pkt[4] = 0xFF;                              /* payload marker */
    memcpy(pkt + 5, "stat", 4);

    sendto(fd, pkt, sizeof pkt, 0, (struct sockaddr *)&dst, sizeof dst);

    unsigned char resp[64];
    ssize_t n = recvfrom(fd, resp, sizeof resp, 0, NULL, NULL);
    close(fd);
    return n > 0 ? n : 0;
}

/* Plain TCP connect probe to port 80 of an internal device. */
static int tcp_probe(const char *ip)
{
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(HTTP_PORT);
    if (inet_pton(AF_INET, ip, &addr.sin_addr) != 1)
        return -1;

    int fd = tcp_connect_timeout(&addr, CONNECT_TIMEOUT_MS);
    if (fd < 0)
        return -1;
    close(fd);
    return 0;
}

/* Issue an HTTP/1.1 GET on an already-resolved address.
 * Returns the HTTP status code, or -1 on any failure. */
static int http_get(const struct sockaddr_in *addr, const char *host, const char *path)
{
    int fd = tcp_connect_timeout(addr, CONNECT_TIMEOUT_MS);
    if (fd < 0)
        return -1;

    char req[256];
    int reqlen = snprintf(req, sizeof req,
                          "GET %s HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n",
                          path, host);
    if (reqlen <= 0 || (size_t)reqlen >= sizeof req) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)reqlen, 0) != reqlen) {
        close(fd);
        return -1;
    }

    char buf[HTTP_BUF_SIZE];
    ssize_t total = 0;
    ssize_t n;
    while (total < (ssize_t)sizeof(buf) - 1 &&
           (n = recv(fd, buf + total, sizeof(buf) - 1 - (size_t)total, 0)) > 0) {
        total += n;
    }
    close(fd);

    if (total < 12)
        return -1;
    buf[total] = '\0';

    int status = -1;
    if (strncmp(buf, "HTTP/", 5) == 0) {
        char *sp = strchr(buf, ' ');
        if (sp)
            status = atoi(sp + 1);
    }
    return status;
}

/* Resolve an IPv4 address for a host name on port 80. Returns 0 on success. */
static int resolve_ipv4(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    int rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;

    memcpy(out, res->ai_addr, sizeof(*out));
    freeaddrinfo(res);
    return 0;
}

static void append_log(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

static void rotate_log_if_large(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > MAX_LOG_BYTES) {
        remove(LOG_ROTATED_PATH);
        rename(LOG_PATH, LOG_ROTATED_PATH);
    }
}

static void write_state(unsigned iter, uint32_t crc, double mean, double stddev)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iteration=%u\ncrc=%08x\nmean=%.4f\nstddev=%.4f\n",
            iter, crc, mean, stddev);
    fclose(f);
}

static unsigned read_state_iteration(void)
{
    unsigned iter = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return 0;
    if (fscanf(f, "iteration=%u", &iter) != 1)
        iter = 0;
    fclose(f);
    return iter;
}

/* CPU work: generate samples, parse a telemetry line, and compute statistics. */
static void process_readings(unsigned iter, double *mean_out, double *stddev_out,
                             uint32_t *crc_out)
{
    double samples[SAMPLE_COUNT];
    unsigned char raw[SAMPLE_COUNT * sizeof(double)];

    for (int i = 0; i < SAMPLE_COUNT; i++) {
        samples[i] = 20.0 + 5.0 * rng_unit() + 0.01 * (double)iter;
        memcpy(raw + i * sizeof(double), &samples[i], sizeof(double));
    }

    char line[128];
    double parsed_sum = 0.0;
    for (int i = 0; i < 8; i++) {
        snprintf(line, sizeof line, "dev=%d;temp=%.2f;hum=%.2f", i, samples[i], 40.0 + i);
        double t = 0.0, h = 0.0;
        int dev = -1;
        if (sscanf(line, "dev=%d;temp=%lf;hum=%lf", &dev, &t, &h) == 3)
            parsed_sum += t + h + dev;
    }

    double sum = 0.0;
    for (int i = 0; i < SAMPLE_COUNT; i++)
        sum += samples[i];
    double mean = sum / SAMPLE_COUNT;

    double var = 0.0;
    for (int i = 0; i < SAMPLE_COUNT; i++) {
        double d = samples[i] - mean;
        var += d * d;
    }
    double stddev = sqrt(var / SAMPLE_COUNT);

    *mean_out = mean + parsed_sum * 0.0;
    *stddev_out = stddev;
    *crc_out = crc32_buf(raw, sizeof raw);
}

int main(void)
{
    struct timespec start;
    clock_gettime(CLOCK_MONOTONIC, &start);

    signal(SIGPIPE, SIG_IGN);

    unsigned iter = read_state_iteration();
    unsigned rotate_counter = 0;

    while (elapsed_seconds(&start) < RUN_SECONDS) {
        iter++;
        rotate_counter++;

        /* 1. Poll child devices over UDP (CoAP-style) and TCP. */
        for (size_t i = 0; i < NUM_CHILDREN; i++) {
            if (elapsed_seconds(&start) >= RUN_SECONDS)
                break;

            uint16_t msgid = (uint16_t)(iter * 17u + (unsigned)i);
            ssize_t reply = coap_status_poll(child_devices[i], msgid);
            int tcp_ok = tcp_probe(child_devices[i]);

            char line[256];
            snprintf(line, sizeof line,
                     "iter=%u child=%s coap_reply=%ld tcp=%s\n",
                     iter, child_devices[i], (long)reply,
                     tcp_ok == 0 ? "open" : "closed");
            append_log(line);
        }

        /* 2. Simple HTTP request to the internal gateway. */
        if (elapsed_seconds(&start) < RUN_SECONDS) {
            struct sockaddr_in addr;
            memset(&addr, 0, sizeof addr);
            addr.sin_family = AF_INET;
            addr.sin_port = htons(HTTP_PORT);
            inet_pton(AF_INET, "192.168.1.1", &addr.sin_addr);

            int status = http_get(&addr, "192.168.1.1", "/status");
            char line[128];
            snprintf(line, sizeof line, "iter=%u internal_http_status=%d\n", iter, status);
            append_log(line);
        }

        /* 3. Resolve and query external hosts (DNS, then HTTP GET on port 80). */
        for (size_t i = 0; i < NUM_EXTERNAL; i++) {
            if (elapsed_seconds(&start) >= RUN_SECONDS)
                break;

            struct sockaddr_in addr;
            char line[256];
            if (resolve_ipv4(external_hosts[i], &addr) != 0) {
                snprintf(line, sizeof line, "iter=%u host=%s dns=fail\n",
                         iter, external_hosts[i]);
                append_log(line);
                continue;
            }

            int status = http_get(&addr, external_hosts[i], "/");
            snprintf(line, sizeof line, "iter=%u host=%s dns=ok http_status=%d\n",
                     iter, external_hosts[i], status);
            append_log(line);
        }

        /* 4. Local processing: parsing, statistics, checksum. */
        double mean = 0.0, stddev = 0.0;
        uint32_t crc = 0;
        process_readings(iter, &mean, &stddev, &crc);

        /* 5. Persist state and rotate the log when it grows large. */
        write_state(iter, crc, mean, stddev);

        if (rotate_counter >= 5) {
            rotate_log_if_large();
            rotate_counter = 0;
        }

        /* 6. Sleep with jitter, never past the run window. */
        if (elapsed_seconds(&start) >= RUN_SECONDS)
            break;

        long span = MAX_SLEEP_MS - MIN_SLEEP_MS;
        long sleep_for = MIN_SLEEP_MS + (long)(rng_next() % (uint64_t)(span + 1));
        double remaining_ms = (RUN_SECONDS - elapsed_seconds(&start)) * 1000.0;
        if ((double)sleep_for > remaining_ms)
            sleep_for = (long)remaining_ms;
        if (sleep_for > 0)
            sleep_ms(sleep_for);
    }

    return 0;
}
