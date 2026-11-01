/*
 * iot_sync.c - periodic configuration sync and telemetry agent for an
 * OpenWrt-based sensor node. Runs for about 120 seconds, then exits with 0.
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
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS       120L
#define LOOP_SLEEP_SEC    5L
#define CONF_PATH         "/tmp/iot_sync.conf"
#define CONF_TMP_PATH     "/tmp/iot_sync.conf.tmp"
#define LOG_PATH          "/tmp/iot_agent.log"
#define LOG_OLD_PATH      "/tmp/iot_agent.log.1"
#define READINGS_PATH     "/tmp/iot_readings.csv"
#define READINGS_OLD_PATH "/tmp/iot_readings.csv.1"
#define LOG_ROTATE_BYTES  4096L
#define READINGS_ROTATE   8192L
#define NUM_SAMPLES       256
#define HTTP_BUF          1024
#define CONF_MAX          16

struct kv {
    char key[32];
    char val[64];
};

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

/* Append one line to the agent log, rotating it when it grows too large. */
static void log_line(const char *msg)
{
    long size;
    FILE *f = fopen(LOG_PATH, "a+");

    if (!f)
        return;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    if (size > LOG_ROTATE_BYTES) {
        fclose(f);
        unlink(LOG_OLD_PATH);
        rename(LOG_PATH, LOG_OLD_PATH);
        f = fopen(LOG_PATH, "a");
        if (!f)
            return;
    }
    fprintf(f, "%ld %s\n", (long)time(NULL), msg);
    fclose(f);
}

/* Standard reflected CRC-32 (polynomial 0xEDB88320). */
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

/* Generate synthetic readings and compute mean, variance and checksum. */
static void cpu_work(double *mean_out, double *var_out, uint32_t *crc_out)
{
    double samples[NUM_SAMPLES];
    double sum = 0.0, sq = 0.0;
    int i;

    for (i = 0; i < NUM_SAMPLES; i++) {
        samples[i] = 20.0 + (rand() % 1000) / 100.0;
        sum += samples[i];
    }
    *mean_out = sum / NUM_SAMPLES;

    for (i = 0; i < NUM_SAMPLES; i++) {
        double d = samples[i] - *mean_out;
        sq += d * d;
    }
    *var_out = sq / NUM_SAMPLES;
    *crc_out = crc32_buf((const unsigned char *)samples, sizeof samples);
}

/* Append a reading to the CSV in /tmp, rotate if large, and count lines. */
static long disk_work(double mean, double var, uint32_t crc, int iter)
{
    char line[128];
    long lines = 0;
    long size;
    FILE *f = fopen(READINGS_PATH, "a+");

    if (!f)
        return -1;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    if (size > READINGS_ROTATE) {
        fclose(f);
        unlink(READINGS_OLD_PATH);
        rename(READINGS_PATH, READINGS_OLD_PATH);
        f = fopen(READINGS_PATH, "a+");
        if (!f)
            return -1;
    }
    fprintf(f, "%d,%.3f,%.3f,%08lx\n", iter, mean, var, (unsigned long)crc);
    rewind(f);
    while (fgets(line, sizeof line, f))
        lines++;
    fclose(f);
    return lines;
}

static int conf_set(struct kv *t, int *n, const char *key, const char *val)
{
    int i;

    for (i = 0; i < *n; i++) {
        if (strcmp(t[i].key, key) == 0) {
            snprintf(t[i].val, sizeof t[i].val, "%s", val);
            return 0;
        }
    }
    if (*n >= CONF_MAX)
        return -1;
    snprintf(t[*n].key, sizeof t[*n].key, "%s", key);
    snprintf(t[*n].val, sizeof t[*n].val, "%s", val);
    (*n)++;
    return 0;
}

