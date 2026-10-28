#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS        120
#define ITER_SLEEP_SEC     10
#define NET_TIMEOUT_MS     800
#define READINGS_PER_ITER  16
#define LOG_PATH           "/tmp/iot_device.log"
#define LOG_BACKUP         "/tmp/iot_device.log.1"
#define READINGS_PATH      "/tmp/iot_readings.csv"
#define STATE_PATH         "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES   4096L
#define READINGS_MAX_BYTES 8192L
#define SYNC_TAIL_BYTES    512L
#define SEED               0xab7bae9561caULL

static uint64_t rng_state;

typedef struct {
    int      iter;
    uint32_t last_crc;
} agent_state_t;

static agent_state_t g_state = { 0, 0 };

/* ---------- small utilities ---------- */

static uint32_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state >> 16);
}

static void now_str(char *out, size_t n)
{
    time_t t = time(NULL);
    struct tm tmv;
    gmtime_r(&t, &tmv);
    strftime(out, n, "%Y-%m-%dT%H:%M:%SZ", &tmv);
}

static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= buf[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void log_line(const char *tag, const char *msg)
{
    char ts[32];
    FILE *f;

    now_str(ts, sizeof ts);
    f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%s [%s] %s\n", ts, tag, msg);
    fclose(f);
}

static void rotate_logs(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size >= LOG_ROTATE_BYTES) {
        remove(LOG_BACKUP);
        rename(LOG_PATH, LOG_BACKUP);
        log_line("INFO", "log rotated");
    }
    if (stat(READINGS_PATH, &st) == 0 && st.st_size >= READINGS_MAX_BYTES)
        remove(READINGS_PATH);
}

/* ---------- state file ---------- */

static void load_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned int crc = 0;
    int iter = 0;

    if (!f)
        return;
    if (fscanf(f, "iter=%d crc=%x", &iter, &crc) == 2) {
        g_state.iter = iter;
        g_state.last_crc = (uint32_t)crc;
    }
    fclose(f);
}

static void save_state(void)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "iter=%d crc=%08x\n", g_state.iter, (unsigned int)g_state.last_crc);
    fclose(f);
}

/* ---------- sensor simulation and CPU work ---------- */

static void sample_and_store(void)
{
    int values[READINGS_PER_ITER];
    long long sum = 0, sumsq = 0;
    int min = 0, max = 0, i;
    char ts[32], line[64], msg[160];
    FILE *f;
    char *buf;
    long sz;
    FILE *rb;
    uint32_t crc;

    now_str(ts, sizeof ts);

    for (i = 0; i < READINGS_PER_ITER; i++) {
        values[i] = 180 + (int)(rng_next() % 141);   /* tenths of a degree, 18.0..32.0 */
        if (i == 0 || values[i] < min) min = values[i];
        if (i == 0 || values[i] > max) max = values[i];
        sum += values[i];
        sumsq += (long long)values[i] * values[i];
    }

    f = fopen(READINGS_PATH, "a");
    if (f) {
        for (i = 0; i < READINGS_PER_ITER; i++) {
            snprintf(line, sizeof line, "%s,%d\n", ts, values[i]);
            fputs(line, f);
        }
        fclose(f);
    }

    /* Read the file back and checksum it. */
    rb = fopen(READINGS_PATH, "rb");
    crc = 0;
    if (rb) {
        fseek(rb, 0, SEEK_END);
        sz = ftell(rb);
        rewind(rb);
        if (sz > 0 && (buf = malloc((size_t)sz)) != NULL) {
            if (fread(buf, 1, (size_t)sz, rb) == (size_t)sz)
                crc = crc32_buf((unsigned char *)buf, (size_t)sz);
            free(buf);
        }
        fclose(rb);
    }
    g_state.last_crc = crc;

    snprintf(msg, sizeof msg,
             "readings n=%d min=%d.%d max=%d.%d mean_x10=%lld var_x10=%lld crc=%08x",
             READINGS_PER_ITER,
             min / 10, min % 10, max / 10, max % 10,
             sum / READINGS_PER_ITER,
             (sumsq / READINGS_PER_ITER) - (sum / READINGS_PER_ITER) * (sum / READINGS_PER_ITER),
             (unsigned int)crc);
    log_line("DATA", msg);
}

/* ---------- networking helpers ---------- */

static void set_sock_timeouts(int fd, int ms)
{
    struct timeval tv;

    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Non-blocking connect bounded by ms. Returns 0 on success, -1 otherwise. */
static int connect_timed(int fd, const struct sockaddr *sa, socklen_t len, int ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, sa, len);
    if (rc != 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) == 1) {
            int err = 0;
            socklen_t el = sizeof err;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return rc;
}

static int make_sin(const char *ip, uint16_t port, struct sockaddr_in *sin)
{
    memset(sin, 0, sizeof *sin);
    sin->sin_family = AF_INET;
    sin->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sin->sin_addr) == 1 ? 0 : -1;
}

