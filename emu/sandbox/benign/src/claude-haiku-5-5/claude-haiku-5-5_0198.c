/*
 * iot_agent.c - periodic heartbeat / telemetry agent for an OpenWrt device.
 * Plain C99 with POSIX sockets only. Runs for about 120 seconds, then exits 0.
 */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <signal.h>
#include <math.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS         120.0
#define LOOP_SLEEP_MS      2000L
#define HB_PORT            9000
#define TELEM_PORT         9001
#define HTTP_PORT            80
#define CONNECT_TIMEOUT_MS 1000
#define IO_TIMEOUT_MS       800
#define MAX_MISSED            3
#define LOG_PATH   "/tmp/iot_telemetry.log"
#define LOG_BACKUP "/tmp/iot_telemetry.log.1"
#define STATE_PATH "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES  4096L
#define CLEANUP_EVERY       15u
#define SEED 0xdce5c1603ebbULL
#define DEVICE_ID "owrt-node-dce5c160"

static const char *ctrl_hb_ip   = "172.50.0.1";
static const char *ctrl_tel_ip  = "172.50.0.2";
static const char *local_web_ip = "192.168.1.1";

static const char *ext_hosts[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define EXT_COUNT (sizeof ext_hosts / sizeof ext_hosts[0])

static uint64_t lcg_state = SEED;

static uint32_t lcg_next(void)
{
    lcg_state = lcg_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(lcg_state >> 33);
}

static double now_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    if (ms <= 0)
        return;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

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

static void set_io_timeout(int fd, int ms)
{
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Non-blocking connect with an upper bound on wait time. */
static int tcp_connect_timeout(const struct sockaddr_in *sa, int timeout_ms)
{
    int fd, flags, rc, err;
    fd_set wfds;
    struct timeval tv;
    socklen_t el;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)sa, sizeof *sa);
    if (rc < 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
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
    set_io_timeout(fd, IO_TIMEOUT_MS);
    return fd;
}

/* Sends a simple HTTP/1.1 GET and returns the status code, or -1 on failure. */
static int http_get(const struct sockaddr_in *sa, const char *host, const char *path)
{
    char req[512];
    char buf[256];
    int fd, n, status = -1;
    ssize_t got;

    fd = tcp_connect_timeout(sa, CONNECT_TIMEOUT_MS);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.1\r\nHost: %s\r\n"
                 "User-Agent: owrt-agent/1.0\r\nConnection: close\r\n\r\n",
                 path, host);
    if (n > 0 && (size_t)n < sizeof req &&
        send(fd, req, (size_t)n, 0) == n) {
        got = recv(fd, buf, sizeof buf - 1, 0);
        if (got > 0) {
            buf[got] = '\0';
            if (sscanf(buf, "HTTP/%*d.%*d %d", &status) != 1)
                status = -1;
        }
    }

    close(fd);
    return status;
}

/* Resolves a host name, then performs an HTTP GET on port 80. */
static int fetch_external(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct sockaddr_in sa;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;

    memcpy(&sa, res->ai_addr, sizeof sa);
    freeaddrinfo(res);

    return http_get(&sa, host, "/");
}

/* UDP send, optionally waiting for one reply. Returns bytes received, 0 for
 * send-only success, or -1 on failure. */
static int udp_exchange(const char *ip, int port, const char *msg, size_t len,
                        char *reply, size_t rcap)
{
    struct sockaddr_in sa;
    ssize_t r;
    int fd, rc = -1;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    set_io_timeout(fd, IO_TIMEOUT_MS);

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    if (sendto(fd, msg, len, 0, (struct sockaddr *)&sa, sizeof sa) == (ssize_t)len) {
        if (reply && rcap > 1) {
            r = recvfrom(fd, reply, rcap - 1, 0, NULL, NULL);
            if (r > 0) {
                reply[r] = '\0';
                rc = (int)r;
            }
        } else {
            rc = 0;
        }
    }

    close(fd);
    return rc;
}

static void log_append(const char *line)
{
    struct stat st;
    FILE *f;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_BACKUP);
        rename(LOG_PATH, LOG_BACKUP);
    }

    f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

static long log_count_lines(void)
{
    FILE *f;
    char buf[256];
    long lines = 0;

    f = fopen(LOG_PATH, "r");
    if (!f)
        return 0;
    while (fgets(buf, sizeof buf, f))
        lines++;
    fclose(f);
    return lines;
}

