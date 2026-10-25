#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>
#include <errno.h>
#include <signal.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>

#define RUN_SECONDS          120
#define CONNECT_TIMEOUT_SEC  2
#define IO_TIMEOUT_SEC       2
#define UDP_TELEMETRY_PORT   5683
#define MQTT_PORT            "1883"
#define LOG_ROTATE_BYTES     4096L

#define LOG_FILE        "/tmp/iot_log.txt"
#define LOG_FILE_OLD    "/tmp/iot_log.txt.1"
#define READINGS_FILE   "/tmp/iot_readings.csv"
#define STATE_FILE      "/tmp/iot_state.dat"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    unsigned long count;
    double mean;
    double m2;
    unsigned long bytes_rx;
    unsigned long dns_ok;
    unsigned long dns_fail;
    uint32_t crc;
} Stats;

static Stats g_stats;
static uint32_t lcg_state = 0xC5426C29u;

static uint32_t lcg_next(void)
{
    lcg_state = lcg_state * 1664525u + 1013904223u;
    return lcg_state;
}

static double rand_unit(void)
{
    return (double)(lcg_next() >> 8) / 16777216.0;
}

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (k = 0; k < 8; k++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

static void stats_update(double x)
{
    double delta;

    g_stats.count++;
    delta = x - g_stats.mean;
    g_stats.mean += delta / (double)g_stats.count;
    g_stats.m2 += delta * (x - g_stats.mean);
}

static int tcp_connect_timeout(const struct sockaddr *sa, socklen_t len, int timeout_sec)
{
    int fd, flags, rc, err;
    fd_set wfds;
    struct timeval tv;
    socklen_t elen;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        return -1;
    }

    rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }
        err = 0;
        elen = sizeof err;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    return fd;
}

static int open_conn(const char *host, const char *port)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0) {
        return -1;
    }

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        fd = tcp_connect_timeout(ai->ai_addr, ai->ai_addrlen, CONNECT_TIMEOUT_SEC);
        if (fd >= 0) {
            break;
        }
    }

    freeaddrinfo(res);
    return fd;
}

static void send_udp_telemetry(const char *ip, uint16_t port, const char *payload, size_t len)
{
    struct sockaddr_in sa;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return;
    }

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        sendto(fd, payload, len, 0, (struct sockaddr *)&sa, sizeof sa);
    }
    close(fd);
}

static void tcp_probe(const char *host, const char *port)
{
    int fd = open_conn(host, port);
    if (fd >= 0) {
        close(fd);
    }
}

static void http_get(const char *host)
{
    char req[256];
    char buf[512];
    int n, fd;
    ssize_t r;

    fd = open_conn(host, "80");
    if (fd < 0) {
        g_stats.dns_fail++;
        return;
    }
    g_stats.dns_ok++;

    n = snprintf(req, sizeof req,
                 "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: sensor-node/1.0\r\nConnection: close\r\n\r\n",
                 host);
    if (n > 0 && (size_t)n < sizeof req) {
        send(fd, req, (size_t)n, 0);
    }

    r = recv(fd, buf, sizeof buf, 0);
    if (r > 0) {
        g_stats.bytes_rx += (unsigned long)r;
        g_stats.crc ^= crc32_buf((const unsigned char *)buf, (size_t)r);
    }

    close(fd);
}

static void append_log_line(const char *line)
{
    FILE *fp;
    struct stat sb;

    if (stat(LOG_FILE, &sb) == 0 && sb.st_size > LOG_ROTATE_BYTES) {
        rename(LOG_FILE, LOG_FILE_OLD);
    }

    fp = fopen(LOG_FILE, "a");
    if (fp != NULL) {
        fputs(line, fp);
        fclose(fp);
    }
}

static void append_reading(long ts, double temp, double hum)
{
    FILE *fp = fopen(READINGS_FILE, "a");
    if (fp != NULL) {
        fprintf(fp, "%ld,%.2f,%.2f\n", ts, temp, hum);
        fclose(fp);
    }
}

