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
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS         120
#define SLEEP_SECONDS       10
#define IO_TIMEOUT_MS       1500
#define CONNECT_TIMEOUT_MS  1500
#define DATA_DIR            "/tmp/iot_telemetry"
#define LOG_PATH            DATA_DIR "/readings.log"
#define STATE_PATH          DATA_DIR "/state.dat"
#define ROTATE_BYTES        4096
#define TELEMETRY_PORT      5140
#define HTTP_BUF            512
#define LINE_MAX_LEN        256

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    long long min;
    long long max;
    long long sum;
    int n;
} stats_t;

static long long mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000L;
}

static void set_io_timeout(int fd, int ms)
{
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static void stats_add(stats_t *s, long long v)
{
    if (s->n == 0 || v < s->min) s->min = v;
    if (s->n == 0 || v > s->max) s->max = v;
    s->sum += v;
    s->n++;
}

static long long stats_mean(const stats_t *s)
{
    return s->n > 0 ? s->sum / s->n : 0;
}

/* Non-blocking connect bounded by timeout_ms. Returns a blocking fd or -1. */
static int connect_with_timeout(const struct sockaddr *sa, socklen_t len, int timeout_ms)
{
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, sa, len) != 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }

        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { timeout_ms / 1000, (timeout_ms % 1000) * 1000 };

        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }

        int err = 0;
        socklen_t el = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

static int tcp_connect_ip(const char *ip, int port, int timeout_ms)
{
    struct sockaddr_in sin;
    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sin.sin_addr) != 1)
        return -1;

    int fd = connect_with_timeout((struct sockaddr *)&sin, sizeof sin, timeout_ms);
    if (fd >= 0)
        set_io_timeout(fd, IO_TIMEOUT_MS);
    return fd;
}

/* Sends a minimal HTTP GET on an open socket. Returns time to first response bytes in ms, or -1. */
static long long http_get_fd(int fd, const char *host, const char *path, int *status)
{
    char req[HTTP_BUF];
    char resp[HTTP_BUF];

    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
                     "Connection: close\r\n\r\n",
                     path, host);
    if (n <= 0 || n >= (int)sizeof req)
        return -1;

    long long t0 = mono_ms();
    if (send(fd, req, (size_t)n, 0) != (ssize_t)n)
        return -1;

    ssize_t got = recv(fd, resp, sizeof resp - 1, 0);
    long long dt = mono_ms() - t0;
    if (got <= 0)
        return -1;

    resp[got] = '\0';
    *status = 0;
    if (sscanf(resp, "HTTP/%*d.%*d %d", status) != 1)
        *status = 0;
    return dt;
}

/* Resolves an external host, then performs HTTP GET on port 80. Returns HTTP latency or -1. */
static long long resolve_and_get(const char *host, long long *dns_ms, int *status)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *ai;
    long long lat = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    long long t0 = mono_ms();
    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;
    *dns_ms = mono_ms() - t0;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        int fd = connect_with_timeout(ai->ai_addr, ai->ai_addrlen, CONNECT_TIMEOUT_MS);
        if (fd < 0)
            continue;
        set_io_timeout(fd, IO_TIMEOUT_MS);
        lat = http_get_fd(fd, host, "/", status);
        close(fd);
        break;
    }

    freeaddrinfo(res);
    return lat;
}

static void send_udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sin;
    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sin.sin_addr) != 1)
        return;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    set_io_timeout(fd, IO_TIMEOUT_MS);
    sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sin, sizeof sin);
    close(fd);
}

static uint16_t fletcher16_update(uint32_t *c0, uint32_t *c1, const unsigned char *data, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        *c0 = (*c0 + data[i]) % 255;
        *c1 = (*c1 + *c0) % 255;
    }
    return (uint16_t)((*c1 << 8) | *c0);
}

/* Reads the log back from disk and checksums it. */
static uint16_t checksum_log(size_t *bytes_out)
{
    unsigned char buf[512];
    uint32_t c0 = 0, c1 = 0;
    size_t total = 0;
    size_t n;

    FILE *f = fopen(LOG_PATH, "r");
    if (!f) {
        *bytes_out = 0;
        return 0;
    }

    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        fletcher16_update(&c0, &c1, buf, n);
        total += n;
    }
    fclose(f);

    *bytes_out = total;
    return (uint16_t)((c1 << 8) | c0);
}

