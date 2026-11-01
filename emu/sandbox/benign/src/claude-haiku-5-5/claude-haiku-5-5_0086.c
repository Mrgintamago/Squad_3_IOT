#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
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

#define DEVICE_ID      "f62c06b917f4"
#define LOG_PATH       "/tmp/sensor_agent.log"
#define STATE_PATH     "/tmp/sensor_agent.state"
#define READINGS_PATH  "/tmp/sensor_readings.csv"
#define RUN_SECONDS    120
#define LOG_MAX_BYTES  (64L * 1024L)
#define LOG_MAX_AGE    3600
#define READINGS_MAX   (16L * 1024L)
#define NET_TIMEOUT    2
#define UDP_PORT       9999
#define TCP_PORT       8080
#define SAMPLE_COUNT   32
#define LOOP_SLEEP     5

static time_t log_opened;

/* Rotate the log file when it grows too large or becomes too old. */
static void maybe_rotate_log(time_t now)
{
    struct stat st;
    char old[64];

    if (stat(LOG_PATH, &st) != 0) {
        log_opened = now;
        return;
    }
    if (st.st_size >= LOG_MAX_BYTES || (now - log_opened) >= LOG_MAX_AGE) {
        snprintf(old, sizeof old, "%s.1", LOG_PATH);
        unlink(old);
        rename(LOG_PATH, old);
        log_opened = now;
    }
}

static void log_msg(const char *fmt, ...)
{
    va_list ap;
    time_t now = time(NULL);
    char ts[32];
    FILE *f;

    maybe_rotate_log(now);
    f = fopen(LOG_PATH, "a");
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

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        c ^= p[i];
        for (k = 0; k < 8; k++)
            c = (c & 1u) ? (c >> 1) ^ 0xEDB88320u : (c >> 1);
    }
    return ~c;
}

static void stats(const double *v, size_t n, double *mean, double *sd)
{
    double sum = 0.0, var = 0.0;
    size_t i;

    for (i = 0; i < n; i++)
        sum += v[i];
    *mean = sum / (double)n;
    for (i = 0; i < n; i++)
        var += (v[i] - *mean) * (v[i] - *mean);
    *sd = (n > 1) ? __builtin_sqrt(var / (double)(n - 1)) : 0.0;
}

static void load_state(unsigned long *iter, uint32_t *last_crc)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned long it = 0;
    unsigned int crc = 0;

    if (!f)
        return;
    if (fscanf(f, "%lu %u", &it, &crc) == 2) {
        *iter = it;
        *last_crc = (uint32_t)crc;
    }
    fclose(f);
}

static void save_state(unsigned long iter, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "%lu %u\n", iter, (unsigned int)crc);
    fclose(f);
}

static void append_readings(const double *v, size_t n)
{
    FILE *f = fopen(READINGS_PATH, "a");
    size_t i;
    time_t now = time(NULL);

    if (!f)
        return;
    for (i = 0; i < n; i++)
        fprintf(f, "%ld,%.2f\n", (long)now, v[i]);
    fclose(f);
}

/* Read the readings file back and count its records. */
static long count_readings(void)
{
    FILE *f = fopen(READINGS_PATH, "r");
    long lines = 0;
    int c;

    if (!f)
        return 0;
    while ((c = fgetc(f)) != EOF)
        if (c == '\n')
            lines++;
    fclose(f);
    return lines;
}

static void rotate_readings_if_big(void)
{
    struct stat st;

    if (stat(READINGS_PATH, &st) == 0 && st.st_size > READINGS_MAX)
        unlink(READINGS_PATH);
}