/* Read the config, update sync fields, and write it back atomically. */
static void config_sync(double mean, long lines, const char *remote)
{
    struct kv table[CONF_MAX];
    char buf[160], val[64];
    int n = 0, i;
    long count = 0;
    FILE *f, *out;

    f = fopen(CONF_PATH, "r");
    if (f) {
        while (fgets(buf, sizeof buf, f)) {
            char *eq = strchr(buf, '=');
            char *nl;

            if (!eq)
                continue;
            *eq = '\0';
            nl = strchr(eq + 1, '\n');
            if (nl)
                *nl = '\0';
            conf_set(table, &n, buf, eq + 1);
        }
        fclose(f);
    }

    for (i = 0; i < n; i++) {
        if (strcmp(table[i].key, "sync_count") == 0)
            count = atol(table[i].val);
    }
    count++;

    snprintf(val, sizeof val, "%ld", count);
    conf_set(table, &n, "sync_count", val);
    snprintf(val, sizeof val, "%ld", (long)time(NULL));
    conf_set(table, &n, "last_sync", val);
    snprintf(val, sizeof val, "%.3f", mean);
    conf_set(table, &n, "avg_value", val);
    snprintf(val, sizeof val, "%ld", lines);
    conf_set(table, &n, "reading_lines", val);
    conf_set(table, &n, "remote_bytes", remote);

    out = fopen(CONF_TMP_PATH, "w");
    if (!out)
        return;
    for (i = 0; i < n; i++)
        fprintf(out, "%s=%s\n", table[i].key, table[i].val);
    fclose(out);
    rename(CONF_TMP_PATH, CONF_PATH);
}

/* Connect with a bounded wait; returns a blocking socket or -1. */
static int connect_timeout(const struct sockaddr *sa, socklen_t len, int secs)
{
    int fd, flags, rc, err;
    fd_set wfds;
    struct timeval tv;
    socklen_t el;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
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
        err = 0;
        el = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    tv.tv_sec = secs;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

/* Resolve a host (DNS lookup for names, direct for IPv4 literals) and connect. */
static int resolve_connect(const char *host, const char *port, int secs)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai && fd < 0; ai = ai->ai_next)
        fd = connect_timeout(ai->ai_addr, ai->ai_addrlen, secs);

    freeaddrinfo(res);
    return fd;
}

/* Simple HTTP/1.0 GET; returns number of response bytes stored, or -1. */
static long http_get(const char *host, const char *path, char *buf, size_t buflen)
{
    char req[256];
    size_t got = 0;
    ssize_t r;
    int fd;

    if (buflen == 0)
        return -1;

    fd = resolve_connect(host, "80", 3);
    if (fd < 0)
        return -1;

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-sync/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);
    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    while (got < buflen - 1) {
        r = recv(fd, buf + got, buflen - 1 - got, 0);
        if (r <= 0)
            break;
        got += (size_t)r;
    }
    buf[got] = '\0';
    close(fd);
    return (long)got;
}

/* Fire-and-forget UDP telemetry datagram. */
static void udp_send(const char *ip, unsigned short port, const char *msg)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/* Short TCP connection attempt; the result is not used. */
static void tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;
    fd = connect_timeout((struct sockaddr *)&sa, sizeof sa, 2);
    if (fd >= 0)
        close(fd);
}

/* One round of network activity; returns bytes of config fetched from the server. */
static long network_round(int iter, char *buf, size_t blen)
{
    char msg[96];
    long remote, got;
    size_t i;

    for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
        snprintf(msg, sizeof msg, "{\"iter\":%d,\"node\":\"%s\"}", iter, internal_hosts[i]);
        udp_send(internal_hosts[i], 9000, msg);
        tcp_probe(internal_hosts[i], 8080);
    }

    remote = http_get("172.50.0.2", "/api/config", buf, blen);
    http_get("172.50.0.1", "/status", buf, blen);
    http_get("192.168.1.1", "/", buf, blen);

    for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
        got = http_get(external_hosts[i], "/", buf, blen);
        snprintf(msg, sizeof msg, "ext %s bytes=%ld", external_hosts[i], got);
        log_line(msg);
    }
    return remote;
}

int main(void)
{
    time_t start = time(NULL);
    char resp[HTTP_BUF];
    char remote_s[32];
    char msg[128];
    int iter = 0;

    srand((unsigned)start ^ 0x1d56abe1u);

    for (;;) {
        long remaining = RUN_SECONDS - (long)(time(NULL) - start);
        double mean, var;
        uint32_t crc;
        long lines, remote;

        if (remaining <= 0)
            break;

        iter++;
        cpu_work(&mean, &var, &crc);
        lines = disk_work(mean, var, crc, iter);
        remote = network_round(iter, resp, sizeof resp);

        snprintf(remote_s, sizeof remote_s, "%ld", remote);
        config_sync(mean, lines, remote_s);

        snprintf(msg, sizeof msg, "iter=%d mean=%.3f var=%.3f crc=%08lx",
                 iter, mean, var, (unsigned long)crc);
        log_line(msg);

        sleep((unsigned int)(remaining < LOOP_SLEEP_SEC ? remaining : LOOP_SLEEP_SEC));
    }

    return 0;
}
