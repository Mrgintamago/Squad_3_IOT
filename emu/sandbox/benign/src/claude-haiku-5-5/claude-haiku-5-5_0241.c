/*
 * iot_telemetry.c - sensor logger and telemetry sync for an OpenWrt device.
 *
 * Samples simulated sensors, keeps a rotating log under /tmp, sends periodic
 * summaries to the collector, and checks reachability of the configured
 * endpoints. All network operations use short timeouts and fail quietly.
 */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS         120
#define LOOP_SLEEP_BASE_S   5
#define LOOP_SLEEP_JITTER_S 3
#define CONNECT_TIMEOUT_MS  1000
#define IO_TIMEOUT_SEC      2
#define SAMPLES_PER_ITER    16
#define LOG_MAX_BYTES       4096
#define LOG_PATH            "/tmp/iot_telemetry.log"
#define LOG_ROTATED_PATH    "/tmp/iot_telemetry.log.1"
#define STATE_PATH          "/tmp/iot_state.txt"
#define DEVICE_SEED         "cde93b5446ca"

static const char *collector_udp_ip = "172.50.0.1";
static const int   collector_udp_port = 9999;

static const char *peer_tcp_ip = "172.50.0.2";
static const int   peer_tcp_port = 8080;

static const char *gateway_ip = "192.168.1.1";

static const char *external_hosts[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define N_EXTERNAL_HOSTS (sizeof(external_hosts) / sizeof(external_hosts[0]))

static uint32_t rng_state = 1;

static uint32_t rng_next(void)
{
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static double rng_unit(void)
{
    return (double)rng_next() / 4294967296.0;
}

static void seed_from_string(const char *s)
{
    uint32_t h = 2166136261u;
    for (; *s; ++s) {
        h ^= (unsigned char)*s;
        h *= 16777619u;
    }
    rng_state = h ? h : 1;
}

static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= buf[i];
        for (int k = 0; k < 8; ++k)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

typedef struct {
    double min;
    double max;
    double mean;
    double stddev;
    double median;
} stats_t;

static void sort_doubles(double *v, size_t n)
{
    for (size_t i = 1; i < n; ++i) {
        double key = v[i];
        size_t j = i;
        while (j > 0 && v[j - 1] > key) {
            v[j] = v[j - 1];
            --j;
        }
        v[j] = key;
    }
}

static void compute_stats(double *v, size_t n, stats_t *out)
{
    double sum = 0.0, sq = 0.0;
    out->min = v[0];
    out->max = v[0];
    for (size_t i = 0; i < n; ++i) {
        if (v[i] < out->min) out->min = v[i];
        if (v[i] > out->max) out->max = v[i];
        sum += v[i];
    }
    out->mean = sum / (double)n;
    for (size_t i = 0; i < n; ++i) {
        double d = v[i] - out->mean;
        sq += d * d;
    }
    out->stddev = (n > 1) ? sqrt_approx(sq / (double)(n - 1)) : 0.0;

    sort_doubles(v, n);
    out->median = (n % 2) ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2.0;
}

static double sqrt_approx(double x)
{
    if (x <= 0.0) return 0.0;
    double g = x > 1.0 ? x : 1.0;
    for (int i = 0; i < 20; ++i)
        g = 0.5 * (g + x / g);
    return g;
}

static double read_sensor(double base, int idx)
{
    return base + (rng_unit() - 0.5) * 4.0 + (double)idx * 0.05;
}

static int append_line(const char *path, const char *line)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return -1;
    fputs(line, f);
    fputc('\n', f);
    fclose(f);
    return 0;
}

static void rotate_log_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_MAX_BYTES)
        rename(LOG_PATH, LOG_ROTATED_PATH);
}

static int count_log_lines(const char *path, long *bytes_out)
{
    FILE *f = fopen(path, "r");
    char line[256];
    int lines = 0;
    long bytes = 0;

    if (!f)
        return -1;
    while (fgets(line, sizeof line, f)) {
        ++lines;
        bytes += (long)strlen(line);
    }
    fclose(f);
    if (bytes_out)
        *bytes_out = bytes;
    return lines;
}

static void write_state(int iter, uint32_t crc, int net_ok, time_t start)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "seed=%s\n", DEVICE_SEED);
    fprintf(f, "iteration=%d\n", iter);
    fprintf(f, "last_crc=%08x\n", crc);
    fprintf(f, "net_ok=%d\n", net_ok);
    fprintf(f, "uptime_s=%ld\n", (long)(time(NULL) - start));
    fclose(f);
}

static int set_socket_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return 0;
}

static int send_udp_telemetry(const char *ip, int port, const char *msg)
{
    struct sockaddr_in sa;
    ssize_t n;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return -1;
    set_socket_timeouts(fd);

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    n = sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return n < 0 ? -1 : 0;
}

static int connect_timeout(const struct sockaddr_in *sa, int timeout_ms)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int flags, rc;

    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)sa, sizeof *sa);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        struct pollfd pfd;
        int err = 0;
        socklen_t el = sizeof err;

        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;

        if (poll(&pfd, 1, timeout_ms) <= 0) {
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
    set_socket_timeouts(fd);
    return fd;
}

