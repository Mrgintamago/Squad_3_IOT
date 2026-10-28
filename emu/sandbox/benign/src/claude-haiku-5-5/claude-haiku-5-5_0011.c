#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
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

#define RUN_SECONDS        120
#define ITERATION_SLEEP    2
#define NET_TIMEOUT_SEC    2
#define LOG_PATH           "/tmp/iot_dev.log"
#define LOG_ROTATED_PATH   "/tmp/iot_dev.log.1"
#define READINGS_PATH      "/tmp/iot_readings.csv"
#define STATE_PATH         "/tmp/iot_dev.state"
#define LOG_MAX_BYTES      8192
#define READINGS_PER_ITER  32
#define DEVICE_SEED        0xface0fa59dadULL
#define TELEMETRY_PORT     9999
#define HTTP_PORT          80
#define TCP_PROBE_PORT     8080

static const char *INTERNAL_HOSTS[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *EXTERNAL_HOSTS[] = {"www.google.com", "www.bing.com", "example.com"};

static uint64_t rng_state = DEVICE_SEED;

static uint64_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 11) / (double)(1ULL << 53);
}

static uint32_t crc32_update(uint32_t crc, const unsigned char *buf, size_t len)
{
    crc = ~crc;
    for (size_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void log_event(const char *level, const char *fmt, ...)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;

    time_t t = time(NULL);
    struct tm tmv;
    char stamp[32];
    gmtime_r(&t, &tmv);
    strftime(stamp, sizeof stamp, "%Y-%m-%dT%H:%M:%SZ", &tmv);

    fprintf(f, "%s [%s] ", stamp, level);

    va_list ap;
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
        rename(LOG_PATH, LOG_ROTATED_PATH);
        log_event("INFO", "log rotated (previous size %ld bytes)", (long)st.st_size);
    }
}

static int make_sockaddr(const char *ip, unsigned short port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static void set_socket_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len)
{
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = NET_TIMEOUT_SEC;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1) {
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

static int dns_lookup(const char *name, char *ip_out, size_t n)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(name, NULL, &hints, &res) != 0 || !res)
        return -1;

    struct sockaddr_in *sin = (struct sockaddr_in *)res->ai_addr;
    const char *p = inet_ntop(AF_INET, &sin->sin_addr, ip_out, n);
    freeaddrinfo(res);
    return p ? 0 : -1;
}

static int udp_send(const char *ip, unsigned short port, const char *buf, size_t len)
{
    struct sockaddr_in sa;
    if (make_sockaddr(ip, port, &sa) != 0)
        return -1;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;

    set_socket_timeouts(fd);
    ssize_t r = sendto(fd, buf, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return (int)r;
}

static int tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    if (make_sockaddr(ip, port, &sa) != 0)
        return -1;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    set_socket_timeouts(fd);
    int rc = connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return rc;
}

static int http_get(const char *ip, const char *host_hdr, const char *path,
                    char *resp, size_t resp_len)
{
    struct sockaddr_in sa;
    if (make_sockaddr(ip, HTTP_PORT, &sa) != 0)
        return -1;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    set_socket_timeouts(fd);
    if (connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa) != 0) {
        close(fd);
        return -1;
    }

    char req[512];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                     path, host_hdr);
    if (n < 0 || (size_t)n >= sizeof req || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    size_t total = 0;
    if (resp && resp_len > 1) {
        ssize_t r;
        while (total < resp_len - 1 &&
               (r = recv(fd, resp + total, resp_len - 1 - total, 0)) > 0)
            total += (size_t)r;
        resp[total] = '\0';
    }

    close(fd);
    return (int)total;
}

static uint32_t sensor_cycle(unsigned iter)
{
    double samples[READINGS_PER_ITER];
    double sum = 0.0, mn = 1e9, mx = -1e9;

    for (int i = 0; i < READINGS_PER_ITER; i++) {
        double noise = (rng_unit() - 0.5) * 2.0;
        samples[i] = 21.5 + 3.0 * noise + 0.05 * (double)i;
        sum += samples[i];
        if (samples[i] < mn) mn = samples[i];
        if (samples[i] > mx) mx = samples[i];
    }

    double mean = sum / READINGS_PER_ITER;
    double dev = 0.0;
    for (int i = 0; i < READINGS_PER_ITER; i++) {
        double d = samples[i] - mean;
        dev += (d < 0) ? -d : d;
    }
    dev /= READINGS_PER_ITER;

    FILE *f = fopen(READINGS_PATH, "a");
    if (f) {
        for (int i = 0; i < READINGS_PER_ITER; i++)
            fprintf(f, "%u,%d,%.3f\n", iter, i, samples[i]);
        fclose(f);
    }

    uint32_t crc = crc32_update(0, (const unsigned char *)samples, sizeof samples);
    log_event("DEBUG", "sensor iter=%u mean=%.3f mad=%.3f min=%.3f max=%.3f crc=%08x",
              iter, mean, dev, mn, mx, crc);
    return crc;
}

static void readback_readings(unsigned iter)
{
    static char buf[65536];
    FILE *f = fopen(READINGS_PATH, "r");
    if (!f)
        return;

    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = '\0';

    int lines = 0;
    double sum = 0.0;
    char *save = NULL;
    char *line = strtok_r(buf, "\n", &save);
    while (line) {
        unsigned seq;
        int idx;
        double v;
        if (sscanf(line, "%u,%d,%lf", &seq, &idx, &v) == 3) {
            sum += v;
            lines++;
        }
        line = strtok_r(NULL, "\n", &save);
    }

    if (lines > 0)
        log_event("DEBUG", "readback iter=%u lines=%d mean=%.3f", iter, lines, sum / lines);
}