static long file_size(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0)
        return 0;
    return (long)st.st_size;
}

static void rotate_if_needed(void)
{
    if (file_size(LOG_PATH) < ROTATE_BYTES)
        return;

    char rotated[LINE_MAX_LEN];
    snprintf(rotated, sizeof rotated, "%s.1", LOG_PATH);
    unlink(rotated);
    rename(LOG_PATH, rotated);
}

static void append_line(const char *path, const char *line)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

static unsigned long load_iteration(void)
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

static void save_state(unsigned long it, uint16_t csum)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "%lu %04x\n", it, (unsigned)csum);
    fclose(f);
}

int main(void)
{
    const long long start = mono_ms();
    const long long run_ms = RUN_SECONDS * 1000LL;
    const size_t n_internal = sizeof internal_hosts / sizeof internal_hosts[0];
    const size_t n_external = sizeof external_hosts / sizeof external_hosts[0];
    unsigned long iter;
    stats_t lat_stats;
    char line[LINE_MAX_LEN];

    memset(&lat_stats, 0, sizeof lat_stats);
    mkdir(DATA_DIR, 0700);
    iter = load_iteration();

    while (mono_ms() - start < run_ms) {
        iter++;

        /* Internal endpoints: UDP telemetry, TCP connect attempt, simple HTTP GET. */
        for (size_t i = 0; i < n_internal; i++) {
            char payload[128];
            snprintf(payload, sizeof payload, "telemetry iter=%lu host=%s t=%lld\n",
                     iter, internal_hosts[i], mono_ms());
            send_udp_telemetry(internal_hosts[i], payload);

            int connected = 0;
            long long lat = -1;
            int status = 0;

            int fd = tcp_connect_ip(internal_hosts[i], 80, CONNECT_TIMEOUT_MS);
            if (fd >= 0) {
                connected = 1;
                lat = http_get_fd(fd, internal_hosts[i], "/status", &status);
                close(fd);
                if (lat >= 0)
                    stats_add(&lat_stats, lat);
            }

            snprintf(line, sizeof line, "iter=%lu int=%s connected=%d http_ms=%lld status=%d\n",
                     iter, internal_hosts[i], connected, lat, status);
            append_line(LOG_PATH, line);
        }

        /* External endpoints: DNS lookup, then HTTP GET on port 80. */
        for (size_t i = 0; i < n_external; i++) {
            long long dns = -1;
            int status = 0;
            long long lat = resolve_and_get(external_hosts[i], &dns, &status);

            if (lat >= 0)
                stats_add(&lat_stats, lat);

            snprintf(line, sizeof line, "iter=%lu ext=%s dns_ms=%lld http_ms=%lld status=%d\n",
                     iter, external_hosts[i], dns, lat, status);
            append_line(LOG_PATH, line);
        }

        /* Local bookkeeping: rotate, checksum the log, summarize, persist state. */
        rotate_if_needed();

        size_t bytes = 0;
        uint16_t csum = checksum_log(&bytes);

        snprintf(line, sizeof line,
                 "iter=%lu bytes=%zu csum=%04x samples=%d mean_ms=%lld min_ms=%lld max_ms=%lld\n",
                 iter, bytes, (unsigned)csum, lat_stats.n,
                 stats_mean(&lat_stats),
                 lat_stats.n ? lat_stats.min : 0LL,
                 lat_stats.n ? lat_stats.max : 0LL);
        append_line(LOG_PATH, line);
        save_state(iter, csum);

        if (iter % 7 == 0) {
            char rotated[LINE_MAX_LEN];
            snprintf(rotated, sizeof rotated, "%s.1", LOG_PATH);
            unlink(rotated);
        }

        /* Sleep between iterations without exceeding the total run time. */
        long long remaining = run_ms - (mono_ms() - start);
        if (remaining <= 0)
            break;

        long long nap_ms = remaining < SLEEP_SECONDS * 1000LL ? remaining : SLEEP_SECONDS * 1000LL;
        unsigned int nap_s = (unsigned int)((nap_ms + 999) / 1000);
        if (nap_s > 0)
            sleep(nap_s);
    }

    return 0;
}
