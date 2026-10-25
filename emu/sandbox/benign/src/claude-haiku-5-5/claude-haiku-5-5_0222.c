/*
 * iot_agent.c - telemetry and firmware-manifest check agent for OpenWrt (musl).
 * Runs for about RUN_SECONDS, then exits with status 0.
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS        120
#define CONNECT_TIMEOUT    2
#define IO_TIMEOUT         2
#define LOOP_SLEEP_SEC     5
#define FW_VERSION         "2.4.1"
#define MANIFEST_PATH      "/tmp/iot_fw_manifest.json"
#define LOG_PATH           "/tmp/iot_telemetry.log"
#define LOG_ROTATE_BYTES   4096
#define READINGS_PATH      "/tmp/iot_readings.csv"
#define STATE_PATH         "/tmp/iot_agent_state.dat"
#define BODY_MAX           2048
#define SAMPLE_COUNT       64

typedef struct {
    double temp_mean;
    double temp_var;
    double load_mean;
    uint32_t crc;
} sample_t;

static time_t g_start;
static unsigned int g_seq = 0;
static char g_body[BODY_MAX];

static int time_left(void)
{
    return RUN_SECONDS - (int)(time(NULL) - g_start);
}

/* ---------- logging (disk) ---------- */

static void rotate_if_needed(void)
{
    struct stat st;
    char rotated[256];

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        snprintf(rotated, sizeof rotated, "%s.1", LOG_PATH);
        remove(rotated);
        rename(LOG_PATH, rotated);
    }
}

static void log_event(const char *tag, const char *msg)
{
    FILE *f;

    rotate_if_needed();
    f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%ld seq=%u [%s] %s\n", (long)time(NULL), g_seq, tag, msg);
    fclose(f);
}

/* ---------- state file (disk, read back) ---------- */

static void load_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    char line[64];

    if (!f)
        return;
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, "seq=", 4) == 0)
            g_seq = (unsigned int)strtoul(line + 4, NULL, 10);
    }
    fclose(f);
}

static void save_state(void)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "seq=%u\nfw=%s\nstart=%ld\n", g_seq, FW_VERSION, (long)g_start);
    fclose(f);
}

/* ---------- readings file (disk, append and read back) ---------- */

static void append_readings(double temp_mean)
{
    FILE *f;
    char line[96];
    char msg[64];
    int lines = 0;

    f = fopen(READINGS_PATH, "a");
    if (f) {
        snprintf(line, sizeof line, "%ld,%u,%.2f\n", (long)time(NULL), g_seq, temp_mean);
        fputs(line, f);
        fclose(f);
    }

    f = fopen(READINGS_PATH, "r");
    if (f) {
        while (fgets(line, sizeof line, f))
            lines++;
        fclose(f);
    }

    snprintf(msg, sizeof msg, "readings_file_lines=%d", lines);
    log_event("disk", msg);
}

/* ---------- local CPU work ---------- */

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void sample_stats(sample_t *out)
{
    double temp[SAMPLE_COUNT];
    double load[SAMPLE_COUNT];
    double sum = 0.0, lsum = 0.0, sq = 0.0;
    double mean;
    uint32_t s = (g_seq * 2654435761u) ^ (uint32_t)time(NULL);
    int i;

    for (i = 0; i < SAMPLE_COUNT; i++) {
        s = s * 1664525u + 1013904223u;
        temp[i] = 18.0 + (double)((s >> 8) % 1500u) / 100.0;
        s = s * 1664525u + 1013904223u;
        load[i] = (double)((s >> 8) % 100u) / 100.0;
    }

    for (i = 0; i < SAMPLE_COUNT; i++) {
        sum += temp[i];
        lsum += load[i];
    }
    mean = sum / SAMPLE_COUNT;
    for (i = 0; i < SAMPLE_COUNT; i++) {
        double d = temp[i] - mean;
        sq += d * d;
    }

    out->temp_mean = mean;
    out->temp_var = sq / SAMPLE_COUNT;
    out->load_mean = lsum / SAMPLE_COUNT;
    out->crc = crc32_buf((const unsigned char *)temp, sizeof temp);
}

