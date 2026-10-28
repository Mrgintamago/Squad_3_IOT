#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS       120
#define IO_TIMEOUT_SEC    2
#define CONNECT_TIMEOUT   2
#define TELEMETRY_PORT    5683
#define LOG_PATH          "/tmp/gw_poll.log"
#define READINGS_PATH     "/tmp/gw_readings.csv"
#define STATE_PATH        "/tmp/gw_state.txt"
#define LOG_ROTATE_BYTES  8192
#define READINGS_MAX_LINES 200
#define SEED_STRING       "b2a3fe7144b2"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

static uint64_t rng_state = 0x9E3779B97F4A7C15ULL;

/* ---------- small helpers ---------- */

static uint64_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static unsigned rng_range(unsigned n)
{
    return (unsigned)(rng_next() % n);
}

static void seed_rng(const char *s)
{
    uint64_t h = 1469598103934665603ULL; /* FNV-1a */
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 1099511628211ULL;
    }
    rng_state = h ? h : 0x9E3779B97F4A7C15ULL;
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int k = 0; k < 8; k++)
            crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
    }
    return ~crc;
}

/* ---------- logging and files in /tmp ---------- */

static void rotate_if_big(const char *path, long limit)
{
    struct stat st;
    if (stat(path, &st) == 0 && st.st_size > limit) {
        char old[128];
        snprintf(old, sizeof old, "%s.1", path);
        unlink(old);
        rename(path, old);
    }
}

static void append_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    fputs(text, f);
    fclose(f);
}

static void log_event(const char *fmt, ...)
{
    char msg[256];
    char line[320];
    va_list ap;
    time_t now = time(NULL);
    struct tm tmv;

    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);

    gmtime_r(&now, &tmv);
    strftime(line, 32, "%Y-%m-%dT%H:%M:%SZ ", &tmv);
    strncat(line, msg, sizeof line - strlen(line) - 2);
    strcat(line, "\n");

    rotate_if_big(LOG_PATH, LOG_ROTATE_BYTES);
    append_file(LOG_PATH, line);
}

static unsigned load_state(void)
{
    unsigned iter = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (f) {
        if (fscanf(f, "iterations=%u", &iter) != 1)
            iter = 0;
        fclose(f);
    }
    return iter;
}

static void save_state(unsigned iter)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iterations=%u\nlast_ts=%ld\n", iter, (long)time(NULL));
    fclose(f);
}

/* ---------- readings: statistics and checksums ---------- */

static void do_readings(unsigned iter)
{
    double sum = 0.0, sq = 0.0;
    const int n = 16;
    char line[160];
    FILE *f;
    int lines = 0;
    char scratch[256];

    for (int i = 0; i < n; i++) {
        double v = 20.0 + rng_range(1000) / 100.0;
        sum += v;
        sq += v * v;
    }
    double mean = sum / n;
    double var = sq / n - mean * mean;

    snprintf(line, sizeof line, "%u,%.2f,%.4f\n", iter, mean, var);
    uint32_t crc = crc32_buf((const unsigned char *)line, strlen(line));

    snprintf(scratch, sizeof scratch, "%u,%.2f,%.4f,%08lx\n",
             iter, mean, var, (unsigned long)crc);
    append_file(READINGS_PATH, scratch);

    /* Read back and count to decide whether to rotate */
    f = fopen(READINGS_PATH, "r");
    if (f) {
        while (fgets(scratch, sizeof scratch, f))
            lines++;
        fclose(f);
    }
    if (lines > READINGS_MAX_LINES) {
        unlink(READINGS_PATH "_old");
        rename(READINGS_PATH, READINGS_PATH "_old");
        log_event("readings rotated after %d lines", lines);
    }
}

/* ---------- networking with short timeouts ---------- */

