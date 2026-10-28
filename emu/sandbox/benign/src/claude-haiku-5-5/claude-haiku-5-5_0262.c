#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS          120
#define SEED                 0xb683b96fdb28ULL
#define CONNECT_TIMEOUT_MS   1000
#define IO_TIMEOUT_MS        1500
#define HTTP_BUF_CAP         2048
#define SAMPLE_COUNT         64
#define LOG_PATH             "/tmp/iot_telemetry.log"
#define LOG_OLD              "/tmp/iot_telemetry.log.1"
#define STATE_PATH           "/tmp/iot_state.txt"
#define LOG_ROTATE_BYTES     4096L
#define ROTATE_EVERY         10
#define UDP_TELEMETRY_PORT   5140
#define TCP_CONTROL_PORT     7001

static const char *INTERNAL_PEERS[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
#define N_INTERNAL (sizeof(INTERNAL_PEERS) / sizeof(INTERNAL_PEERS[0]))

static const char *EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_EXTERNAL (sizeof(EXTERNAL_HOSTS) / sizeof(EXTERNAL_HOSTS[0]))

static uint64_t rng_state = SEED;

static uint32_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static void sleep_secs(int secs)
{
    struct timespec ts;
    ts.tv_sec = secs;
    ts.tv_nsec = 0;
    nanosleep(&ts, NULL);
}

static void log_msg(const char *fmt, ...)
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

    if (stat(LOG_PATH, &st) != 0 || st.st_size < LOG_ROTATE_BYTES)
        return;
    remove(LOG_OLD);
    rename(LOG_PATH, LOG_OLD);
}

static void load_state(int *iter, uint32_t *sum)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned int it = 0, s = 0;

    if (!f)
        return;
    if (fscanf(f, "%u %u", &it, &s) == 2) {
        *iter = (int)it;
        *sum = (uint32_t)s;
    }
    fclose(f);
}

static void write_state(int iter, uint32_t sum)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "%d %u\n", iter, (unsigned int)sum);
    fclose(f);
}

static uint32_t adler32(const unsigned char *data, size_t len)
{
    uint32_t a = 1, b = 0;
    size_t i;

    for (i = 0; i < len; i++) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

static uint32_t sensor_work(int iter)
{
    int samples[SAMPLE_COUNT];
    unsigned char raw[SAMPLE_COUNT];
    double sum = 0.0, sq = 0.0, mean, var, d;
    uint32_t checksum;
    int i;

    for (i = 0; i < SAMPLE_COUNT; i++) {
        samples[i] = 200 + (int)(rng_next() % 100);   /* tenths of a degree */
        raw[i] = (unsigned char)(samples[i] & 0xFF);
        sum += samples[i] / 10.0;
    }
    mean = sum / SAMPLE_COUNT;
    for (i = 0; i < SAMPLE_COUNT; i++) {
        d = samples[i] / 10.0 - mean;
        sq += d * d;
    }
    var = sq / SAMPLE_COUNT;
    checksum = adler32(raw, SAMPLE_COUNT);

    log_msg("iter=%d sensor mean=%.2f var=%.3f adler=%08lx",
            iter, mean, var, (unsigned long)checksum);
    return checksum;
}

static int resolve_ipv4(const char *host, char *out, size_t cap)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res)
        return -1;
    sin = (struct sockaddr_in *)res->ai_addr;
    if (!inet_ntop(AF_INET, &sin->sin_addr, out, (socklen_t)cap)) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

static int tcp_connect(const char *ip, uint16_t port)
{
    struct sockaddr_in sin;
    struct pollfd pfd;
    struct timeval tv;
    socklen_t elen = sizeof(int);
    int fd, flags, err = 0;

    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sin.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, (struct sockaddr *)&sin, sizeof sin) != 0) {
        if (errno != EINPROGRESS)
            goto fail;
        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;
        if (poll(&pfd, 1, CONNECT_TIMEOUT_MS) <= 0)
            goto fail;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) != 0 || err != 0)
            goto fail;
    }

    fcntl(fd, F_SETFL, flags);
    tv.tv_sec = IO_TIMEOUT_MS / 1000;
    tv.tv_usec = (IO_TIMEOUT_MS % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;

fail:
    close(fd);
    return -1;
}