/* ---------- networking helpers ---------- */

static void set_io_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = IO_TIMEOUT;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Non-blocking connect bounded by CONNECT_TIMEOUT. Returns fd or -1. */
static int tcp_connect(const char *host, const char *port)
{
    struct addrinfo hints, *res = NULL, *rp;
    int result_fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (rp = res; rp != NULL; rp = rp->ai_next) {
        int fd = socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
        int flags, rc, err = 0;
        socklen_t len = sizeof err;
        fd_set wfds;
        struct timeval tv;

        if (fd < 0)
            continue;

        flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);

        rc = connect(fd, rp->ai_addr, rp->ai_addrlen);
        if (rc < 0 && errno == EINPROGRESS) {
            FD_ZERO(&wfds);
            FD_SET(fd, &wfds);
            tv.tv_sec = CONNECT_TIMEOUT;
            tv.tv_usec = 0;
            if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0) {
                getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
                if (err == 0)
                    rc = 0;
            }
        }

        if (rc == 0) {
            fcntl(fd, F_SETFL, flags);   /* back to blocking; timeouts set below */
            set_io_timeouts(fd);
            result_fd = fd;
            break;
        }
        close(fd);
    }

    freeaddrinfo(res);
    return result_fd;
}

/* Simple HTTP/1.1 GET on port 80. Body is NUL-terminated; returns bytes read or -1. */
static long http_get(const char *host, const char *path, char *body, size_t body_sz)
{
    char req[512];
    size_t total = 0;
    ssize_t n;
    int fd;

    body[0] = '\0';
    fd = tcp_connect(host, "80");
    if (fd < 0)
        return -1;

    snprintf(req, sizeof req,
             "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: iot-agent/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);

    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    while (total < body_sz - 1) {
        n = recv(fd, body + total, body_sz - 1 - total, 0);
        if (n <= 0)
            break;
        total += (size_t)n;
    }
    body[total] = '\0';
    close(fd);
    return (long)total;
}

static void send_udp_telemetry(const char *ip, int port, const char *payload)
{
    struct sockaddr_in dst;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;

    memset(&dst, 0, sizeof dst);
    dst.sin_family = AF_INET;
    dst.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &dst.sin_addr) == 1) {
        set_io_timeouts(fd);
        sendto(fd, payload, strlen(payload), 0,
               (struct sockaddr *)&dst, sizeof dst);
    }
    close(fd);
}

static int resolve_host(const char *host, char *ip_out, size_t ip_sz)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || res == NULL)
        return -1;

    sin = (struct sockaddr_in *)res->ai_addr;
    inet_ntop(AF_INET, &sin->sin_addr, ip_out, (socklen_t)ip_sz);
    freeaddrinfo(res);
    return 0;
}

/* ---------- firmware manifest check (download only, nothing applied) ---------- */

static void check_firmware_manifest(void)
{
    char latest[32];
    char *p, *ver, *end;
    FILE *f;
    long n;

    n = http_get("172.50.0.2", "/fw/manifest.json", g_body, sizeof g_body);
    if (n <= 0) {
        log_event("fw", "manifest unavailable");
        return;
    }

    p = strstr(g_body, "\r\n\r\n");
    if (!p)
        return;
    p += 4;

    /* Only our temporary copy of the manifest in /tmp is written. */
    f = fopen(MANIFEST_PATH, "w");
    if (f) {
        fputs(p, f);
        fclose(f);
    }

    ver = strstr(p, "\"version\"");
    if (!ver)
        return;
    ver = strchr(ver + 9, '"');
    if (!ver)
        return;
    ver++;
    end = strchr(ver, '"');
    if (!end || (size_t)(end - ver) >= sizeof latest)
        return;

    memcpy(latest, ver, (size_t)(end - ver));
    latest[end - ver] = '\0';

    if (strcmp(latest, FW_VERSION) != 0)
        log_event("fw", "newer version listed in manifest (not applied)");
    else
        log_event("fw", "firmware current");
}