static void udp_telemetry(const char *ip, uint16_t port, const char *payload, size_t len)
{
    struct sockaddr_in sin;
    int fd;

    if (make_sin(ip, port, &sin) != 0)
        return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    set_sock_timeouts(fd, NET_TIMEOUT_MS);
    sendto(fd, payload, len, 0, (struct sockaddr *)&sin, sizeof sin);
    close(fd);
}

static void tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sin;
    char msg[96];
    int fd;

    if (make_sin(ip, port, &sin) != 0)
        return;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return;
    set_sock_timeouts(fd, NET_TIMEOUT_MS);
    if (connect_timed(fd, (struct sockaddr *)&sin, sizeof sin, NET_TIMEOUT_MS) == 0)
        snprintf(msg, sizeof msg, "tcp connected %s:%u", ip, (unsigned int)port);
    else
        snprintf(msg, sizeof msg, "tcp unreachable %s:%u", ip, (unsigned int)port);
    log_line("NET", msg);
    close(fd);
}

static void http_get_sin(const struct sockaddr_in *sin, const char *host, const char *path)
{
    char req[256], resp[256], msg[320];
    ssize_t n;
    size_t l;
    int fd;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return;
    set_sock_timeouts(fd, NET_TIMEOUT_MS);
    if (connect_timed(fd, (const struct sockaddr *)sin, sizeof *sin, NET_TIMEOUT_MS) != 0) {
        snprintf(msg, sizeof msg, "http connect failed host=%s", host);
        log_line("WARN", msg);
        close(fd);
        return;
    }

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/1.0\r\nConnection: close\r\n\r\n",
             path, host);
    send(fd, req, strlen(req), 0);

    n = recv(fd, resp, sizeof resp - 1, 0);
    if (n > 0) {
        resp[n] = '\0';
        l = strcspn(resp, "\r\n");
        resp[l] = '\0';
        snprintf(msg, sizeof msg, "http %s -> %s", host, resp);
        log_line("NET", msg);
    } else {
        snprintf(msg, sizeof msg, "http no response host=%s", host);
        log_line("WARN", msg);
    }
    close(fd);
}

static void http_get_ip(const char *ip, const char *path)
{
    struct sockaddr_in sin;

    if (make_sin(ip, 80, &sin) == 0)
        http_get_sin(&sin, ip, path);
}

static void http_get_name(const char *host, const char *path)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in sin;
    int rc;

    /* Resolver timeouts are governed by /etc/resolv.conf on OpenWrt. */
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL) {
        char msg[96];
        snprintf(msg, sizeof msg, "dns lookup failed host=%s", host);
        log_line("WARN", msg);
        if (res)
            freeaddrinfo(res);
        return;
    }
    memcpy(&sin, res->ai_addr, sizeof sin);
    freeaddrinfo(res);
    http_get_sin(&sin, host, path);
}

/* Send the tail of the device log to the collector as a sync payload. */
static void sync_log_tail(void)
{
    FILE *f;
    long sz;
    char buf[SYNC_TAIL_BYTES + 1];
    size_t n;

    f = fopen(LOG_PATH, "rb");
    if (!f)
        return;
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, sz > SYNC_TAIL_BYTES ? sz - SYNC_TAIL_BYTES : 0, SEEK_SET);
    n = fread(buf, 1, SYNC_TAIL_BYTES, f);
    fclose(f);

    if (n > 0)
        udp_telemetry("172.50.0.1", 9999, buf, n);
}

/* ---------- main loop ---------- */

int main(void)
{
    static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
    time_t start = time(NULL);
    size_t i;

    signal(SIGPIPE, SIG_IGN);
    rng_state = SEED ^ (uint64_t)getpid();

    load_state();
    log_line("INFO", "device agent started");

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        char msg[64];

        g_state.iter++;
        snprintf(msg, sizeof msg, "iteration %d", g_state.iter);
        log_line("INFO", msg);

        rotate_logs();
        sample_and_store();

        /* Internal network activity */
        udp_telemetry("172.50.0.1", 9999, "telemetry:v1", 12);
        tcp_probe("172.50.0.2", 8080);
        http_get_ip("192.168.1.1", "/status");

        /* External name resolution and HTTP GET */
        for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++)
            http_get_name(external_hosts[i], "/");

        sync_log_tail();
        save_state();

        if (difftime(time(NULL), start) + ITER_SLEEP_SEC >= RUN_SECONDS)
            break;
        sleep(ITER_SLEEP_SEC);
    }

    /* Let the remaining time elapse so the total run is about RUN_SECONDS. */
    while (difftime(time(NULL), start) < RUN_SECONDS)
        sleep(1);

    log_line("INFO", "device agent stopped");
    save_state();
    return 0;
}