/* Non-blocking connect with a bounded wait. Returns 0 on success. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1) {
            int err = 0;
            socklen_t el = sizeof err;

            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = (err == 0) ? 0 : -1;
        } else {
            rc = -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return rc;
}

static void udp_send(const char *ip, const char *msg)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(UDP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static void tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int ok = 0;

    if (fd < 0)
        return;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        ok = (connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT) == 0);
    log_msg("tcp %s:%d %s", ip, port, ok ? "open" : "closed");
    close(fd);
}

/* Resolve host (DNS or numeric), then issue a small HTTP/1.0 GET on port 80. */
static int http_get(const char *host, const char *path)
{
    struct addrinfo hints, *res = NULL, *ai;
    int gai, result = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    gai = getaddrinfo(host, "80", &hints, &res);
    if (gai != 0) {
        log_msg("resolve %s failed: %s", host, gai_strerror(gai));
        return -1;
    }

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        struct timeval tv;
        char req[256];
        char buf[256];
        ssize_t r;
        int n, fd;

        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;

        tv.tv_sec = NET_TIMEOUT;
        tv.tv_usec = 0;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

        if (connect_timeout(fd, ai->ai_addr, ai->ai_addrlen, NET_TIMEOUT) == 0) {
            n = snprintf(req, sizeof req,
                         "GET %s HTTP/1.0\r\nHost: %s\r\n"
                         "User-Agent: sensor-agent/1.0\r\nConnection: close\r\n\r\n",
                         path, host);
            if (n > 0 && send(fd, req, (size_t)n, 0) == n) {
                r = recv(fd, buf, sizeof buf - 1, 0);
                if (r > 0) {
                    buf[r] = '\0';
                    buf[strcspn(buf, "\r\n")] = '\0';
                    log_msg("http %s%s -> %s", host, path, buf);
                    result = 0;
                }
            }
        }
        close(fd);
        if (result == 0)
            break;
    }

    freeaddrinfo(res);
    return result;
}

int main(void)
{
    static const char *internal_ips[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
    static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
    const size_t n_internal = sizeof internal_ips / sizeof internal_ips[0];
    const size_t n_external = sizeof external_hosts / sizeof external_hosts[0];

    double samples[SAMPLE_COUNT];
    unsigned long iter = 0;
    uint32_t last_crc = 0;
    time_t start = time(NULL);
    time_t now;
    size_t i;

    srand((unsigned int)start);
    log_opened = start;
    load_state(&iter, &last_crc);
    log_msg("device %s started, previous iteration %lu", DEVICE_ID, iter);

    for (;;) {
        double mean, sd;
        uint32_t crc;
        char msg[128];
        long records;
        long elapsed;

        now = time(NULL);
        elapsed = (long)difftime(now, start);
        if (elapsed >= RUN_SECONDS)
            break;

        iter++;

        /* Simulated sensor readings and CPU work. */
        for (i = 0; i < SAMPLE_COUNT; i++)
            samples[i] = 20.0 + (double)(rand() % 1000) / 100.0;
        stats(samples, SAMPLE_COUNT, &mean, &sd);
        crc = crc32_buf((const unsigned char *)samples, sizeof samples);

        /* Disk activity: append, read back, rotate when large. */
        append_readings(samples, SAMPLE_COUNT);
        records = count_readings();
        rotate_readings_if_big();

        log_msg("iter %lu mean=%.3f sd=%.3f crc=%08lx records=%ld",
                iter, mean, sd, (unsigned long)crc, records);

        /* Telemetry and connection attempts to internal addresses. */
        for (i = 0; i < n_internal; i++) {
            snprintf(msg, sizeof msg, "dev=%s seq=%lu mean=%.2f crc=%08lx",
                     DEVICE_ID, iter, mean, (unsigned long)crc);
            udp_send(internal_ips[i], msg);
            tcp_probe(internal_ips[i], TCP_PORT);
            http_get(internal_ips[i], "/status");
        }

        /* DNS lookup and HTTP GET to external hosts. */
        for (i = 0; i < n_external; i++)
            http_get(external_hosts[i], "/");

        save_state(iter, crc);

        /* Sleep between iterations, never past the run budget. */
        now = time(NULL);
        elapsed = (long)difftime(now, start);
        if (elapsed >= RUN_SECONDS)
            break;
        sleep((unsigned int)((RUN_SECONDS - elapsed) < LOOP_SLEEP
                                 ? (RUN_SECONDS - elapsed)
                                 : LOOP_SLEEP));
    }

    log_msg("device %s finished after %lu iterations", DEVICE_ID, iter);
    return 0;
}
