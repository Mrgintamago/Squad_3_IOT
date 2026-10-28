/*
 * iot_agent.c - periodic maintenance task for an OpenWrt-based IoT device.
 * Checks for a firmware manifest, sends telemetry, keeps sensor logs in /tmp,
 * and runs for about RUN_SECONDS before exiting.
 */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS           120
#define CONNECT_TIMEOUT_SEC   2
#define IO_TIMEOUT_SEC        2
#define HTTP_MAX_BYTES        4096
#define READ_BUF_BYTES        16384
#define READINGS_MAX          64
#define LOG_ROTATE_BYTES      4096
#define TELEMETRY_PORT        9001

#define LOG_PATH              "/tmp/iotdev_agent.log"
#define LOG_ROTATED           "/tmp/iotdev_agent.log.1"
#define READINGS_PATH         "/tmp/iotdev_readings.csv"
#define READINGS_OLD          "/tmp/iotdev_readings.csv.old"
#define STATE_PATH            "/tmp/iotdev_state.cfg"

#define DEVICE_SEED           "793a4d942f1b"
#define FW_VERSION            "1.4.2"
#define MANIFEST_HOST         "172.50.0.1"
#define MANIFEST_PATH         "/firmware/manifest.json"

static const char *internal_hosts[] = {
    "172.50.0.1",
    "172.50.0.2",
    "192.168.1.1"
};
#define NUM_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))

static const char *external_hosts[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define NUM_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

static unsigned long long g_rng = 1;

static unsigned long long rng_next(void)
{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 7;
    g_rng ^= g_rng << 17;
    return g_rng;
}

static unsigned long long fnv1a64(const char *s)
{
    unsigned long long h = 1469598103934665603ULL;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 1099511628211ULL;
    }
    return h ? h : 1;
}

static unsigned long crc32_buf(const unsigned char *p, size_t n)
{
    unsigned long c = 0xFFFFFFFFUL;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        c ^= p[i];
        for (k = 0; k < 8; k++)
            c = (c & 1) ? (c >> 1) ^ 0xEDB88320UL : (c >> 1);
    }
    return c ^ 0xFFFFFFFFUL;
}

static void log_line(const char *fmt, ...)
{
    FILE *f = fopen(LOG_PATH, "a");
    char ts[24];
    time_t now = time(NULL);
    va_list ap;

    if (!f)
        return;

    strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", localtime(&now));
    fprintf(f, "[%s] ", ts);
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static int deadline_hit(time_t start)
{
    return (time(NULL) - start) >= RUN_SECONDS;
}

/* Non-blocking connect with a timeout. Returns a blocking socket or -1. */
static int try_connect(const struct addrinfo *ai, int timeout_sec)
{
    int fd, flags, rc, err = 0;
    socklen_t len = sizeof err;
    struct timeval tv;
    fd_set wfds;

    fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
    if (rc < 0) {
        if (errno != EINPROGRESS)
            goto fail;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0)
            goto fail;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0 || err)
            goto fail;
    }

    fcntl(fd, F_SETFL, flags);
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;

fail:
    close(fd);
    return -1;
}

/* Resolves a name or literal address and connects with a timeout. */
static int connect_to(const char *host, unsigned short port)
{
    struct addrinfo hints, *res = NULL, *ai;
    char portstr[8];
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(portstr, sizeof portstr, "%u", (unsigned)port);

    if (getaddrinfo(host, portstr, &hints, &res) != 0 || !res)
        return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        fd = try_connect(ai, CONNECT_TIMEOUT_SEC);
        if (fd >= 0)
            break;
    }
    freeaddrinfo(res);
    return fd;
}

/* DNS lookup only. Writes the first IPv4 address into ip. */
static int resolve_ipv4(const char *host, char *ip, size_t ipsz)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;
    int ok = 0;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, NULL, &hints, &res) == 0 && res) {
        sin = (struct sockaddr_in *)res->ai_addr;
        if (inet_ntop(AF_INET, &sin->sin_addr, ip, ipsz))
            ok = 1;
    }
    if (res)
        freeaddrinfo(res);
    return ok;
}

