/*
 * fw_monitor.c - OpenWrt telemetry and firmware manifest checker.
 * Build with the OpenWrt toolchain:
 *   gcc -std=c99 -Wall -O2 -o fw_monitor fw_monitor.c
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
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS      120
#define ITER_SLEEP_SEC   5.0
#define NET_TIMEOUT_SEC  3
#define LOG_PATH         "/tmp/fw_telemetry.log"
#define LOG_ROTATED      "/tmp/fw_telemetry.log.1"
#define READINGS_PATH    "/tmp/fw_readings.csv"
#define STATE_PATH       "/tmp/fw_monitor.state"
#define LOG_ROTATE_BYTES 4096
#define HTTP_BUF         1024
#define RESP_BUF         2048

static uint32_t crc32_table[256];
static uint32_t lcg_state;

/* ---------- small utilities ---------- */

static void crc32_init(void)
{
    uint32_t i;
    int k;
    for (i = 0; i < 256; i++) {
        uint32_t c = i;
        for (k = 0; k < 8; k++)
            c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crc32_table[i] = c;
    }
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    size_t i;
    for (i = 0; i < n; i++)
        c = crc32_table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

static uint32_t djb2(const char *s, size_t n)
{
    uint32_t h = 5381;
    size_t i;
    for (i = 0; i < n; i++)
        h = h * 33u + (unsigned char)s[i];
    return h;
}

static uint32_t lcg_next(void)
{
    lcg_state = lcg_state * 1664525u + 1013904223u;
    return lcg_state;
}

static double now_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void sleep_secs(double s)
{
    struct timespec ts;
    if (s <= 0)
        return;
    ts.tv_sec = (time_t)s;
    ts.tv_nsec = (long)((s - (double)ts.tv_sec) * 1e9);
    nanosleep(&ts, NULL);
}

/* ---------- logging (files under /tmp only) ---------- */

static void append_log(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

static void rotate_logs_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_ROTATED);
}

/* ---------- networking with bounded timeouts ---------- */

static void set_socket_timeouts(int fd, int sec)
{
    struct timeval tv;
    tv.tv_sec = sec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Returns a connected TCP fd, or -1 on failure. Never blocks past sec. */
static int connect_timeout(const char *host, const char *port, int sec)
{
    struct addrinfo hints, *res, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai && fd < 0; ai = ai->ai_next) {
        int s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        int flags, rc;
        if (s < 0)
            continue;

        flags = fcntl(s, F_GETFL, 0);
        fcntl(s, F_SETFL, flags | O_NONBLOCK);

        rc = connect(s, ai->ai_addr, ai->ai_addrlen);
        if (rc < 0 && errno == EINPROGRESS) {
            fd_set wfds;
            struct timeval tv;
            tv.tv_sec = sec;
            tv.tv_usec = 0;
            FD_ZERO(&wfds);
            FD_SET(s, &wfds);
            if (select(s + 1, NULL, &wfds, NULL, &tv) == 1) {
                int err = 0;
                socklen_t len = sizeof err;
                getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &len);
                rc = err ? -1 : 0;
            } else {
                rc = -1;
            }
        }

        if (rc == 0) {
            fcntl(s, F_SETFL, flags);
            set_socket_timeouts(s, sec);
            fd = s;
        } else {
            close(s);
        }
    }

    freeaddrinfo(res);
    return fd;
}

static int udp_send(const char *ip, int port, const void *data, size_t len)
{
    struct sockaddr_in sa;
    ssize_t n;
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0)
        return -1;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(s);
        return -1;
    }

    set_socket_timeouts(s, NET_TIMEOUT_SEC);
    n = sendto(s, data, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(s);
    return (n == (ssize_t)len) ? 0 : -1;
}

/* Minimal HTTP/1.0 GET. Returns bytes received, or -1 on failure. */
static long http_get(const char *host, const char *port, const char *path,
                     char *out, size_t outsz)
{
    char req[HTTP_BUF];
    size_t total = 0;
    int n, fd;

    if (outsz == 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\n"
                 "User-Agent: fw-monitor/1.0\r\nConnection: close\r\n\r\n",
                 path, host);
    if (n < 0 || (size_t)n >= sizeof req)
        return -1;

    fd = connect_timeout(host, port, NET_TIMEOUT_SEC);
    if (fd < 0)
        return -1;

    if (send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    while (total < outsz - 1) {
        ssize_t r = recv(fd, out + total, outsz - 1 - total, 0);
        if (r <= 0)
            break;
        total += (size_t)r;
    }
    out[total] = '\0';
    close(fd);
    return (long)total;
}

static int resolve_host(const char *host, char *ipbuf, size_t len)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res)
        return -1;

    sin = (struct sockaddr_in *)res->ai_addr;
    if (!inet_ntop(AF_INET, &sin->sin_addr, ipbuf, (socklen_t)len)) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

/* ---------- network activity ---------- */