static void state_save(uint32_t seq, uint32_t missed, int link_up)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "seq=%u missed=%u link=%d\n", seq, missed, link_up);
    fclose(f);
}

static void state_load(uint32_t *seq, uint32_t *missed)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned int s = 0, m = 0;

    if (!f)
        return;
    if (fscanf(f, "seq=%u missed=%u", &s, &m) == 2) {
        *seq = s;
        *missed = m;
    }
    fclose(f);
}

/* Simulated sensor readings: simple statistics and a checksum. */
static void process_readings(double *mean_out, double *var_out, uint32_t *crc_out)
{
    double samples[32];
    unsigned char raw[32];
    double sum = 0.0, var = 0.0, mean;
    int i;

    for (i = 0; i < 32; i++) {
        uint32_t v = lcg_next() % 1000u;
        samples[i] = 20.0 + (double)v / 100.0;
        raw[i] = (unsigned char)(v & 0xFFu);
        sum += samples[i];
    }

    mean = sum / 32.0;
    for (i = 0; i < 32; i++) {
        double d = samples[i] - mean;
        var += d * d;
    }
    var /= 32.0;

    *mean_out = mean;
    *var_out = var;
    *crc_out = crc32_buf(raw, sizeof raw);
}

int main(void)
{
    uint32_t seq = 0, missed = 0;
    int link_up = 1;
    unsigned int iter = 0;
    double start, elapsed;
    char line[256], reply[128], telem[256];
    struct sockaddr_in local_web;
    double mean, var;
    uint32_t crc;
    int n, got, status;
    long lines;

    signal(SIGPIPE, SIG_IGN);

    state_load(&seq, &missed);

    memset(&local_web, 0, sizeof local_web);
    local_web.sin_family = AF_INET;
    local_web.sin_port = htons(HTTP_PORT);
    inet_pton(AF_INET, local_web_ip, &local_web.sin_addr);

    start = now_sec();

    while ((elapsed = now_sec() - start) < RUN_SECONDS) {
        iter++;
        seq++;

        /* Heartbeat to controller, tracking missed replies. */
        n = snprintf(line, sizeof line, "HB seq=%u dev=%s t=%ld missed=%u\n",
                     seq, DEVICE_ID, (long)elapsed, missed);
        got = udp_exchange(ctrl_hb_ip, HB_PORT, line, (size_t)n, reply, sizeof reply);
        if (got > 0) {
            missed = 0;
            link_up = 1;
        } else {
            missed++;
            if (missed >= MAX_MISSED)
                link_up = 0;
        }

        /* Telemetry: local statistics sent over UDP and logged to /tmp. */
        process_readings(&mean, &var, &crc);
        n = snprintf(telem, sizeof telem,
                     "TEL seq=%u mean=%.2f var=%.4f crc=%08lx\n",
                     seq, mean, var, (unsigned long)crc);
        udp_exchange(ctrl_tel_ip, TELEM_PORT, telem, (size_t)n, NULL, 0);
        log_append(telem);

        /* TCP connection attempt and simple HTTP request to local gateway. */
        status = http_get(&local_web, local_web_ip, "/status");
        n = snprintf(line, sizeof line, "LOCAL seq=%u http=%d\n", seq, status);
        log_append(line);

        /* External lookup and HTTP GET, rotating through the host list. */
        {
            const char *host = ext_hosts[iter % EXT_COUNT];
            status = fetch_external(host);
            n = snprintf(line, sizeof line, "EXT seq=%u host=%s http=%d\n",
                         seq, host, status);
            log_append(line);
        }

        /* Read back the log to verify it and count entries. */
        lines = log_count_lines();
        n = snprintf(line, sizeof line, "STATE seq=%u lines=%ld link=%d\n",
                     seq, lines, link_up);
        log_append(line);

        state_save(seq, missed, link_up);

        /* Occasional cleanup of the rotated backup. */
        if (iter % CLEANUP_EVERY == 0)
            remove(LOG_BACKUP);

        /* Sleep between iterations, never past the run budget. */
        elapsed = now_sec() - start;
        if (elapsed >= RUN_SECONDS)
            break;
        {
            double remain_ms = (RUN_SECONDS - elapsed) * 1000.0;
            long sleep_for = (remain_ms < (double)LOOP_SLEEP_MS)
                                 ? (long)remain_ms
                                 : LOOP_SLEEP_MS;
            sleep_ms(sleep_for);
        }
    }

    (void)n;
    return 0;
}
