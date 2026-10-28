#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS        120
#define SAMPLES_PER_ITER   32
#define LOG_PATH           "/tmp/iot_readings.log"
#define LOG_ROTATE_PATH    "/tmp/iot_readings.log.1"
#define STATE_PATH         "/tmp/iot_state.txt"
#define LOG_ROTATE_BYTES   (16 * 1024)
#define TAIL_BYTES         1024
#define NET_TIMEOUT_SEC    2
#define TELEMETRY_PORT     9000
#define HTTP_PORT          80
#define TCP_PROBE_PORT     8080
#define DEVICE_ID          "owrt-sensor-01"
#define SEED_HEX           "3868a27116bd"

static const char *internal_udp_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *internal_http_host  = "172.50.0.1";
static const char *internal_tcp_host   = "192.168.1.1";
static const char *external_hosts[]    = { "www.google.com", "www.bing.com", "example.com" };

struct counters {
    unsigned long iterations;
    unsigned long udp_sent;
    unsigned long tcp_ok;
    unsigned long http_ok;
    unsigned long dns_ok;
    unsigned long ext_http_ok;
};

/* ---------- checksum ---------- */

static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= buf[i];
        for (k = 0; k < 8; k++) {
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
        }
    }
    return ~crc;
}

/* ---------- sensor simulation and statistics ---------- */

static void sample_sensor(double base_temp, double *temp, double *hum, int *adc)
{
    double noise_t = ((rand() % 2001) - 1000) / 1000.0;
    double noise_h = ((rand() % 2001) - 1000) / 500.0;

    *temp = base_temp + noise_t * 1.5;
    *hum  = 45.0 + noise_h * 5.0;
    *adc  = 512 + (rand() % 64) - 32;
}

static void compute_stats(const double *v, int n, double *mean, double *variance)
{
    double sum = 0.0, sq = 0.0;
    int i;

    for (i = 0; i < n; i++) {
        sum += v[i];
    }
    *mean = sum / n;

    for (i = 0; i < n; i++) {
        double d = v[i] - *mean;
        sq += d * d;
    }
    *variance = sq / n;
}

/* ---------- local file handling (/tmp only) ---------- */

static void append_log_line(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f) {
        return;
    }
    fputs(line, f);
    fputc('\n', f);
    fclose(f);
}

static void rotate_log_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) != 0) {
        return;
    }
    if (st.st_size < LOG_ROTATE_BYTES) {
        return;
    }
    remove(LOG_ROTATE_PATH);
    rename(LOG_PATH, LOG_ROTATE_PATH);
}

/* Reads back the tail of the log and returns its CRC; counts lines in *lines. */
static uint32_t read_back_tail(unsigned long *lines)
{
    unsigned char buf[TAIL_BYTES];
    FILE *f = fopen(LOG_PATH, "r");
    long size;
    size_t got = 0, i;
    uint32_t crc = 0;

    *lines = 0;
    if (!f) {
        return 0;
    }
    if (fseek(f, 0, SEEK_END) == 0) {
        size = ftell(f);
        long start = size > TAIL_BYTES ? size - TAIL_BYTES : 0;
        fseek(f, start, SEEK_SET);
        got = fread(buf, 1, TAIL_BYTES, f);
        crc = crc32_buf(buf, got);
        for (i = 0; i < got; i++) {
            if (buf[i] == '\n') {
                (*lines)++;
            }
        }
    }
    fclose(f);
    return crc;
}

static void write_state(const struct counters *c, double mean_t, double var_t, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) {
        return;
    }
    fprintf(f, "device=%s\n", DEVICE_ID);
    fprintf(f, "iterations=%lu\n", c->iterations);
    fprintf(f, "udp_sent=%lu\n", c->udp_sent);
    fprintf(f, "tcp_ok=%lu\n", c->tcp_ok);
    fprintf(f, "http_ok=%lu\n", c->http_ok);
    fprintf(f, "dns_ok=%lu\n", c->dns_ok);
    fprintf(f, "ext_http_ok=%lu\n", c->ext_http_ok);
    fprintf(f, "mean_temp=%.3f\n", mean_t);
    fprintf(f, "var_temp=%.3f\n", var_t);
    fprintf(f, "log_tail_crc=%08x\n", (unsigned)crc);
    fclose(f);
}

/* ---------- networking helpers (all with short timeouts) ---------- */

static void set_socket_timeouts(int fd, int sec)
{
    struct timeval tv;
    tv.tv_sec = sec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_with_timeout(int fd, const struct sockaddr *sa, socklen_t len, int sec)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0) {
        return -1;
    }
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t elen = sizeof err;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = sec;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc > 0) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

