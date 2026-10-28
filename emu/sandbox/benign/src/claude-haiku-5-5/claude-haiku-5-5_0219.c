/* iot_sync.c - configuration sync and telemetry agent for OpenWrt (musl) */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdarg.h>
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
#define IO_TIMEOUT_SEC   2
#define LOOP_SLEEP_SEC   5
#define READINGS_PER_RUN 64
#define RESP_BUF         1024
#define ROTATE_BYTES     4096L

#define TMP_DIR        "/tmp/iot_sync"
#define CONF_PATH      TMP_DIR "/device.conf"
#define STATE_PATH     TMP_DIR "/state.dat"
#define EVENT_LOG_PATH TMP_DIR "/events.log"
#define READINGS_PATH  TMP_DIR "/readings.csv"

typedef struct {
    char device_id[32];
    unsigned long sync_count;
    long last_sync;
    long server_rev;
} conf_t;

static uint32_t lcg_state;

static double now_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void log_event(const char *fmt, ...)
{
    char ts[32], msg[256];
    va_list ap;
    time_t t = time(NULL);
    FILE *f;

    strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", gmtime(&t));
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);

    f = fopen(EVENT_LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "[%s] %s\n", ts, msg);
    fclose(f);
}

static void rotate_if_big(const char *path)
{
    struct stat st;
    char backup[256];

    if (stat(path, &st) != 0 || st.st_size < ROTATE_BYTES)
        return;
    snprintf(backup, sizeof backup, "%s.1", path);
    remove(backup); /* drop the previous generation */
    rename(path, backup);
}

static int make_v4(struct sockaddr_in *sin, const char *ip, unsigned short port)
{
    memset(sin, 0, sizeof *sin);
    sin->sin_family = AF_INET;
    sin->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sin->sin_addr) == 1 ? 0 : -1;
}

/* Non-blocking connect bounded by 'sec' seconds; returns a blocking fd with timeouts set. */
static int connect_timeout(const struct sockaddr *sa, socklen_t len, int sec)
{
    struct timeval tv;
    fd_set wfds;
    int err = 0, flags, rc, fd;
    socklen_t el = sizeof err;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc < 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = sec;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    tv.tv_sec = sec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

/* Sends a plain GET and copies up to outsz-1 bytes of the response into out. */
static int http_get(const struct sockaddr *sa, socklen_t len, const char *host,
                    const char *path, char *out, size_t outsz)
{
    char req[512];
    size_t total = 0;
    ssize_t r;
    int n, fd;

    out[0] = '\0';
    fd = connect_timeout(sa, len, IO_TIMEOUT_SEC);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: iot-sync/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n < 0 || (size_t)n >= sizeof req || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    while (total < outsz - 1 &&
           (r = recv(fd, out + total, outsz - 1 - total, 0)) > 0)
        total += (size_t)r;
    out[total] = '\0';

    close(fd);
    return (int)total;
}

static void tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sin;
    int fd;

    if (make_v4(&sin, ip, port) != 0)
        return;
    fd = connect_timeout((struct sockaddr *)&sin, sizeof sin, IO_TIMEOUT_SEC);
    if (fd < 0) {
        log_event("tcp %s:%u unreachable", ip, port);
        return;
    }
    log_event("tcp %s:%u connected", ip, port);
    close(fd);
}

static void internal_http(const char *ip, unsigned short port, const char *path)
{
    struct sockaddr_in sin;
    char resp[RESP_BUF];
    int n;

    if (make_v4(&sin, ip, port) != 0)
        return;
    n = http_get((struct sockaddr *)&sin, sizeof sin, ip, path, resp, sizeof resp);
    log_event("http %s:%u%s bytes=%d", ip, port, path, n);
}

static void send_telemetry(unsigned long seq, uint32_t crc)
{
    struct sockaddr_in sin;
    struct timeval tv;
    char buf[128];
    int fd, n;

    if (make_v4(&sin, "172.50.0.1", 9999) != 0)
        return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    n = snprintf(buf, sizeof buf, "TELEM seq=%lu crc=%08lx ts=%ld\n",
                 seq, (unsigned long)crc, (long)time(NULL));
    if (n > 0)
        sendto(fd, buf, (size_t)n, 0, (struct sockaddr *)&sin, sizeof sin);
    close(fd);
}

static void probe_external(const char *host)
{
    struct addrinfo hints, *res = NULL;
    char ip[INET_ADDRSTRLEN] = "?";
    char resp[RESP_BUF];
    int n;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL) {
        log_event("dns failed host=%s", host);
        return;
    }
    inet_ntop(AF_INET, &((struct sockaddr_in *)res->ai_addr)->sin_addr,
              ip, sizeof ip);
    n = http_get(res->ai_addr, res->ai_addrlen, host, "/", resp, sizeof resp);
    log_event("http host=%s ip=%s bytes=%d", host, ip, n);
    freeaddrinfo(res);
}

static void conf_defaults(conf_t *c)
{
    memset(c, 0, sizeof *c);
    strcpy(c->device_id, "gw-0001");
}

