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

#define RUN_SECONDS       120
#define BASE_DIR          "/tmp/iotdev"
#define LOG_PATH          BASE_DIR "/logs/app.log"
#define READINGS_PATH     BASE_DIR "/data/readings.csv"
#define STATE_PATH        BASE_DIR "/state/state.dat"
#define LOG_MAX_BYTES     4096L
#define LOG_MAX_AGE_S     60
#define LOG_BACKUPS       3
#define BACKUP_MAX_AGE_S  300
#define NET_TIMEOUT_MS    1000
#define HTTP_BUF          512
#define UDP_PORT_STR      "9999"
#define HTTP_PORT_STR     "80"
#define VARIATION_SEED    0xc0e825aed5f4ULL

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

static uint64_t rng_state;
static time_t last_rotate_log;
static time_t last_rotate_data;

static uint64_t rng_next(void)
{
    uint64_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    rng_state = x;
    return x;
}

static unsigned rng_range(unsigned lo, unsigned hi)
{
    return lo + (unsigned)(rng_next() % (uint64_t)(hi - lo + 1));
}

static double now_mono(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR)
        ;
}

static void ensure_dir(const char *path)
{
    if (mkdir(path, 0700) == -1 && errno != EEXIST) {
        /* Not fatal: later file operations will simply fail quietly. */
    }
}

static uint32_t crc32_buf(const void *data, size_t n)
{
    const unsigned char *p = data;
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static int append_line(const char *path, const char *line)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return -1;
    fputs(line, f);
    fclose(f);
    return 0;
}

/* Rotate by size or age; keep LOG_BACKUPS generations under BASE_DIR only. */
static void rotate_file(const char *path, time_t *last)
{
    struct stat st;
    char from[256], to[256];
    time_t now = time(NULL);

    if (stat(path, &st) != 0)
        return;
    if (st.st_size < LOG_MAX_BYTES && now - *last < LOG_MAX_AGE_S)
        return;

    snprintf(to, sizeof to, "%s.%d", path, LOG_BACKUPS);
    remove(to);
    for (int i = LOG_BACKUPS - 1; i >= 1; i--) {
        snprintf(from, sizeof from, "%s.%d", path, i);
        snprintf(to, sizeof to, "%s.%d", path, i + 1);
        rename(from, to);
    }
    snprintf(to, sizeof to, "%s.1", path);
    rename(path, to);
    *last = now;

    for (int i = 1; i <= LOG_BACKUPS; i++) {
        snprintf(from, sizeof from, "%s.%d", path, i);
        if (stat(from, &st) == 0 && now - st.st_mtime > BACKUP_MAX_AGE_S)
            remove(from);
    }
}

static double readback_average(const char *path, int *count)
{
    char line[128];
    double sum = 0.0;
    int n = 0;
    FILE *f = fopen(path, "r");

    *count = 0;
    if (!f)
        return 0.0;
    while (fgets(line, sizeof line, f)) {
        long ts;
        double value;
        unsigned crc;
        if (sscanf(line, "%ld,%lf,%x", &ts, &value, &crc) == 3) {
            sum += value;
            n++;
        }
    }
    fclose(f);
    *count = n;
    return n > 0 ? sum / n : 0.0;
}

static void write_state(unsigned iter, double mean, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iteration=%u\nmean=%.3f\ncrc=%08x\nupdated=%ld\n",
            iter, mean, crc, (long)time(NULL));
    fclose(f);
}