/* Simple HTTP/1.1 GET. Returns bytes read into out, or -1 on failure. */
static int http_get(const char *ip, const char *host, unsigned short port,
                    const char *path, char *out, size_t outsz)
{
    char req[512];
    int n, fd;
    size_t sent = 0, total = 0;

    fd = connect_to(ip, port);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: iotdev/1.4\r\n"
                 "Accept: */*\r\nConnection: close\r\n\r\n",
                 path, host);
    if (n < 0 || (size_t)n >= sizeof req) {
        close(fd);
        return -1;
    }

    while (sent < (size_t)n) {
        ssize_t w = send(fd, req + sent, (size_t)n - sent, 0);
        if (w <= 0) {
            close(fd);
            return -1;
        }
        sent += (size_t)w;
    }

    if (out && outsz) {
        while (total < outsz - 1) {
            ssize_t r = recv(fd, out + total, outsz - 1 - total, 0);
            if (r <= 0)
                break;
            total += (size_t)r;
        }
        out[total] = '\0';
    }

    close(fd);
    return (int)total;
}

static void tcp_probe(const char *ip, unsigned short port)
{
    int fd = connect_to(ip, port);
    if (fd >= 0)
        close(fd);
}

static void send_udp(const char *ip, unsigned short port,
                     const char *payload, size_t len)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, payload, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/* Downloads only the manifest and compares its version. Never writes firmware. */
static void check_manifest(void)
{
    static char body[HTTP_MAX_BYTES];
    char ver[32] = "";
    const char *p;
    int n;

    n = http_get(MANIFEST_HOST, MANIFEST_HOST, 80, MANIFEST_PATH,
                 body, sizeof body);
    if (n <= 0) {
        log_line("manifest: no response from %s", MANIFEST_HOST);
        return;
    }

    p = strstr(body, "\"version\"");
    if (p && sscanf(p, "\"version\"%*[ :\t]\"%31[^\"]\"", ver) == 1 && ver[0]) {
        if (strcmp(ver, FW_VERSION) != 0)
            log_line("manifest: version %s available (installed %s), not downloaded",
                     ver, FW_VERSION);
        else
            log_line("manifest: up to date (%s)", FW_VERSION);
    } else {
        log_line("manifest: version field not found");
    }
}

static void append_reading(unsigned long seq, double temp, double hum)
{
    FILE *f = fopen(READINGS_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%lu,%.2f,%.2f\n", seq, temp, hum);
    fclose(f);
}

/* Reads the readings file back, computes statistics and a checksum,
 * and rotates the file when it grows past READINGS_MAX lines. */
static void analyze_readings(void)
{
    static char rbuf[READ_BUF_BYTES];
    FILE *f = fopen(READINGS_PATH, "r");
    size_t n, count = 0, lines = 0;
    double sum = 0.0, sumsq = 0.0, mn = 0.0, mx = 0.0;
    unsigned long crc;
    char *line, *nl;

    if (!f)
        return;

    n = fread(rbuf, 1, sizeof rbuf - 1, f);
    fclose(f);
    rbuf[n] = '\0';
    crc = crc32_buf((unsigned char *)rbuf, n);

    line = rbuf;
    while (line && *line) {
        unsigned long seq = 0;
        double t = 0.0, h = 0.0;

        nl = strchr(line, '\n');
        if (nl)
            *nl = '\0';
        lines++;

        if (sscanf(line, "%lu,%lf,%lf", &seq, &t, &h) == 3) {
            if (count == 0 || t < mn)
                mn = t;
            if (count == 0 || t > mx)
                mx = t;
            sum += t;
            sumsq += t * t;
            count++;
        }
        line = nl ? nl + 1 : NULL;
    }

    if (count) {
        double mean = sum / (double)count;
        double var = sumsq / (double)count - mean * mean;
        if (var < 0.0)
            var = 0.0;
        log_line("readings: lines=%lu valid=%lu mean=%.3f var=%.3f min=%.2f max=%.2f crc=%08lx",
                 (unsigned long)lines, (unsigned long)count, mean, var, mn, mx, crc);
    }

    if (lines > READINGS_MAX) {
        unlink(READINGS_OLD);
        if (rename(READINGS_PATH, READINGS_OLD) == 0)
            log_line("readings: rotated after %lu lines", (unsigned long)lines);
    }
}

static void rotate_log(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        if (rename(LOG_PATH, LOG_ROTATED) == 0)
            log_line("log: rotated (%ld bytes)", (long)st.st_size);
    }
    if (rng_next() % 3 == 0)
        unlink(LOG_ROTATED);
}

