/* iot_telemetry_agent.c - sensor logging and sync agent for an OpenWrt device */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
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
#include <netdb.h>
#include <arpa/inet.h>

#define RUN_SECONDS        120
#define LOOP_SLEEP_SEC     4
#define IO_TIMEOUT_SEC     3
#define LOG_PATH           "/tmp/iot_device.log"
#define LOG_ROTATED        "/tmp/iot_device.log.1"
#define READINGS_PATH      "/tmp/iot_readings.dat"
#define STATE_PATH         "/tmp/iot_state.dat"
#define LOG_MAX_BYTES      4096
#define READINGS_MAX_BYTES 8192
#define READINGS_BUF_SIZE  16384
#define SYNC_TAIL_BYTES    1024
#define READINGS_PER_ITER  16
#define DEVICE_SEED        0xeb4d0e1acf09ULL

static uint64_t rng_state = DEVICE_SEED;

static uint64_t rng_next(void)
{
    rng_state ^= rng_state >> 12;
    rng_state ^= rng_state << 25;
    rng_state ^= rng_state >> 27;
    return rng_state * 2685821657736338717ULL;
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 11) * (1.0 / 9007199254740992.0);
}

static void log_event(const char *fmt, ...)
{
    char ts[32];
    struct tm tmv;
    time_t now = time(NULL);
    va_list ap;
    FILE *f;

    gmtime_r(&now, &tmv);
    strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%SZ", &tmv);

    f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%s ", ts);
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static void rotate_log_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_MAX_BYTES) {
        if (rename(LOG_PATH, LOG_ROTATED) == 0)
            log_event("log rotated");
    }
}

static uint32_t crc32_buf(const unsigned char *p, size_t n, uint32_t crc)
{
    size_t i;
    int k;

    crc = ~crc;
    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void append_readings(unsigned iter)
{
    struct stat st;
    FILE *f;
    int i;

    if (stat(READINGS_PATH, &st) == 0 && st.st_size > READINGS_MAX_BYTES) {
        remove(READINGS_PATH);
        log_event("readings file removed (size limit)");
    }

    f = fopen(READINGS_PATH, "a");
    if (!f)
        return;

    for (i = 0; i < READINGS_PER_ITER; i++) {
        double temp = 20.0 + 15.0 * rng_unit();
        double hum  = 30.0 + 40.0 * rng_unit();
        fprintf(f, "%u,%d,%.2f,%.2f\n", iter, i, temp, hum);
    }
    fclose(f);
}

/* Reads the readings file back, computes statistics and returns its CRC. */
static uint32_t analyze_readings(double *mean, double *var, unsigned *warn)
{
    static unsigned char buf[READINGS_BUF_SIZE + 1];
    FILE *f;
    size_t got;
    char *p;
    unsigned long n = 0;
    double sum = 0.0, sumsq = 0.0;
    uint32_t crc = 0;

    *mean = 0.0;
    *var = 0.0;
    *warn = 0;

    f = fopen(READINGS_PATH, "r");
    if (!f)
        return 0;

    got = fread(buf, 1, READINGS_BUF_SIZE, f);
    fclose(f);
    buf[got] = '\0';

    crc = crc32_buf(buf, got, 0);

    p = (char *)buf;
    while (*p) {
        char *eol = strchr(p, '\n');
        char line[64];
        size_t len;
        unsigned it;
        int idx;
        double t, h;

        if (!eol)
            break;

        len = (size_t)(eol - p);
        if (len >= sizeof line)
            len = sizeof line - 1;
        memcpy(line, p, len);
        line[len] = '\0';

        if (sscanf(line, "%u,%d,%lf,%lf", &it, &idx, &t, &h) == 4) {
            n++;
            sum += t;
            sumsq += t * t;
            if (t > 30.0)
                (*warn)++;
        }
        p = eol + 1;
    }

    if (n > 0) {
        *mean = sum / (double)n;
        *var = sumsq / (double)n - (*mean) * (*mean);
        if (*var < 0.0)
            *var = 0.0;
    }
    return crc;
}

static void load_state(unsigned *iter, uint32_t *crc)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned it, c;

    if (!f)
        return;
    if (fscanf(f, "iter=%u crc=%x", &it, &c) == 2) {
        *iter = it;
        *crc = (uint32_t)c;
    }
    fclose(f);
}

static void save_state(unsigned iter, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "iter=%u crc=%08x\n", iter, (unsigned)crc);
    fclose(f);
}

