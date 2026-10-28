/* iot_telemetry.c - benign IoT device telemetry agent (OpenWrt / musl libc) */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define DATA_DIR        "/tmp/iot_telemetry"
#define LOG_PATH        DATA_DIR "/device.log"
#define LOG_ROTATED     DATA_DIR "/device.log.1"
#define READINGS_PATH   DATA_DIR "/readings.csv"
#define STATE_PATH      DATA_DIR "/state.txt"
#define CACHE_PATH      DATA_DIR "/cache.bin"

#define RUN_SECONDS         120
#define IO_TIMEOUT_SEC      2
#define CONNECT_TIMEOUT_SEC 2
#define LOG_ROTATE_BYTES    4096
#define READINGS_MAX_BYTES  4096
#define TELEMETRY_PORT      9000
#define SEED_HEX            "7dd191a4439b"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

/* ---------- small helpers ---------- */

static void log_event(const char *msg)
{
    char ts[32];
    time_t now = time(NULL);
    struct tm tmv;
    FILE *f;

    gmtime_r(&now, &tmv);
    strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%SZ", &tmv);

    f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%s %s\n", ts, msg);
    fclose(f);
}

static size_t read_file(const char *path, char *buf, size_t cap)
{
    FILE *f = fopen(path, "rb");
    size_t n;

    if (!f)
        return 0;
    n = fread(buf, 1, cap, f);
    fclose(f);
    return n;
}

static size_t read_tail(const char *path, char *buf, size_t cap)
{
    FILE *f = fopen(path, "rb");
    long size;
    size_t want, n;

    if (!f)
        return 0;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return 0;
    }
    size = ftell(f);
    want = (size > (long)cap) ? cap : (size_t)size;
    fseek(f, size - (long)want, SEEK_SET);
    n = fread(buf, 1, want, f);
    fclose(f);
    return n;
}

static unsigned long crc32_buf(const unsigned char *p, size_t n)
{
    unsigned long c = 0xFFFFFFFFUL;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        c ^= p[i];
        for (k = 0; k < 8; k++)
            c = (c & 1UL) ? ((c >> 1) ^ 0xEDB88320UL) : (c >> 1);
    }
    return c ^ 0xFFFFFFFFUL;
}

static void pause_interval(time_t start)
{
    long elapsed = (long)difftime(time(NULL), start);
    long left = RUN_SECONDS - elapsed;
    unsigned int nap;

    if (left <= 0)
        return;
    nap = (left < 3) ? (unsigned int)left : (unsigned int)(3 + rand() % 3);
    sleep(nap);
}

/* ---------- local state and files ---------- */

static void load_state(unsigned int *iter)
{
    FILE *f = fopen(STATE_PATH, "r");

    if (!f)
        return;
    if (fscanf(f, "iter=%u", iter) != 1)
        *iter = 0;
    fclose(f);
}

static void save_state(unsigned int iter)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "iter=%u\nseed=%s\n", iter, SEED_HEX);
    fclose(f);
}

static void rotate_files_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_ROTATED);
        rename(LOG_PATH, LOG_ROTATED);
        log_event("log rotated");
    }
    if (stat(READINGS_PATH, &st) == 0 && st.st_size > READINGS_MAX_BYTES) {
        remove(READINGS_PATH);
        log_event("readings file reset");
    }
}

static void record_readings(void)
{
    FILE *f = fopen(READINGS_PATH, "a");
    double t = 18.0 + (rand() % 1500) / 100.0;
    double h = 30.0 + (rand() % 400) / 10.0;
    double p = 1000.0 + (rand() % 300) / 10.0;

    if (!f)
        return;
    fprintf(f, "%ld,%.2f,%.2f,%.1f\n", (long)time(NULL), t, h, p);
    fclose(f);
}

/* Reads readings back, parses temperatures and computes simple statistics. */
static void analyse_readings(void)
{
    static char buf[8192];
    size_t n = read_file(READINGS_PATH, buf, sizeof buf - 1);
    unsigned long crc;
    char *save = NULL, *line;
    double sum = 0.0, sq = 0.0;
    int cnt = 0;
    char msg[160];

    if (n == 0)
        return;
    buf[n] = '\0';
    crc = crc32_buf((unsigned char *)buf, n);  /* before strtok_r modifies buf */

    for (line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        double t;
        if (sscanf(line, "%*ld,%lf", &t) == 1) {
            sum += t;
            sq += t * t;
            cnt++;
        }
    }
    if (cnt > 0) {
        double mean = sum / cnt;
        double var = sq / cnt - mean * mean;
        snprintf(msg, sizeof msg, "stats n=%d mean=%.2f var=%.3f crc=%08lx",
                 cnt, mean, var, crc);
        log_event(msg);
    }
}

static void cache_blob(unsigned int iter)
{
    unsigned char blob[512];
    size_t i;
    FILE *f;

    for (i = 0; i < sizeof blob; i++)
        blob[i] = (unsigned char)(rand() & 0xFF);

    f = fopen(CACHE_PATH, "wb");
    if (f) {
        fwrite(blob, 1, sizeof blob, f);
        fclose(f);
    }
    if (iter % 4 == 0)
        remove(CACHE_PATH);
}

/* ---------- networking (all operations have timeouts) ---------- */

static int connect_nb(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    if (flags < 0)
        return -1;
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, sa, len) != 0) {
        if (errno != EINPROGRESS)
            return -1;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0)
            return -1;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) != 0 || err != 0)
            return -1;
    }
    fcntl(fd, F_SETFL, flags);
    return 0;
}