static int http_get(const char *ip, const char *host, const char *path,
                    char *buf, size_t cap)
{
    char req[512];
    struct pollfd pfd;
    size_t total = 0;
    int fd, n;

    fd = tcp_connect(ip, 80);
    if (fd < 0)
        return -1;

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);
    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    while (total + 1 < cap) {
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        if (poll(&pfd, 1, IO_TIMEOUT_MS) <= 0)
            break;
        n = (int)recv(fd, buf + total, cap - total - 1, 0);
        if (n <= 0)
            break;
        total += (size_t)n;
    }
    buf[total] = '\0';
    close(fd);
    return (int)total;
}

static void udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sin;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;
    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = htons(UDP_TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sin.sin_addr) == 1)
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sin, sizeof sin);
    close(fd);
}

static void internal_probes(int iter, uint32_t checksum)
{
    char payload[128];
    char body[HTTP_BUF_CAP];
    size_t i;
    int fd, n;

    for (i = 0; i < N_INTERNAL; i++) {
        snprintf(payload, sizeof payload, "dev=sensor-01 seq=%d crc=%08lx",
                 iter, (unsigned long)checksum);
        udp_telemetry(INTERNAL_PEERS[i], payload);

        fd = tcp_connect(INTERNAL_PEERS[i], TCP_CONTROL_PORT);
        if (fd >= 0) {
            close(fd);
            log_msg("iter=%d tcp %s:%d open", iter, INTERNAL_PEERS[i], TCP_CONTROL_PORT);
        }
    }

    n = http_get("192.168.1.1", "192.168.1.1", "/status", body, sizeof body);
    log_msg("iter=%d internal http 192.168.1.1 /status bytes=%d", iter, n);
}

static void check_manifest(int iter)
{
    static char body[HTTP_BUF_CAP];
    char ver[32] = "unknown";
    const char *p;
    int n;

    n = http_get("172.50.0.2", "172.50.0.2", "/firmware/manifest.json",
                 body, sizeof body);
    if (n <= 0) {
        log_msg("iter=%d manifest unavailable", iter);
        return;
    }

    p = strstr(body, "\"version\"");
    if (p) {
        p = strchr(p + 9, '"');
        if (p) {
            size_t k = 0;
            p++;
            while (*p && *p != '"' && k < sizeof(ver) - 1)
                ver[k++] = *p++;
            ver[k] = '\0';
        }
    }
    log_msg("iter=%d manifest version=%s (checked only, nothing applied)", iter, ver);
}

static void external_probes(int iter)
{
    static char body[HTTP_BUF_CAP];
    char ip[INET_ADDRSTRLEN];
    size_t h;
    int n;

    for (h = 0; h < N_EXTERNAL; h++) {
        if (resolve_ipv4(EXTERNAL_HOSTS[h], ip, sizeof ip) != 0) {
            log_msg("iter=%d dns %s failed", iter, EXTERNAL_HOSTS[h]);
            continue;
        }
        n = http_get(ip, EXTERNAL_HOSTS[h], "/", body, sizeof body);
        log_msg("iter=%d ext host=%s ip=%s http_bytes=%d",
                iter, EXTERNAL_HOSTS[h], ip, n);
    }
}

static void disk_maintenance(int iter)
{
    rotate_log_if_needed();
    if (iter % ROTATE_EVERY == 0) {
        remove(LOG_OLD);
        log_msg("iter=%d periodic log maintenance", iter);
    }
}

int main(void)
{
    time_t start = time(NULL);
    int iter = 0, pause;
    uint32_t last_sum = 0, checked_sum = 0;
    long elapsed, remaining;

    load_state(&iter, &last_sum);
    log_msg("agent start iter=%d", iter);

    for (;;) {
        elapsed = (long)(time(NULL) - start);
        if (elapsed >= RUN_SECONDS)
            break;

        iter++;

        last_sum = sensor_work(iter);
        internal_probes(iter, last_sum);
        if (iter % 3 == 1)
            check_manifest(iter);
        external_probes(iter);
        disk_maintenance(iter);

        write_state(iter, last_sum);
        load_state(&iter, &checked_sum);   /* read back what was just written */
        if (checked_sum != last_sum)
            log_msg("iter=%d state readback mismatch", iter);

        pause = 2 + (int)(rng_next() % 4);
        remaining = RUN_SECONDS - (long)(time(NULL) - start);
        if (remaining <= 0)
            break;
        if (pause > remaining)
            pause = (int)remaining;
        sleep_secs(pause);
    }

    write_state(iter, last_sum);
    log_msg("agent stop iter=%d", iter);
    return 0;
}