/* Resolves an IPv4 address (literal or DNS name) for a TCP port. */
static int resolve_ipv4(const char *host, int port, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    char portstr[8];
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(portstr, sizeof portstr, "%d", port);

    rc = getaddrinfo(host, portstr, &hints, &res);
    if (rc != 0 || !res)
        return -1;

    memset(out, 0, sizeof *out);
    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

/* Connects with a bounded wait so an unreachable peer cannot block forever. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    if (connect(fd, sa, len) == 0) {
        err = 0;
    } else if (errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0)
            err = ETIMEDOUT;
        else if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0)
            err = errno;
    } else {
        err = errno;
    }

    fcntl(fd, F_SETFL, flags);
    if (err) {
        errno = err;
        return -1;
    }
    return 0;
}

/* Sends a request and reads up to cap-1 bytes of response. Returns bytes read or -1. */
static long http_exchange(const char *host, int port, const char *req,
                          char *resp, size_t cap)
{
    struct sockaddr_in sa;
    struct timeval tv;
    size_t sent = 0, total = 0, rlen = strlen(req);
    ssize_t n;
    int fd;

    if (resolve_ipv4(host, port, &sa) != 0)
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

    if (connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, IO_TIMEOUT_SEC) != 0) {
        close(fd);
        return -1;
    }

    while (sent < rlen) {
        n = send(fd, req + sent, rlen - sent, 0);
        if (n <= 0) {
            close(fd);
            return -1;
        }
        sent += (size_t)n;
    }

    if (resp && cap > 0) {
        while (total + 1 < cap) {
            n = recv(fd, resp + total, cap - 1 - total, 0);
            if (n <= 0)
                break;
            total += (size_t)n;
        }
        resp[total] = '\0';
    }

    close(fd);
    return (long)total;
}

static void http_get_log(const char *host, const char *path)
{
    char req[512], resp[256];
    long n;

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);

    n = http_exchange(host, 80, req, resp, sizeof resp);
    log_event("http get host=%s path=%s bytes=%ld", host, path, n);
}

static void sync_log(void)
{
    static char body[SYNC_TAIL_BYTES + 1];
    static char req[2048];
    static char resp[512];
    FILE *f;
    long size;
    size_t n;
    int hl;
    long sent;

    f = fopen(LOG_PATH, "rb");
    if (!f)
        return;

    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return;
    }
    size = ftell(f);
    if (size < 0) {
        fclose(f);
        return;
    }
    fseek(f, size > SYNC_TAIL_BYTES ? size - SYNC_TAIL_BYTES : 0, SEEK_SET);
    n = fread(body, 1, SYNC_TAIL_BYTES, f);
    fclose(f);
    body[n] = '\0';

    hl = snprintf(req, sizeof req,
                  "POST /api/sync HTTP/1.0\r\nHost: 172.50.0.1\r\n"
                  "Content-Type: text/plain\r\nContent-Length: %lu\r\n"
                  "Connection: close\r\n\r\n",
                  (unsigned long)n);
    if (hl < 0 || (size_t)hl + n >= sizeof req)
        return;

    memcpy(req + hl, body, n);
    req[hl + n] = '\0';

    sent = http_exchange("172.50.0.1", 80, req, resp, sizeof resp);
    log_event("sync to 172.50.0.1 bytes=%ld", sent);
}

static void send_udp_telemetry(const char *ip, int port, double mean, double var, unsigned iter)
{
    struct sockaddr_in sa;
    char msg[128];
    int fd, n;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    n = snprintf(msg, sizeof msg, "{\"it\":%u,\"mean\":%.2f,\"var\":%.3f}", iter, mean, var);
    if (n > 0)
        sendto(fd, msg, (size_t)n, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static void tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd, rc;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return;

    rc = connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, IO_TIMEOUT_SEC);
    log_event("tcp probe %s:%d %s", ip, port, rc == 0 ? "open" : "closed");
    close(fd);
}

static void external_probe(const char *host)
{
    struct sockaddr_in sa;

    if (resolve_ipv4(host, 80, &sa) != 0) {
        log_event("dns failed host=%s", host);
        return;
    }
    log_event("dns ok host=%s ip=%s", host, inet_ntoa(sa.sin_addr));
    http_get_log(host, "/");
}

int main(void)
{
    time_t start = time(NULL);
    unsigned iter = 0;
    uint32_t last_crc = 0;
    double mean = 0.0, var = 0.0;
    unsigned warn = 0;

    load_state(&iter, &last_crc);
    log_event("agent start seed=eb4d0e1acf09 iter=%u", iter);

    for (;;) {
        long elapsed = (long)(time(NULL) - start);
        long remaining;

        if (elapsed >= RUN_SECONDS)
            break;

        iter++;

        rotate_log_if_needed();
        append_readings(iter);
        last_crc = analyze_readings(&mean, &var, &warn);
        log_event("iter=%u mean=%.2f var=%.3f warn=%u crc=%08x",
                  iter, mean, var, warn, (unsigned)last_crc);
        save_state(iter, last_crc);

        send_udp_telemetry("172.50.0.1", 9999, mean, var, iter);
        tcp_probe("172.50.0.2", 8080);
        http_get_log("192.168.1.1", "/status");

        if (iter % 3 == 0)
            sync_log();

        if (iter % 5 == 0) {
            external_probe("www.google.com");
            external_probe("www.bing.com");
            external_probe("example.com");
        }

        remaining = RUN_SECONDS - (long)(time(NULL) - start);
        if (remaining <= 0)
            break;
        sleep((unsigned)(remaining < LOOP_SLEEP_SEC ? remaining : LOOP_SLEEP_SEC));
    }

    log_event("agent stop iter=%u", iter);
    save_state(iter, last_crc);
    return 0;
}