static void telemetry_cycle(unsigned iter, uint32_t crc)
{
    char payload[160];
    size_t n = sizeof INTERNAL_HOSTS / sizeof INTERNAL_HOSTS[0];

    for (size_t i = 0; i < n; i++) {
        int len = snprintf(payload, sizeof payload,
                           "{\"dev\":\"owrt-sensor\",\"seq\":%u,\"crc\":\"%08x\",\"ts\":%ld}",
                           iter, crc, (long)time(NULL));
        if (len < 0 || (size_t)len >= sizeof payload)
            continue;

        int r = udp_send(INTERNAL_HOSTS[i], TELEMETRY_PORT, payload, (size_t)len);
        log_event(r >= 0 ? "INFO" : "WARN", "udp telemetry to %s:%d result=%d",
                  INTERNAL_HOSTS[i], TELEMETRY_PORT, r);
    }
}

static void internal_probe_cycle(void)
{
    char resp[512];
    size_t n = sizeof INTERNAL_HOSTS / sizeof INTERNAL_HOSTS[0];

    for (size_t i = 0; i < n; i++) {
        int rc = tcp_probe(INTERNAL_HOSTS[i], TCP_PROBE_PORT);
        log_event(rc == 0 ? "INFO" : "WARN", "tcp probe %s:%d rc=%d",
                  INTERNAL_HOSTS[i], TCP_PROBE_PORT, rc);

        int r = http_get(INTERNAL_HOSTS[i], INTERNAL_HOSTS[i], "/status", resp, sizeof resp);
        log_event(r >= 0 ? "INFO" : "WARN", "http status %s bytes=%d",
                  INTERNAL_HOSTS[i], r);
    }
}

static void external_fetch_cycle(void)
{
    char ip[INET_ADDRSTRLEN];
    char resp[512];
    size_t n = sizeof EXTERNAL_HOSTS / sizeof EXTERNAL_HOSTS[0];

    for (size_t i = 0; i < n; i++) {
        if (dns_lookup(EXTERNAL_HOSTS[i], ip, sizeof ip) != 0) {
            log_event("WARN", "dns failed host=%s", EXTERNAL_HOSTS[i]);
            continue;
        }

        int r = http_get(ip, EXTERNAL_HOSTS[i], "/", resp, sizeof resp);
        log_event(r >= 0 ? "INFO" : "WARN", "GET host=%s ip=%s bytes=%d",
                  EXTERNAL_HOSTS[i], ip, r);
    }
}

static void sync_cycle(unsigned iter, uint32_t crc)
{
    char path[128];
    char resp[512];

    snprintf(path, sizeof path, "/sync?seq=%u&crc=%08x", iter, crc);
    int r = http_get(INTERNAL_HOSTS[0], INTERNAL_HOSTS[0], path, resp, sizeof resp);
    log_event(r >= 0 ? "INFO" : "WARN", "log sync to %s bytes=%d",
              INTERNAL_HOSTS[0], r);
}

static void cleanup_cycle(unsigned iter)
{
    if (iter % 20 == 0) {
        remove(READINGS_PATH);
        log_event("INFO", "readings file rotated out at iter=%u", iter);
    }
    if (iter % 30 == 0)
        remove(LOG_ROTATED_PATH);
}

static void load_state(unsigned *iter, uint32_t *crc)
{
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return;

    unsigned it = 0, c = 0;
    if (fscanf(f, "iter=%u crc=%x", &it, &c) == 2) {
        *iter = it;
        *crc = c;
    }
    fclose(f);
}

static void save_state(unsigned iter, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iter=%u crc=%08x\n", iter, crc);
    fclose(f);
}

int main(void)
{
    unsigned iter = 0;
    uint32_t last_crc = 0;
    time_t start = time(NULL);

    signal(SIGPIPE, SIG_IGN);

    load_state(&iter, &last_crc);
    log_event("INFO", "boot seed=%llx resumed_iter=%u",
              (unsigned long long)DEVICE_SEED, iter);

    for (;;) {
        time_t elapsed = time(NULL) - start;
        if (elapsed >= RUN_SECONDS)
            break;

        iter++;
        rotate_log_if_needed();
        last_crc = sensor_cycle(iter);

        if (iter % 2 == 0)
            readback_readings(iter);
        if (iter % 3 == 0)
            telemetry_cycle(iter, last_crc);
        if (iter % 4 == 0)
            internal_probe_cycle();
        if (iter % 5 == 0)
            external_fetch_cycle();
        if (iter % 6 == 0)
            sync_cycle(iter, last_crc);
        if (iter % 10 == 0)
            cleanup_cycle(iter);

        save_state(iter, last_crc);

        elapsed = time(NULL) - start;
        if (elapsed < RUN_SECONDS) {
            time_t left = RUN_SECONDS - elapsed;
            sleep((unsigned)(left < ITERATION_SLEEP ? left : ITERATION_SLEEP));
        }
    }

    log_event("INFO", "run complete iter=%u", iter);
    return 0;
}