static void contact_internal(int iter)
{
    char msg[128];
    char resp[RESP_BUF];
    char line[160];
    int n, fd;
    long hn;

    n = snprintf(msg, sizeof msg, "{\"dev\":\"gw01\",\"seq\":%d}", iter);
    udp_send("172.50.0.1", 5140, msg, (size_t)n);

    fd = connect_timeout("172.50.0.2", "8080", NET_TIMEOUT_SEC);
    if (fd >= 0)
        close(fd);

    hn = http_get("192.168.1.1", "80", "/status", resp, sizeof resp);
    snprintf(line, sizeof line, "%d int http_192.168.1.1=%ld tcp_172.50.0.2=%s\n",
             iter, hn, fd >= 0 ? "open" : "closed");
    append_log(line);
}

static void contact_external(int iter)
{
    static const char *hosts[] = { "www.google.com", "www.bing.com", "example.com" };
    char ip[INET_ADDRSTRLEN];
    char resp[RESP_BUF];
    char line[192];
    size_t i;

    for (i = 0; i < sizeof hosts / sizeof hosts[0]; i++) {
        long n;
        if (resolve_host(hosts[i], ip, sizeof ip) != 0) {
            snprintf(line, sizeof line, "%d ext %s dns=fail\n", iter, hosts[i]);
            append_log(line);
            continue;
        }
        n = http_get(hosts[i], "80", "/", resp, sizeof resp);
        snprintf(line, sizeof line, "%d ext %s %s http=%ld\n",
                 iter, hosts[i], ip, n);
        append_log(line);
    }
}

/* Downloads only the manifest and records whether its contents changed.
 * Never fetches or overwrites firmware images. */
static void check_firmware_manifest(int iter)
{
    char resp[RESP_BUF];
    char line[160];
    char *body;
    uint32_t hash, prev = 0;
    FILE *f;
    long n;

    n = http_get("example.com", "80", "/fw/manifest.json", resp, sizeof resp);
    if (n <= 0) {
        snprintf(line, sizeof line, "%d manifest unavailable\n", iter);
        append_log(line);
        return;
    }

    body = strstr(resp, "\r\n\r\n");
    if (!body)
        return;
    body += 4;

    hash = djb2(body, strlen(body));

    f = fopen(STATE_PATH, "r");
    if (f) {
        unsigned long h = 0;
        if (fscanf(f, "manifest_hash=%lu", &h) == 1)
            prev = (uint32_t)h;
        fclose(f);
    }

    snprintf(line, sizeof line, "%d manifest hash=%08lx %s\n", iter,
             (unsigned long)hash, (prev == hash) ? "unchanged" : "changed");
    append_log(line);

    f = fopen(STATE_PATH, "w");
    if (f) {
        fprintf(f, "manifest_hash=%lu\niteration=%d\n", (unsigned long)hash, iter);
        fclose(f);
    }
}

/* ---------- disk and CPU work ---------- */

static void sensor_work(int iter)
{
    int readings[16];
    double sum = 0.0, sq = 0.0, mean, var;
    unsigned long crc;
    FILE *f;
    int i;

    for (i = 0; i < 16; i++) {
        readings[i] = 2000 + (int)(lcg_next() % 1000);   /* centi-degrees C */
        sum += readings[i];
        sq += (double)readings[i] * (double)readings[i];
    }

    mean = sum / 16.0;
    var = sq / 16.0 - mean * mean;
    crc = crc32_buf((const unsigned char *)readings, sizeof readings);

    f = fopen(READINGS_PATH, "a");
    if (f) {
        fprintf(f, "%d,%.2f,%.2f,%08lx\n", iter, mean / 100.0,
                var / 10000.0, crc);
        fclose(f);
    }
}

/* Reads the readings file back and counts its lines. */
static int readback_readings(void)
{
    FILE *f = fopen(READINGS_PATH, "r");
    char line[128];
    int lines = 0;

    if (!f)
        return -1;
    while (fgets(line, sizeof line, f))
        lines++;
    fclose(f);
    return lines;
}

/* ---------- main loop ---------- */

int main(void)
{
    double deadline = now_sec() + RUN_SECONDS;
    int iter = 0;

    lcg_state = (uint32_t)time(NULL) ^ ((uint32_t)getpid() << 8);
    crc32_init();
    append_log("# fw_monitor start\n");

    while (now_sec() < deadline) {
        char line[160];
        int lines;
        double left;

        iter++;

        rotate_logs_if_needed();
        contact_internal(iter);
        contact_external(iter);
        if (iter % 3 == 1)
            check_firmware_manifest(iter);

        sensor_work(iter);
        lines = readback_readings();
        snprintf(line, sizeof line, "%d readings_lines=%d\n", iter, lines);
        append_log(line);

        if (iter % 6 == 0)
            remove(LOG_ROTATED);
        if (iter % 10 == 0)
            remove(READINGS_PATH);

        left = deadline - now_sec();
        if (left <= 0)
            break;
        sleep_secs(left < ITER_SLEEP_SEC ? left : ITER_SLEEP_SEC);
    }

    append_log("# fw_monitor done\n");
    return 0;
}