static int tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = connect_timeout(&sa, CONNECT_TIMEOUT_MS);
    if (fd < 0)
        return -1;

    send(fd, "HELLO iot-telemetry\n", 20, 0);
    close(fd);
    return 0;
}

static int http_get(const struct sockaddr_in *sa, const char *host, const char *path)
{
    char req[512];
    char resp[128];
    int len, fd, code = -1;
    ssize_t n;

    fd = connect_timeout(sa, CONNECT_TIMEOUT_MS);
    if (fd < 0)
        return -1;

    len = snprintf(req, sizeof req,
                   "GET %s HTTP/1.0\r\n"
                   "Host: %s\r\n"
                   "User-Agent: iot-telemetry/1.0\r\n"
                   "Connection: close\r\n\r\n",
                   path, host);
    if (len < 0 || len >= (int)sizeof req) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)len, 0) != len) {
        close(fd);
        return -1;
    }

    n = recv(fd, resp, sizeof resp - 1, 0);
    close(fd);
    if (n < 12)
        return -1;

    resp[n] = '\0';
    if (sscanf(resp, "HTTP/%*d.%*d %d", &code) != 1)
        return -1;
    return code;
}

static int resolve_ipv4(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;

    memset(out, 0, sizeof *out);
    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

static int inet_http_get(const char *ip, int port, const char *host, const char *path)
{
    struct sockaddr_in sa;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;
    return http_get(&sa, host, path);
}

static int external_check(const char *host)
{
    struct sockaddr_in sa;

    if (resolve_ipv4(host, &sa) != 0)
        return -1;
    return http_get(&sa, host, "/");
}

int main(void)
{
    static const double base_temp = 21.5;
    static const double base_hum = 48.0;
    static const double base_pres = 1013.0;

    double temps[SAMPLES_PER_ITER];
    double hums[SAMPLES_PER_ITER];
    double press[SAMPLES_PER_ITER];
    stats_t st;
    char line[256];
    char msg[256];
    time_t start = time(NULL);
    int iter = 0;

    seed_from_string(DEVICE_SEED);

    for (;;) {
        time_t now = time(NULL);
        long elapsed = (long)(now - start);
        long remaining = RUN_SECONDS - elapsed;
        int net_ok = 0;
        uint32_t crc;
        long log_bytes = 0;
        int log_lines;
        int i, code;
        unsigned int sleep_s;

        if (remaining <= 0)
            break;

        ++iter;

        /* Sensor sampling and statistics. */
        for (i = 0; i < SAMPLES_PER_ITER; ++i) {
            temps[i] = read_sensor(base_temp, i);
            hums[i] = read_sensor(base_hum, i);
            press[i] = read_sensor(base_pres, i);
        }
        compute_stats(temps, SAMPLES_PER_ITER, &st);
        snprintf(line, sizeof line,
                 "ts=%ld iter=%d temp_min=%.2f temp_max=%.2f temp_mean=%.2f "
                 "temp_sd=%.3f temp_med=%.2f",
                 (long)now, iter, st.min, st.max, st.mean, st.stddev, st.median);

        crc = crc32_buf((const unsigned char *)line, strlen(line));
        snprintf(msg, sizeof msg, "%s crc=%08x\n", line, crc);

        /* Local log with rotation and periodic cleanup. */
        rotate_log_if_needed();
        append_line(LOG_PATH, msg);
        log_lines = count_log_lines(LOG_PATH, &log_bytes);
        if (iter % 5 == 0)
            unlink(LOG_ROTATED_PATH);

        /* Telemetry summary to collector over UDP. */
        snprintf(msg, sizeof msg, "%s lines=%d bytes=%ld\n",
                 DEVICE_SEED, log_lines, log_bytes);
        if (send_udp_telemetry(collector_udp_ip, collector_udp_port, msg) == 0)
            ++net_ok;

        /* Reachability checks against the configured internal peers. */
        if (tcp_probe(peer_tcp_ip, peer_tcp_port) == 0)
            ++net_ok;

        code = inet_http_get(gateway_ip, 80, gateway_ip, "/status");
        if (code > 0)
            ++net_ok;

        /* External hosts: DNS resolution followed by HTTP GET on port 80. */
        for (i = 0; i < (int)N_EXTERNAL_HOSTS; ++i) {
            code = external_check(external_hosts[i]);
            if (code > 0)
                ++net_ok;
        }

        write_state(iter, crc, net_ok, start);

        /* Sleep with jitter, capped by the remaining run time. */
        sleep_s = LOOP_SLEEP_BASE_S +
                  (unsigned int)(rng_next() % (LOOP_SLEEP_JITTER_S + 1));
        if ((long)sleep_s > remaining)
            sleep_s = (unsigned int)remaining;
        if (sleep_s > 0)
            sleep(sleep_s);
    }

    return 0;
}
