#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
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

#define RUN_SECONDS        120
#define SEED_DEFAULT       0x194f54e0bd40ULL
#define LOG_PATH           "/tmp/iot_device.log"
#define LOG_ROTATED_PATH   "/tmp/iot_device.log.1"
#define READINGS_PATH      "/tmp/iot_readings.csv"
#define STATE_PATH         "/tmp/iot_state.txt"
#define LOG_ROTATE_BYTES   (32 * 1024)
#define LOG_TAIL_BYTES     512
#define IO_TIMEOUT_SEC     2
#define CONNECT_TIMEOUT_MS 1500
#define HTTP_BUF           512
#define WINDOW             32

typedef struct {
    double mean;
    double min;
    double max;
    double stddev;
} stats_t;

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static uint64_t rng_state;
static double   window[WINDOW];
static int      win_pos = 0;
static int      win_count = 0;

/* ---------- small utilities ---------- */

static uint64_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 11) / 9007199254740992.0;
}

static double now_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void sleep_sec(double s)
{
    if (s <= 0.0)
        return;
    struct timespec ts;
    ts.tv_sec = (time_t)s;
    ts.tv_nsec = (long)((s - (double)ts.tv_sec) * 1e9);
    nanosleep(&ts, NULL);
}

/* Newton iteration; avoids linking libm. */
static double sqrt_approx(double x)
{
    if (x <= 0.0)
        return 0.0;
    double g = x > 1.0 ? x : 1.0;
    for (int i = 0; i < 30; i++)
        g = 0.5 * (g + x / g);
    return g;
}

static long file_size(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0)
        return 0;
    return (long)st.st_size;
}

static void log_line(const char *fmt, ...)
{
    char ts[32];
    time_t t = time(NULL);
    struct tm tmv;

    gmtime_r(&t, &tmv);
    strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%SZ", &tmv);

    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;

    fprintf(f, "[%s] ", ts);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static void maybe_rotate_log(void)
{
    if (file_size(LOG_PATH) < LOG_ROTATE_BYTES)
        return;

    remove(LOG_ROTATED_PATH);
    if (rename(LOG_PATH, LOG_ROTATED_PATH) == 0)
        log_line("log rotated");
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = (c & 1u) ? (c >> 1) ^ 0xEDB88320u : (c >> 1);
    }
    return c ^ 0xFFFFFFFFu;
}

/* ---------- statistics ---------- */

static stats_t compute_stats(const double *v, size_t n)
{
    stats_t s = { 0.0, 0.0, 0.0, 0.0 };
    if (n == 0)
        return s;

    s.min = v[0];
    s.max = v[0];
    double sum = 0.0;
    for (size_t i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < s.min) s.min = v[i];
        if (v[i] > s.max) s.max = v[i];
    }
    s.mean = sum / (double)n;

    double var = 0.0;
    for (size_t i = 0; i < n; i++) {
        double d = v[i] - s.mean;
        var += d * d;
    }
    s.stddev = (n > 1) ? sqrt_approx(var / (double)(n - 1)) : 0.0;
    return s;
}

static double median_of(const double *v, size_t n)
{
    double tmp[WINDOW];
    if (n == 0)
        return 0.0;

    memcpy(tmp, v, n * sizeof(double));
    for (size_t i = 1; i < n; i++) {          /* insertion sort */
        double key = tmp[i];
        size_t j = i;
        while (j > 0 && tmp[j - 1] > key) {
            tmp[j] = tmp[j - 1];
            j--;
        }
        tmp[j] = key;
    }
    return tmp[n / 2];
}

/* ---------- readings file ---------- */