static int connect_timeout(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd, flags, rc, ok = -1;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    if (rc == 0) {
        ok = fd;
    } else if (errno == EINPROGRESS) {
        fd_set wf;
        struct timeval tv;
        int err = 0;
        socklen_t len = sizeof err;

        FD_ZERO(&wf);
        FD_SET(fd, &wf);
        tv.tv_sec = CONNECT_TIMEOUT;
        tv.tv_usec = 0;

        if (select(fd + 1, NULL, &wf, NULL, &tv) > 0 &&
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) == 0 &&
            err == 0) {
            ok = fd;
        }
    }

    if (ok >= 0) {
        fcntl(fd, F_SETFL, flags); /* back to blocking, timeouts handle the rest */
        struct timeval tv = { IO_TIMEOUT_SEC, 0 };
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    } else {
        close(fd);
    }
    return ok;
}

static int tcp_probe(const char *ip, int port)
{
    int fd = connect_timeout(ip, port);
    if (fd < 0)
        return 0;
    close(fd);
    return 1;
}

static void udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, payload, strlen(payload), 0,
               (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static int resolve_host(const char *host, char *out, size_t outlen)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, NULL, &hints, &res);
    if (rc != 0 || !res)
        return -1;

    struct sockaddr_in *sin = (struct sockaddr_in *)res->ai_addr;
    if (!inet_ntop(AF_INET, &sin->sin_addr, out, (socklen_t)outlen)) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

static int http_get(const char *host)
{
    char ip[INET_ADDRSTRLEN];
    char req[256];
    char buf[512];
    int fd, status = -1;
    ssize_t n, r;

    if (resolve_host(host, ip, sizeof ip) != 0)
        return -1;

    fd = connect_timeout(ip, 80);
    if (fd < 0)
        return -1;

    snprintf(req, sizeof req,
             "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: gw-poll/1.0\r\n"
             "Connection: close\r\n\r\n", host);

    n = send(fd, req, strlen(req), 0);
    if (n > 0) {
        r = recv(fd, buf, sizeof buf - 1, 0);
        if (r > 0) {
            buf[r] = '\0';
            if (sscanf(buf, "HTTP/%*s %d", &status) != 1)
                status = -1;
        }
    }
    close(fd);
    return status;
}

/* ---------- gateway polling cycle ---------- */

static void poll_children(unsigned iter)
{
    char payload[128];

    for (size_t i = 0; i < N_INTERNAL; i++) {
        snprintf(payload, sizeof payload,
                 "{\"gw\":\"poll\",\"seq\":%u,\"node\":%u}",
                 iter, (unsigned)i);
        udp_telemetry(internal_hosts[i], payload);

        int up = tcp_probe(internal_hosts[i], 80);
        log_event("child %s tcp80 %s", internal_hosts[i], up ? "open" : "closed");
        sleep_ms(200 + rng_range(300));
    }
}

static void check_external(void)
{
    for (size_t i = 0; i < N_EXTERNAL; i++) {
        char ip[INET_ADDRSTRLEN];
        if (resolve_host(external_hosts[i], ip, sizeof ip) != 0) {
            log_event("dns %s failed", external_hosts[i]);
            continue;
        }
        int status = http_get(external_hosts[i]);
        log_event("http %s ip=%s status=%d", external_hosts[i], ip, status);
        sleep_ms(200 + rng_range(300));
    }
}

/* ---------- main ---------- */

int main(void)
{
    time_t start = time(NULL);
    unsigned iter;

    seed_rng(SEED_STRING);
    iter = load_state();

    log_event("gateway start, prior iterations=%u", iter);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        long elapsed;
        long pause_ms;

        iter++;

        poll_children(iter);
        check_external();
        do_readings(iter);

        if (rng_range(5) == 0) {
            /* occasional cleanup of stale temporary files in /tmp only */
            unlink("/tmp/gw_readings.csv_old.1");
            log_event("maintenance pass at iteration %u", iter);
        }

        save_state(iter);

        elapsed = (long)difftime(time(NULL), start);
        if (elapsed >= RUN_SECONDS)
            break;

        pause_ms = 2000 + (long)rng_range(3000);
        if ((elapsed * 1000 + pause_ms) > RUN_SECONDS * 1000L)
            pause_ms = (RUN_SECONDS - elapsed) * 1000L;
        if (pause_ms > 0)
            sleep_ms(pause_ms);
    }

    save_state(iter);
    log_event("gateway stop after %u iterations", iter);
    return 0;
}