static unsigned long load_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    char key[32];
    unsigned long val, iter = 0;

    if (!f)
        return 0;

    while (fscanf(f, " %31[^=]=%lu", key, &val) == 2) {
        if (strcmp(key, "iteration") == 0)
            iter = val;
    }
    fclose(f);
    return iter;
}

static void save_state(unsigned long iter)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "seed=%s\niteration=%lu\nfw=%s\n", DEVICE_SEED, iter, FW_VERSION);
    fclose(f);
}

/* Simple CPU work over the telemetry payload. */
static unsigned long long cpu_work(const char *buf, size_t n)
{
    unsigned long long acc = 0;
    size_t k;

    if (n == 0)
        return 0;
    for (k = 0; k < 20000; k++)
        acc = acc * 1315423911ULL + (unsigned char)buf[k % n] + k;
    return acc;
}

int main(void)
{
    const time_t start = time(NULL);
    unsigned long iteration;
    unsigned long long seed_hash = fnv1a64(DEVICE_SEED);
    char ip[INET_ADDRSTRLEN];
    char resp[HTTP_MAX_BYTES];
    char payload[128];
    size_t i;

    signal(SIGPIPE, SIG_IGN);
    g_rng = seed_hash;
    iteration = load_state();
    log_line("agent start seed=%s iteration=%lu", DEVICE_SEED, iteration);

    for (;;) {
        double temp, hum;
        unsigned long long acc;
        time_t left;
        unsigned nap;

        if (deadline_hit(start))
            break;
        iteration++;

        check_manifest();

        temp = 20.0 + (double)(rng_next() % 1000) / 100.0;
        hum = 40.0 + (double)(rng_next() % 2000) / 100.0;
        snprintf(payload, sizeof payload, "dev=%s seq=%lu t=%.2f h=%.2f",
                 DEVICE_SEED, iteration, temp, hum);

        /* Internal devices: UDP telemetry, TCP probe, simple HTTP GET */
        for (i = 0; i < NUM_INTERNAL && !deadline_hit(start); i++) {
            send_udp(internal_hosts[i], TELEMETRY_PORT,
                     payload, strlen(payload));
            tcp_probe(internal_hosts[i], 80);
            http_get(internal_hosts[i], internal_hosts[i], 80, "/",
                     resp, sizeof resp);
        }

        /* External hosts: DNS lookup, then HTTP GET on port 80 */
        for (i = 0; i < NUM_EXTERNAL && !deadline_hit(start); i++) {
            if (resolve_ipv4(external_hosts[i], ip, sizeof ip)) {
                http_get(ip, external_hosts[i], 80, "/",
                         resp, sizeof resp);
            } else {
                log_line("dns: lookup failed for %s", external_hosts[i]);
            }
        }

        append_reading(iteration, temp, hum);
        analyze_readings();

        acc = cpu_work(payload, strlen(payload));
        log_line("iteration %lu done cpu=%llx", iteration, acc);

        rotate_log();
        save_state(iteration);

        left = (time_t)RUN_SECONDS - (time(NULL) - start);
        if (left <= 0)
            break;
        nap = 3 + (unsigned)(rng_next() % 5);
        if ((time_t)nap > left)
            nap = (unsigned)left;
        sleep(nap);
    }

    log_line("agent stop after %ld seconds", (long)(time(NULL) - start));
    return 0;
}