/* ---------- main loop ---------- */

int main(void)
{
    static const char *internal_ips[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
    static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};
    char payload[200];
    char msg[160];
    char ip[INET_ADDRSTRLEN];
    sample_t st;
    unsigned int iter = 0;
    size_t i;
    int fd, left, s;

    g_start = time(NULL);
    load_state();

    while (time_left() > 0) {
        iter++;
        g_seq++;

        /* 1. Local CPU work: statistics and checksum */
        sample_stats(&st);
        snprintf(msg, sizeof msg, "temp_mean=%.2f temp_var=%.4f load_mean=%.2f crc=%08lx",
                 st.temp_mean, st.temp_var, st.load_mean, (unsigned long)st.crc);
        log_event("cpu", msg);

        /* 2. Disk: append readings and read them back */
        append_readings(st.temp_mean);

        /* 3. UDP telemetry to internal collector */
        snprintf(payload, sizeof payload, "dev=gw01 fw=%s seq=%u load=%.2f\n",
                 FW_VERSION, g_seq, st.load_mean);
        send_udp_telemetry("172.50.0.1", 9001, payload);

        if (time_left() <= 0)
            break;

        /* 4. Firmware manifest check */
        check_firmware_manifest();

        if (time_left() <= 0)
            break;

        /* 5. Internal TCP connection attempts and simple HTTP requests */
        for (i = 0; i < sizeof internal_ips / sizeof internal_ips[0] && time_left() > 0; i++) {
            fd = tcp_connect(internal_ips[i], "1883");
            snprintf(msg, sizeof msg, "tcp %s:1883 %s", internal_ips[i],
                     fd >= 0 ? "connected" : "unreachable");
            log_event("net", msg);
            if (fd >= 0)
                close(fd);
        }

        if (time_left() > 0) {
            long n = http_get("172.50.0.1", "/api/health", g_body, sizeof g_body);
            snprintf(msg, sizeof msg, "http 172.50.0.1 bytes=%ld", n);
            log_event("net", msg);
        }
        if (time_left() > 0) {
            long n = http_get("192.168.1.1", "/status", g_body, sizeof g_body);
            snprintf(msg, sizeof msg, "http 192.168.1.1 bytes=%ld", n);
            log_event("net", msg);
        }

        /* 6. External hosts: DNS lookup, then HTTP GET on port 80 */
        for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0] && time_left() > 0; i++) {
            if (resolve_host(external_hosts[i], ip, sizeof ip) != 0) {
                snprintf(msg, sizeof msg, "dns %s failed", external_hosts[i]);
                log_event("net", msg);
                continue;
            }
            snprintf(msg, sizeof msg, "dns %s -> %s", external_hosts[i], ip);
            log_event("net", msg);

            {
                long n = http_get(external_hosts[i], "/", g_body, sizeof g_body);
                snprintf(msg, sizeof msg, "http %s bytes=%ld", external_hosts[i], n);
                log_event("net", msg);
            }
        }

        /* 7. Occasionally delete the readings file, persist and verify state */
        if (iter % 6 == 0) {
            remove(READINGS_PATH);
            log_event("disk", "readings file rotated");
        }

        save_state();
        {
            unsigned int before = g_seq;
            load_state();
            if (g_seq != before) {
                log_event("disk", "state read-back mismatch");
                g_seq = before;
            }
        }

        /* 8. Sleep between iterations, never past the run budget */
        left = time_left();
        s = left < LOOP_SLEEP_SEC ? left : LOOP_SLEEP_SEC;
        if (s > 0)
            sleep((unsigned int)s);
    }

    log_event("agent", "run complete");
    save_state();
    return 0;
}
