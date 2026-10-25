#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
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

#define RUN_SECONDS         120
#define LOOP_SLEEP_SEC      5
#define IO_TIMEOUT_SEC      2
#define CONNECT_TIMEOUT_SEC 2
#define ROTATE_BYTES        4096
#define READ_BATCH          16
#define HTTP_BUF_SIZE       1024
#define TELEMETRY_PORT      9000

#define LOG_PATH   "/tmp/iot_agent.log"
#define READ_PATH  "/tmp/iot_readings.dat"
#define STATE_PATH "/tmp/iot_state.cfg"

typedef struct {
    uint32_t ts;
    float value;
} reading_t;

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
static const unsigned variation_seed = 0xf676d53au;
static time_t g_start;

static int time_up(void)
{
    return time(NULL) - g_start >= RUN_SECONDS;
}

static void log_msg(const char *tag, const char *text)
{
    char ts[32];
    time_t now = time(NULL);
    FILE *f = fopen(LOG_PATH, "a");

    if (!f)
        return;
    strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%SZ", gmtime(&now));
    fprintf(f, "%s [%s] %s\n", ts, tag, text);
    fclose(f);
}

static void rotate_if_needed(const char *path)
{
    struct stat st;
    char rotated[256];

    if (stat(path, &st) != 0 || st.st_size < ROTATE_BYTES)
        return;
    snprintf(rotated, sizeof rotated, "%s.1", path);
    remove(rotated);
    rename(path, rotated);
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)-(int)(crc & 1));
    }
    return ~crc;
}

/* getaddrinfo is bounded by the resolver's own timeouts in musl. */
static int resolve_ipv4(const char *host, int port, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    char port_str[8];
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(port_str, sizeof port_str, "%d", port);

    rc = getaddrinfo(host, port_str, &hints, &res);
    if (rc != 0 || !res)
        return -1;
    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, sa, len);
    if (rc != 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t el = sizeof err;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) == 1) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return rc;
}

static int open_tcp(const struct sockaddr_in *dst)
{
    struct timeval tv;
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0)
        return -1;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    if (connect_timeout(fd, (const struct sockaddr *)dst, sizeof *dst,
                        CONNECT_TIMEOUT_SEC) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static ssize_t http_get(const struct sockaddr_in *dst, const char *host,
                        const char *path, char *buf, size_t cap)
{
    char req[512];
    size_t total = 0;
    int n, fd;

    fd = open_tcp(dst);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/1.0\r\n"
                 "Connection: close\r\n\r\n", path, host);
    if (n <= 0 || (size_t)n >= sizeof req ||
        send(fd, req, (size_t)n, 0) != (ssize_t)n) {
        close(fd);
        return -1;
    }

    while (total + 1 < cap) {
        ssize_t r = recv(fd, buf + total, cap - 1 - total, 0);
        if (r <= 0)
            break;
        total += (size_t)r;
    }
    buf[total] = '\0';
    close(fd);
    return (ssize_t)total;
}

static void send_udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in dst;
    int fd;

    if (resolve_ipv4(ip, TELEMETRY_PORT, &dst) != 0)
        return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&dst, sizeof dst);
    close(fd);
}

static void extract_version(const char *body, char *out, size_t cap)
{
    const char *p = strstr(body, "\"version\"");
    size_t i = 0;

    out[0] = '\0';
    if (!p)
        return;
    p = strchr(p + 9, '"');
    if (!p)
        return;
    p++;
    while (*p && *p != '"' && i + 1 < cap)
        out[i++] = *p++;
    out[i] = '\0';
}

static void check_manifest(void)
{
    struct sockaddr_in dst;
    char body_buf[HTTP_BUF_SIZE];
    char version[32];
    char line[256];
    const char *body;
    ssize_t n;

    if (resolve_ipv4("example.com", 80, &dst) != 0) {
        log_msg("UPDATE", "manifest resolve failed");
        return;
    }
    n = http_get(&dst, "example.com", "/firmware/manifest.json",
                 body_buf, sizeof body_buf);
    if (n <= 0) {
        log_msg("UPDATE", "manifest unavailable");
        return;
    }
    body = strstr(body_buf, "\r\n\r\n");
    body = body ? body + 4 : body_buf;
    extract_version(body, version, sizeof version);
    snprintf(line, sizeof line, "manifest bytes=%ld version=%s crc=%08lx",
             (long)n, version[0] ? version : "unknown",
             (unsigned long)crc32_buf((const unsigned char *)body, strlen(body)));
    log_msg("UPDATE", line);
}