static void append_reading(int iter, double temp, double hum, const stats_t *st, double median)
{
    char body[160];
    int n = snprintf(body, sizeof body, "%d,%.2f,%.2f,%.2f,%.2f",
                     iter, temp, hum, st->mean, median);
    uint32_t crc = crc32_buf((const unsigned char *)body, (size_t)n);

    FILE *f = fopen(READINGS_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%s,%08x\n", body, crc);
    fclose(f);
}

/* Read back the last record and verify its checksum. */
static void verify_last_reading(void)
{
    FILE *f = fopen(READINGS_PATH, "r");
    if (!f)
        return;

    char line[192], last[192];
    last[0] = '\0';
    while (fgets(line, sizeof line, f))
        strcpy(last, line);
    fclose(f);

    char *comma = strrchr(last, ',');
    if (!comma)
        return;

    size_t body_len = (size_t)(comma - last);
    unsigned int stored = 0;
    if (sscanf(comma + 1, "%8x", &stored) != 1)
        return;

    uint32_t calc = crc32_buf((const unsigned char *)last, body_len);
    if (calc != stored)
        log_line("readings checksum mismatch");
}

static void write_state(int iter, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iter=%d crc=%08x\n", iter, crc);
    fclose(f);
}

/* ---------- networking ---------- */

static int make_addr(const char *ip, unsigned short port, struct sockaddr_in *addr)
{
    memset(addr, 0, sizeof *addr);
    addr->sin_family = AF_INET;
    addr->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &addr->sin_addr) == 1 ? 0 : -1;
}

static int resolve_ipv4(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res)
        return -1;

    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