static int connect_timeout(const char *host, const char *port, int secs)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;
    struct timeval tv;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        int s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s < 0)
            continue;
        if (connect_nb(s, ai->ai_addr, ai->ai_addrlen, secs) == 0) {
            fd = s;
            break;
        }
        close(s);
    }
    freeaddrinfo(res);

    if (fd >= 0) {
        tv.tv_sec = IO_TIMEOUT_SEC;
        tv.tv_usec = 0;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    }
    return fd;
}

static int resolve_host(const char *host)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    rc = getaddrinfo(host, "80", &hints, &res);
    if (res)
        freeaddrinfo(res);
    return rc == 0 ? 0 : -1;
}

static void send_udp(const char *ip, int port, const char *msg)
{
    struct sockaddr_in sa;
    struct timeval tv;
    int s;

    s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((unsigned short)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        tv.tv_sec = IO_TIMEOUT_SEC;
        tv.tv_usec = 0;
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        sendto(s, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof sa);
    }
    close(s);
}

/* Sends a full HTTP request and reads back up to rcap-1 bytes (NUL-terminated). */
static long http_exchange(const char *host, const char *port,
                          const char *req, char *resp, size_t rcap)
{
    int fd = connect_timeout(host, port, CONNECT_TIMEOUT_SEC);
    size_t total = 0, sent = 0, rlen = strlen(req);
    ssize_t n;

    if (fd < 0)
        return -1;

    while (sent < rlen) {
        n = send(fd, req + sent, rlen - sent, 0);
        if (n <= 0) {
            close(fd);
            return -1;
        }
        sent += (size_t)n;
    }

    if (resp && rcap > 0) {
        while (total < rcap - 1) {
            n = recv(fd, resp + total, rcap - 1 - total, 0);
            if (n <= 0)
                break;
            total += (size_t)n;
        }
        resp[total] = '\0';
    }
    close(fd);
    return (long)total;
}

static void build_get(char *out, size_t cap, const char *host, const char *path)
{
    snprintf(out, cap,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);
}

static void sync_log(void)
{
    static char body[1024];
    static char req[1400];
    static char resp[256];
    size_t n = read_tail(LOG_PATH, body, sizeof body - 1);
    long r;

    body[n] = '\0';
    if (snprintf(req, sizeof req,
                 "POST /api/logs HTTP/1.0\r\nHost: %s\r\n"
                 "User-Agent: iot-telemetry/1.0\r\n"
                 "Content-Type: text/plain\r\n"
                 "Content-Length: %lu\r\nConnection: close\r\n\r\n%s",
                 internal_hosts[0], (unsigned long)n, body) >= (int)sizeof req)
        return;

    r = http_exchange(internal_hosts[0], "80", req, resp, sizeof resp);
    log_event(r >= 0 ? "log sync sent" : "log sync skipped (no route)");
}

static void network_round(unsigned int iter)
{
    static char req[512];
    static char resp[256];
    char msg[160];
    size_t i;
    long r;
    int ok_tcp = 0, ok_http = 0;

    /* UDP telemetry to internal endpoints */
    for (i = 0; i < N_INTERNAL; i++) {
        snprintf(msg, sizeof msg,
                 "{\"dev\":\"gw-%02lu\",\"seq\":%u,\"t\":%ld}",
                 (unsigned long)i, iter, (long)time(NULL));
        send_udp(internal_hosts[i], TELEMETRY_PORT, msg);
    }

    /* TCP connection attempt and simple HTTP request to internal endpoints */
    for (i = 0; i < N_INTERNAL; i++) {
        int fd = connect_timeout(internal_hosts[i], "8080", CONNECT_TIMEOUT_SEC);
        if (fd >= 0) {
            ok_tcp++;
            close(fd);
        }
        build_get(req, sizeof req, internal_hosts[i], "/status");
        r = http_exchange(internal_hosts[i], "80", req, resp, sizeof resp);
        if (r > 0)
            ok_http++;
    }
    snprintf(msg, sizeof msg, "internal round tcp_ok=%d http_ok=%d", ok_tcp, ok_http);
    log_event(msg);

    /* DNS lookup then HTTP GET to external hosts */
    for (i = 0; i < N_EXTERNAL; i++) {
        if (resolve_host(external_hosts[i]) != 0) {
            snprintf(msg, sizeof msg, "dns failed host=%s", external_hosts[i]);
            log_event(msg);
            continue;
        }
        build_get(req, sizeof req, external_hosts[i], "/");
        r = http_exchange(external_hosts[i], "80", req, resp, sizeof resp);
        snprintf(msg, sizeof msg, "external host=%s bytes=%ld",
                 external_hosts[i], r);
        log_event(msg);
    }
}

/* ---------- main ---------- */

int main(void)
{
    time_t start = time(NULL);
    unsigned int iter = 0;
    unsigned long long seed = strtoull(SEED_HEX, NULL, 16);

    srand((unsigned int)seed);
    mkdir(DATA_DIR, 0755);  /* EEXIST is expected on later runs */

    load_state(&iter);
    log_event("agent started");

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        iter++;

        rotate_files_if_needed();
        record_readings();
        analyse_readings();
        cache_blob(iter);
        network_round(iter);
        if (iter % 3 == 0)
            sync_log();
        save_state(iter);

        pause_interval(start);
    }

    log_event("agent stopped");
    return 0;
}