static void set_io_timeouts(int fd, int ms)
{
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static struct addrinfo *resolve(const char *host, const char *port, int socktype)
{
    struct addrinfo hints, *res = NULL;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = socktype;
    if (getaddrinfo(host, port, &hints, &res) != 0)
        return NULL;
    return res;
}

static int connect_with_timeout(const struct addrinfo *ai, int timeout_ms)
{
    int flags, rc = -1;
    int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);

    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) {
        rc = 0;
    } else if (errno == EINPROGRESS) {
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;
        if (poll(&pfd, 1, timeout_ms) == 1) {
            int err = 0;
            socklen_t len = sizeof err;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
            rc = (err == 0) ? 0 : -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    if (rc != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static int tcp_probe(const char *ip)
{
    struct addrinfo *res = resolve(ip, HTTP_PORT_STR, SOCK_STREAM);
    int fd;

    if (!res)
        return -1;
    fd = connect_with_timeout(res, NET_TIMEOUT_MS);
    freeaddrinfo(res);
    if (fd >= 0)
        close(fd);
    return fd >= 0 ? 0 : -1;
}

static void send_udp_telemetry(const char *ip, const char *payload)
{
    struct addrinfo *res = resolve(ip, UDP_PORT_STR, SOCK_DGRAM);
    int fd;

    if (!res)
        return;
    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0) {
        sendto(fd, payload, strlen(payload), 0, res->ai_addr, res->ai_addrlen);
        close(fd);
    }
    freeaddrinfo(res);
}

static int dns_lookup(const char *host)
{
    struct addrinfo *res = resolve(host, HTTP_PORT_STR, SOCK_STREAM);
    if (!res)
        return -1;
    freeaddrinfo(res);
    return 0;
}

static long http_get(const char *host, const char *path)
{
    struct addrinfo *res = resolve(host, HTTP_PORT_STR, SOCK_STREAM);
    char req[256];
    char buf[HTTP_BUF];
    long total = -1;
    int fd, n;
    ssize_t r;

    if (!res)
        return -1;
    fd = connect_with_timeout(res, NET_TIMEOUT_MS);
    freeaddrinfo(res);
    if (fd < 0)
        return -1;

    set_io_timeouts(fd, NET_TIMEOUT_MS);
    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iotdev/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n > 0 && send(fd, req, (size_t)n, 0) == n) {
        total = 0;
        while ((r = recv(fd, buf, sizeof buf, 0)) > 0)
            total += r;
    }
    close(fd);
    return total;
}

int main(void)
{
    double start = now_mono();
    unsigned iter = 0;
    double ring[32];
    int ring_n = 0, ring_head = 0;

    rng_state = VARIATION_SEED | 1ULL;
    last_rotate_log = time(NULL);
    last_rotate_data = last_rotate_log;

    ensure_dir(BASE_DIR);
    ensure_dir(BASE_DIR "/logs");
    ensure_dir(BASE_DIR "/data");
    ensure_dir(BASE_DIR "/state");

    while (now_mono() - start < RUN_SECONDS) {
        char body[64], out[96], logline[160], payload[64];
        time_t now = time(NULL);
        double sample = 0.0, sum = 0.0, sq = 0.0, mean, var, readback;
        uint32_t crc;
        int blen, count = 0;

        iter++;

        /* Simulated sensor reading and rolling statistics (CPU work). */
        for (int i = 0; i < 4; i++)
            sample += rng_range(0, 1000) / 1000.0;
        sample = 18.0 + sample * 2.5;

        ring[ring_head] = sample;
        ring_head = (ring_head + 1) % 32;
        if (ring_n < 32)
            ring_n++;
        for (int i = 0; i < ring_n; i++) {
            sum += ring[i];
            sq += ring[i] * ring[i];
        }
        mean = sum / ring_n;
        var = sq / ring_n - mean * mean;
        if (var < 0.0)
            var = 0.0;

        /* Append checksummed reading to CSV, then read it back. */
        blen = snprintf(body, sizeof body, "%ld,%.3f", (long)now, sample);
        crc = crc32_buf(body, (size_t)blen);
        snprintf(out, sizeof out, "%s,%08x\n", body, crc);
        rotate_file(READINGS_PATH, &last_rotate_data);
        append_line(READINGS_PATH, out);
        readback = readback_average(READINGS_PATH, &count);

        /* Application log with size/age rotation. */
        snprintf(logline, sizeof logline,
                 "[%ld] iter=%u mean=%.3f var=%.4f readback=%.3f n=%d\n",
                 (long)now, iter, mean, var, readback, count);
        rotate_file(LOG_PATH, &last_rotate_log);
        append_line(LOG_PATH, logline);

        write_state(iter, mean, crc);

        /* Internal telemetry: UDP, TCP connect attempt, and simple HTTP GET. */
        snprintf(payload, sizeof payload, "telemetry iter=%u value=%.3f\n", iter, sample);
        for (size_t i = 0; i < N_INTERNAL; i++) {
            send_udp_telemetry(internal_hosts[i], payload);
            tcp_probe(internal_hosts[i]);
        }
        http_get("192.168.1.1", "/status");

        /* External hosts: DNS resolution, then HTTP GET on port 80. */
        if (RUN_SECONDS - (now_mono() - start) > 10.0) {
            for (size_t i = 0; i < N_EXTERNAL; i++) {
                if (dns_lookup(external_hosts[i]) == 0)
                    http_get(external_hosts[i], "/");
            }
        }

        /* Randomized pause, clamped so the run ends near RUN_SECONDS. */
        {
            double remaining = RUN_SECONDS - (now_mono() - start);
            long nap = (long)rng_range(3000, 6000);
            if (nap / 1000.0 > remaining)
                nap = (long)(remaining * 1000.0);
            if (nap > 0)
                sleep_ms(nap);
        }
    }

    return 0;
}