static int tcp_connect_ipv4(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    set_socket_timeouts(fd, NET_TIMEOUT_SEC);

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return -1;
    }
    if (connect_with_timeout(fd, (struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_SEC) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static int udp_send_ipv4(const char *ip, int port, const char *payload)
{
    struct sockaddr_in sa;
    int fd, rc;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return -1;
    }
    set_socket_timeouts(fd, NET_TIMEOUT_SEC);

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return -1;
    }
    rc = (int)sendto(fd, payload, strlen(payload), 0,
                     (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return rc < 0 ? -1 : 0;
}

/* Sends a minimal HTTP/1.0 GET and reads a small response. Returns bytes read or -1. */
static long http_get(int fd, const char *host, const char *path)
{
    char req[256];
    char resp[512];
    long total = 0;
    ssize_t n;

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: %s\r\nConnection: close\r\n\r\n",
             path, host, DEVICE_ID);

    if (send(fd, req, strlen(req), 0) < 0) {
        return -1;
    }
    while ((n = recv(fd, resp, sizeof resp, 0)) > 0) {
        total += n;
        if (total > 4096) {
            break;
        }
    }
    return total;
}

/* Resolves a host name (via the system resolver, bounded by resolv.conf timeouts)
 * and performs an HTTP GET on port 80. Returns bytes read or -1. */
static long external_http_get(const char *host)
{
    struct addrinfo hints, *res = NULL, *ai;
    long result = -1;
    int rc, fd;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || !res) {
        return -1;
    }

    for (ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) {
            continue;
        }
        set_socket_timeouts(fd, NET_TIMEOUT_SEC);
        if (connect_with_timeout(fd, ai->ai_addr, ai->ai_addrlen, NET_TIMEOUT_SEC) == 0) {
            result = http_get(fd, host, "/");
            close(fd);
            break;
        }
        close(fd);
    }

    freeaddrinfo(res);
    return result;
}

/* ---------- main ---------- */

int main(void)
{
    struct counters cnt;
    uint64_t seed;
    time_t start, now;
    double readings_t[SAMPLES_PER_ITER];
    double readings_h[SAMPLES_PER_ITER];
    double mean_t = 0.0, var_t = 0.0;
    double base_temp = 24.0;
    int i;

    memset(&cnt, 0, sizeof cnt);

    seed = strtoull(SEED_HEX, NULL, 16);
    srand((unsigned)(seed & 0xFFFFFFFFu));
    base_temp += (double)(rand() % 500) / 100.0;

    start = time(NULL);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        char line[256];
        char payload[256];
        uint32_t tail_crc;
        unsigned long tail_lines = 0;
        time_t t_now;
        int adc_last = 0;
        size_t d;

        cnt.iterations++;
        t_now = time(NULL);

        /* Sensor sampling and CPU work: checksums and statistics. */
        for (i = 0; i < SAMPLES_PER_ITER; i++) {
            double h;
            int adc;
            sample_sensor(base_temp, &readings_t[i], &h, &adc);
            readings_h[i] = h;
            adc_last = adc;
        }
        compute_stats(readings_t, SAMPLES_PER_ITER, &mean_t, &var_t);

        snprintf(line, sizeof line, "%ld,%s,%.3f,%.3f,%d",
                 (long)t_now, DEVICE_ID, mean_t, readings_h[SAMPLES_PER_ITER - 1], adc_last);
        {
            uint32_t line_crc = crc32_buf((const unsigned char *)line, strlen(line));
            size_t len = strlen(line);
            snprintf(line + len, sizeof line - len, ",%08x", (unsigned)line_crc);
        }

        /* Local file activity under /tmp. */
        rotate_log_if_needed();
        append_log_line(line);
        tail_crc = read_back_tail(&tail_lines);

        /* Telemetry payload with checksum of the batch. */
        d = 0;
        for (i = 0; i < SAMPLES_PER_ITER; i++) {
            d += (size_t)(readings_t[i] * 100.0) & 0xFF;
        }
        snprintf(payload, sizeof payload,
                 "dev=%s;seq=%lu;t=%ld;temp=%.2f;hum=%.2f;lines=%lu;crc=%08x;sum=%lu",
                 DEVICE_ID, cnt.iterations, (long)t_now, mean_t,
                 readings_h[SAMPLES_PER_ITER - 1], tail_lines,
                 (unsigned)tail_crc, (unsigned long)d);

        /* Internal UDP telemetry. */
        for (i = 0; i < (int)(sizeof internal_udp_hosts / sizeof internal_udp_hosts[0]); i++) {
            if (udp_send_ipv4(internal_udp_hosts[i], TELEMETRY_PORT, payload) == 0) {
                cnt.udp_sent++;
            }
        }

        /* Internal TCP connection attempt. */
        {
            int fd = tcp_connect_ipv4(internal_tcp_host, TCP_PROBE_PORT);
            if (fd >= 0) {
                cnt.tcp_ok++;
                close(fd);
            }
        }

        /* Internal simple HTTP request. */
        {
            int fd = tcp_connect_ipv4(internal_http_host, HTTP_PORT);
            if (fd >= 0) {
                if (http_get(fd, internal_http_host, "/status") > 0) {
                    cnt.http_ok++;
                }
                close(fd);
            }
        }

        /* External hosts: DNS lookup followed by HTTP GET on port 80. */
        for (i = 0; i < (int)(sizeof external_hosts / sizeof external_hosts[0]); i++) {
            long got = external_http_get(external_hosts[i]);
            if (got >= 0) {
                cnt.dns_ok++;
            }
            if (got > 0) {
                cnt.ext_http_ok++;
            }
        }

        write_state(&cnt, mean_t, var_t, tail_crc);

        /* Sleep with seed-derived jitter between iterations. */
        {
            int pause = 4 + (int)(rand() % 3);
            now = time(NULL);
            if (difftime(now, start) + pause >= RUN_SECONDS) {
                int remaining = RUN_SECONDS - (int)difftime(now, start);
                if (remaining > 0) {
                    sleep((unsigned)remaining);
                }
                break;
            }
            sleep((unsigned)pause);
        }
    }

    write_state(&cnt, mean_t, var_t, 0);
    return 0;
}