static void write_state(int iter)
{
    FILE *fp = fopen(STATE_FILE, "w");
    if (fp != NULL) {
        fprintf(fp, "iteration=%d\ncount=%lu\nmean=%.3f\ncrc=%08lx\n",
                iter, g_stats.count, g_stats.mean, (unsigned long)g_stats.crc);
        fclose(fp);
    }
}

static void read_back_readings(void)
{
    FILE *fp;
    char line[128];
    unsigned long lines = 0;
    double temp_sum = 0.0;
    long ts;
    double t, h;

    fp = fopen(READINGS_FILE, "r");
    if (fp == NULL) {
        return;
    }

    while (fgets(line, sizeof line, fp) != NULL) {
        if (sscanf(line, "%ld,%lf,%lf", &ts, &t, &h) == 3) {
            temp_sum += t;
            lines++;
        }
    }
    fclose(fp);

    if (lines > 0) {
        g_stats.crc ^= (uint32_t)(lines * 2654435761u);
        g_stats.crc ^= (uint32_t)((long)(temp_sum * 100.0));
    }
}

int main(void)
{
    time_t start;
    int iter = 0;
    char line[160];
    unsigned char crc_src[160];
    double temp, hum, smooth_temp = 22.0, smooth_hum = 45.0;
    long now;
    size_t i;
    size_t n;
    char payload[64];
    int plen;

    signal(SIGPIPE, SIG_IGN);

    lcg_state ^= (uint32_t)time(NULL);
    start = time(NULL);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        iter++;
        now = (long)time(NULL);

        /* Simulated sensors with exponential smoothing */
        temp = 20.0 + 5.0 * rand_unit();
        hum = 40.0 + 20.0 * rand_unit();
        smooth_temp = 0.8 * smooth_temp + 0.2 * temp;
        smooth_hum = 0.8 * smooth_hum + 0.2 * hum;

        stats_update(smooth_temp);

        /* Local logging and checksums */
        snprintf(line, sizeof line, "%ld,T=%.2f,H=%.2f,n=%d\n", now, smooth_temp, smooth_hum, iter);
        append_log_line(line);
        append_reading(now, smooth_temp, smooth_hum);

        n = strlen(line);
        for (i = 0; i < n && i < sizeof crc_src; i++) {
            crc_src[i] = (unsigned char)line[i];
        }
        g_stats.crc ^= crc32_buf(crc_src, n);

        /* Periodic UDP telemetry to internal collectors */
        if (iter % 3 == 0) {
            plen = snprintf(payload, sizeof payload, "{\"t\":%.2f,\"h\":%.2f,\"seq\":%d}",
                            smooth_temp, smooth_hum, iter);
            if (plen > 0) {
                for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
                    send_udp_telemetry(internal_hosts[i], UDP_TELEMETRY_PORT,
                                       payload, (size_t)plen);
                }
            }
        }

        /* Periodic TCP connection attempts and HTTP requests to internal hosts */
        if (iter % 4 == 0) {
            for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
                tcp_probe(internal_hosts[i], MQTT_PORT);
            }
        }
        if (iter % 5 == 0) {
            for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
                http_get(internal_hosts[i]);
            }
        }

        /* Periodic DNS resolution and HTTP GET to external hosts */
        if (iter % 6 == 0) {
            for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
                http_get(external_hosts[i]);
            }
        }

        /* Disk housekeeping */
        if (iter % 7 == 0) {
            write_state(iter);
            read_back_readings();
        }
        if (iter % 20 == 0) {
            remove(LOG_FILE_OLD);
        }
        if (iter % 30 == 0) {
            remove(READINGS_FILE);
        }

        /* Pause between iterations: 1 to 2 seconds */
        sleep(1 + (unsigned int)(lcg_next() % 2u));
    }

    write_state(iter);
    return 0;
}