static void sample_readings(unsigned *seed, int count)
{
    FILE *f = fopen(READ_PATH, "ab");
    int i;

    if (!f)
        return;
    for (i = 0; i < count; i++) {
        reading_t r;
        r.ts = (uint32_t)time(NULL);
        r.value = 20.0f + (float)(rand_r(seed) % 1000) / 50.0f;
        fwrite(&r, sizeof r, 1, f);
    }
    fclose(f);
}

static size_t read_back(double *out, size_t max)
{
    FILE *f = fopen(READ_PATH, "rb");
    long size, start;
    reading_t r;
    size_t n = 0;

    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    start = size - (long)(max * sizeof(reading_t));
    if (start < 0)
        start = 0;
    start -= start % (long)sizeof(reading_t);
    fseek(f, start, SEEK_SET);
    while (n < max && fread(&r, sizeof r, 1, f) == 1)
        out[n++] = (double)r.value;
    fclose(f);
    return n;
}

static void stats(const double *v, size_t n, double *mean, double *var)
{
    double sum = 0.0, sq = 0.0;
    size_t i;

    *mean = 0.0;
    *var = 0.0;
    if (n == 0)
        return;
    for (i = 0; i < n; i++)
        sum += v[i];
    *mean = sum / (double)n;
    for (i = 0; i < n; i++)
        sq += (v[i] - *mean) * (v[i] - *mean);
    *var = sq / (double)n;
}

static unsigned long load_state(void)
{
    unsigned long it = 0;
    FILE *f = fopen(STATE_PATH, "r");

    if (f) {
        if (fscanf(f, "%lu", &it) != 1)
            it = 0;
        fclose(f);
    }
    return it;
}

static void save_state(unsigned long it)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "%lu %ld\n", it, (long)time(NULL));
    fclose(f);
}

int main(void)
{
    unsigned seed = variation_seed ^ (unsigned)time(NULL);
    unsigned long iter = load_state();
    char line[256];
    char payload[128];
    char body[HTTP_BUF_SIZE];
    size_t i;

    signal(SIGPIPE, SIG_IGN);
    g_start = time(NULL);

    while (!time_up()) {
        iter++;
        rotate_if_needed(LOG_PATH);
        rotate_if_needed(READ_PATH);
        if (iter % 10 == 0)
            remove(READ_PATH ".1");

        /* Internal devices: UDP telemetry, then TCP connect + HTTP GET */
        for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0] && !time_up(); i++) {
            struct sockaddr_in dst;
            ssize_t n;

            snprintf(payload, sizeof payload, "DEV=edge-01 ITER=%lu", iter);
            send_udp_telemetry(internal_hosts[i], payload);

            if (resolve_ipv4(internal_hosts[i], 80, &dst) != 0) {
                log_msg("NET", "internal resolve failed");
                continue;
            }
            n = http_get(&dst, internal_hosts[i], "/status", body, sizeof body);
            snprintf(line, sizeof line, "internal %s http_bytes=%ld",
                     internal_hosts[i], (long)n);
            log_msg("NET", line);
        }

        /* External hosts: DNS lookup, then HTTP GET on port 80 */
        for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0] && !time_up(); i++) {
            struct sockaddr_in dst;
            ssize_t n;

            if (resolve_ipv4(external_hosts[i], 80, &dst) != 0) {
                snprintf(line, sizeof line, "dns failed host=%s", external_hosts[i]);
                log_msg("NET", line);
                continue;
            }
            n = http_get(&dst, external_hosts[i], "/", body, sizeof body);
            snprintf(line, sizeof line, "external %s http_bytes=%ld",
                     external_hosts[i], (long)n);
            log_msg("NET", line);
        }

        if (iter % 4 == 1 && !time_up())
            check_manifest();

        /* Sensor readings: append, read back, compute statistics and checksum */
        sample_readings(&seed, READ_BATCH);
        {
            double vals[READ_BATCH * 8];
            size_t n = read_back(vals, READ_BATCH * 8);
            double mean, var;
            uint32_t crc;

            stats(vals, n, &mean, &var);
            crc = crc32_buf((const unsigned char *)vals, n * sizeof(double));
            snprintf(line, sizeof line, "readings n=%lu mean=%.3f var=%.3f crc=%08lx",
                     (unsigned long)n, mean, var, (unsigned long)crc);
            log_msg("SENSOR", line);
        }

        save_state(iter);

        {
            time_t elapsed = time(NULL) - g_start;
            unsigned left;

            if (elapsed >= RUN_SECONDS)
                break;
            left = (unsigned)(RUN_SECONDS - elapsed);
            sleep(left < LOOP_SLEEP_SEC ? left : LOOP_SLEEP_SEC);
        }
    }

    log_msg("AGENT", "run complete");
    return 0;
}