static void send_udp(const char *ip, unsigned short port, const char *msg, size_t len)
{
    struct sockaddr_in addr;
    if (make_addr(ip, port, &addr) != 0)
        return;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    struct timeval tv = { IO_TIMEOUT_SEC, 0 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    sendto(fd, msg, len, MSG_NOSIGNAL, (struct sockaddr *)&addr, sizeof addr);
    close(fd);
}

static int tcp_connect_timeout(const struct sockaddr_in *addr, int timeout_ms)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, (const struct sockaddr *)addr, sizeof *addr);
    if (rc != 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc != 0) {
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;

        if (poll(&pfd, 1, timeout_ms) <= 0) {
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

    fcntl(fd, F_SETFL, flags);   /* back to blocking, with timeouts below */
    struct timeval tv = { IO_TIMEOUT_SEC, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

static int send_all(int fd, const char *buf, size_t len)
{
    size_t off = 0;
    while (off < len) {
        ssize_t w = send(fd, buf + off, len - off, MSG_NOSIGNAL);
        if (w <= 0)
            return -1;
        off += (size_t)w;
    }
    return 0;
}

/* Returns HTTP status code, or -1 on any failure. */
static int http_request(const struct sockaddr_in *addr, const char *host,
                        const char *method, const char *path,
                        const char *body, size_t body_len)
{
    int fd = tcp_connect_timeout(addr, CONNECT_TIMEOUT_MS);
    if (fd < 0)
        return -1;

    char req[1024];
    int n = snprintf(req, sizeof req,
                     "%s %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
                     "Connection: close\r\n",
                     method, path, host);
    if (body_len > 0)
        n += snprintf(req + n, sizeof req - (size_t)n,
                      "Content-Type: application/octet-stream\r\nContent-Length: %lu\r\n",
                      (unsigned long)body_len);
    n += snprintf(req + n, sizeof req - (size_t)n, "\r\n");

    if (send_all(fd, req, (size_t)n) != 0 ||
        (body_len > 0 && send_all(fd, body, body_len) != 0)) {
        close(fd);
        return -1;
    }

    char resp[HTTP_BUF];
    size_t total = 0;
    for (;;) {
        ssize_t got = recv(fd, resp + total, sizeof resp - 1 - total, 0);
        if (got <= 0)
            break;
        total += (size_t)got;
        if (total >= sizeof resp - 1)
            break;
    }
    close(fd);

    if (total == 0)
        return -1;

    resp[total] = '\0';
    int status = -1;
    sscanf(resp, "HTTP/%*d.%*d %d", &status);
    return status;
}

static void tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in addr;
    if (make_addr(ip, port, &addr) != 0)
        return;

    int fd = tcp_connect_timeout(&addr, CONNECT_TIMEOUT_MS);
    if (fd >= 0)
        close(fd);
}

/* Read the tail of the device log for syncing. */
static size_t read_log_tail(char *buf, size_t cap)
{
    FILE *f = fopen(LOG_PATH, "rb");
    if (!f)
        return 0;

    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    long start = (sz > (long)cap) ? sz - (long)cap : 0;
    fseek(f, start, SEEK_SET);

    size_t n = fread(buf, 1, cap, f);
    fclose(f);
    return n;
}

/* ---------- main ---------- */

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    rng_state = SEED_DEFAULT;

    double start = now_sec();
    int iter = 0;
    log_line("telemetry agent start seed=%llx", (unsigned long long)SEED_DEFAULT);

    while (now_sec() - start < RUN_SECONDS) {
        iter++;
        maybe_rotate_log();

        /* ---- sensor sample and statistics (CPU work) ---- */
        double temp = 21.0 + 4.0 * (rng_unit() - 0.5);
        double hum  = 45.0 + 10.0 * (rng_unit() - 0.5);

        window[win_pos] = temp;
        win_pos = (win_pos + 1) % WINDOW;
        if (win_count < WINDOW)
            win_count++;

        stats_t st = compute_stats(window, (size_t)win_count);
        double med = median_of(window, (size_t)win_count);

        append_reading(iter, temp, hum, &st, med);
        verify_last_reading();

        /* checksum over the current log tail */
        char tail[LOG_TAIL_BYTES + 1];
        size_t tail_len = read_log_tail(tail, LOG_TAIL_BYTES);
        uint32_t tail_crc = crc32_buf((const unsigned char *)tail, tail_len);
        write_state(iter, tail_crc);

        log_line("iter=%d temp=%.2f hum=%.2f mean=%.2f sd=%.3f min=%.2f max=%.2f",
                 iter, temp, hum, st.mean, st.stddev, st.min, st.max);

        /* ---- UDP telemetry to an internal address ---- */
        char msg[128];
        int ml = snprintf(msg, sizeof msg, "seq=%d mean=%.2f crc=%08x",
                          iter, st.mean, tail_crc);
        send_udp(internal_hosts[iter % 3], 9001, msg, (size_t)ml);

        /* ---- TCP connection attempt to another internal address ---- */
        tcp_probe(internal_hosts[(iter + 1) % 3], 8080);

        /* ---- simple HTTP status request to the gateway ---- */
        {
            struct sockaddr_in gw;
            if (make_addr("192.168.1.1", 80, &gw) == 0) {
                int code = http_request(&gw, "192.168.1.1", "GET", "/status", NULL, 0);
                if (code < 0)
                    log_line("gateway status unavailable");
            }
        }

        /* ---- DNS lookup and HTTP GET to an external host ---- */
        {
            const char *host = external_hosts[iter % 3];
            struct sockaddr_in ext;
            if (resolve_ipv4(host, &ext) == 0) {
                int code = http_request(&ext, host, "GET", "/", NULL, 0);
                if (code < 0)
                    log_line("external fetch failed: %s", host);
            } else {
                log_line("resolve failed: %s", host);
            }
        }

        /* ---- periodic log sync to the collection server ---- */
        if (iter % 4 == 0) {
            struct sockaddr_in srv;
            if (make_addr("172.50.0.2", 80, &srv) == 0) {
                int code = http_request(&srv, "172.50.0.2", "POST", "/api/sync",
                                        tail, tail_len);
                log_line("sync posted bytes=%lu status=%d",
                         (unsigned long)tail_len, code);
            }
        }

        /* ---- housekeeping: periodically reset the readings file ---- */
        if (iter % 15 == 0) {
            remove(READINGS_PATH);
            log_line("readings file reset");
        }

        /* ---- sleep between iterations, clamped to the run budget ---- */
        double elapsed = now_sec() - start;
        double remaining = RUN_SECONDS - elapsed;
        double pause = 2.0 + rng_unit() * 1.0;
        if (pause > remaining)
            pause = remaining;
        sleep_sec(pause);
    }

    log_line("telemetry agent done iterations=%d", iter);
    return 0;
}