static void conf_load(conf_t *c)
{
    char line[128];
    FILE *f;

    conf_defaults(c);
    f = fopen(CONF_PATH, "r");
    if (!f)
        return;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (strncmp(line, "device_id=", 10) == 0)
            snprintf(c->device_id, sizeof c->device_id, "%s", line + 10);
        else if (strncmp(line, "sync_count=", 11) == 0)
            c->sync_count = strtoul(line + 11, NULL, 10);
        else if (strncmp(line, "last_sync=", 10) == 0)
            c->last_sync = strtol(line + 10, NULL, 10);
        else if (strncmp(line, "server_rev=", 11) == 0)
            c->server_rev = strtol(line + 11, NULL, 10);
    }
    fclose(f);
}

/* Write to a temp file and rename, so a partial write never replaces the config. */
static int conf_save(const conf_t *c)
{
    char tmp[256];
    FILE *f;

    snprintf(tmp, sizeof tmp, "%s.tmp", CONF_PATH);
    f = fopen(tmp, "w");
    if (!f)
        return -1;
    fprintf(f, "device_id=%s\nsync_count=%lu\nlast_sync=%ld\nserver_rev=%ld\n",
            c->device_id, c->sync_count, c->last_sync, c->server_rev);
    fclose(f);
    return rename(tmp, CONF_PATH);
}

static void config_sync(conf_t *c)
{
    struct sockaddr_in sin;
    char resp[RESP_BUF], path[128];
    char *p;
    int n;

    if (make_v4(&sin, "192.168.1.1", 80) != 0)
        return;
    snprintf(path, sizeof path, "/api/config?id=%s&rev=%ld",
             c->device_id, c->server_rev);
    n = http_get((struct sockaddr *)&sin, sizeof sin, "192.168.1.1",
                 path, resp, sizeof resp);
    if (n <= 0) {
        log_event("config sync skipped (no server)");
        return;
    }

    p = strstr(resp, "rev=");
    if (p)
        c->server_rev = strtol(p + 4, NULL, 10);
    c->sync_count++;
    c->last_sync = (long)time(NULL);
    if (conf_save(c) != 0)
        log_event("config save failed");
    else
        log_event("config synced count=%lu rev=%ld",
                  c->sync_count, c->server_rev);
}

static unsigned long state_load(void)
{
    unsigned long it = 0;
    FILE *f = fopen(STATE_PATH, "r");

    if (!f)
        return 0;
    if (fscanf(f, "%lu", &it) != 1)
        it = 0;
    fclose(f);
    return it;
}

static void state_save(unsigned long it)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "%lu\n", it);
    fclose(f);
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

static double next_reading(void)
{
    lcg_state = lcg_state * 1664525u + 1013904223u;
    return 20.0 + (double)(lcg_state >> 8) / 16777216.0 * 10.0;
}

/* Generates readings, computes mean/variance and a CRC, and appends a CSV row. */
static uint32_t process_readings(unsigned long iter)
{
    double vals[READINGS_PER_RUN];
    double sum = 0.0, sq = 0.0, mean, var;
    uint32_t crc;
    FILE *f;
    int i;

    for (i = 0; i < READINGS_PER_RUN; i++) {
        vals[i] = next_reading();
        sum += vals[i];
    }
    mean = sum / READINGS_PER_RUN;
    for (i = 0; i < READINGS_PER_RUN; i++)
        sq += (vals[i] - mean) * (vals[i] - mean);
    var = sq / READINGS_PER_RUN;

    crc = crc32_buf((const unsigned char *)vals, sizeof vals);

    rotate_if_big(READINGS_PATH);
    f = fopen(READINGS_PATH, "a");
    if (f) {
        fprintf(f, "%lu,%.3f,%.3f,%08lx\n", iter, mean, var, (unsigned long)crc);
        fclose(f);
    }
    return crc;
}

int main(void)
{
    double start = now_sec();
    conf_t conf;
    unsigned long iter;

    lcg_state = 0xe019163bu;

    mkdir(TMP_DIR, 0700);
    conf_load(&conf);
    iter = state_load();
    log_event("agent start device=%s iter=%lu", conf.device_id, iter);

    while (now_sec() - start < RUN_SECONDS) {
        uint32_t crc;
        double remaining;

        iter++;
        rotate_if_big(EVENT_LOG_PATH);

        crc = process_readings(iter);
        send_telemetry(iter, crc);
        tcp_probe("172.50.0.2", 8080);
        internal_http("172.50.0.1", 80, "/status");
        config_sync(&conf);
        probe_external("www.google.com");
        probe_external("www.bing.com");
        probe_external("example.com");
        state_save(iter);

        remaining = RUN_SECONDS - (now_sec() - start);
        if (remaining <= 0)
            break;
        sleep(remaining < LOOP_SLEEP_SEC ? (unsigned)remaining + 1u
                                         : LOOP_SLEEP_SEC);
    }

    log_event("agent stop iter=%lu", iter);
    return 0;
}
