#define _POSIX_C_SOURCE 200809L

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

#define BASE_DIR            "/tmp/telemetry"
#define LOG_PATH            BASE_DIR "/device.log"
#define READINGS_PATH       BASE_DIR "/readings.csv"
#define STATE_PATH          BASE_DIR "/state.dat"

#define RUN_SECONDS         120
#define ITER_SLEEP_SEC      3
#define LOG_MAX_BYTES       8192
#define LOG_MAX_AGE_SEC     45
#define LOG_KEEP            3
#define READINGS_FILE_MAX   4096
#define READINGS_MAX        64
#define CONNECT_TIMEOUT_MS  1500
#define IO_TIMEOUT_SEC      2
#define HTTP_RESP_MAX      512
#define TELEMETRY_PORT      5005
#define PROBE_PORT          8080

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

#define N_INTERNAL  (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL  (sizeof external_hosts / sizeof external_hosts[0])

static time_t g_start;

static int expired(void)
{
    return (time(NULL) - g_start) >= RUN_SECONDS;
}

static void append_file(const char *path, const char *data, size_t len)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    fwrite(data, 1, len, f);
    fclose(f);
}

static void log_event(const char *fmt, ...)
{
    char msg[256];
    char line[320];
    char ts[32];
    va_list ap;
    time_t now = time(NULL);

    strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%S", localtime(&now));

    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);

    snprintf(line, sizeof line, "%s %s\n", ts, msg);
    append_file(LOG_PATH, line, strlen(line));
}

static void ensure_dir(void)
{
    if (mkdir(BASE_DIR, 0755) != 0 && errno != EEXIST)
        return;
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

/* Rotate device.log by size or age, keeping LOG_KEEP old generations. */
static void rotate_logs(void)
{
    struct stat st;
    time_t now = time(NULL);
    char a[128], b[128];
    int i, need = 0;

    if (stat(LOG_PATH, &st) != 0 || st.st_size == 0)
        return;

    if (st.st_size >= LOG_MAX_BYTES)
        need = 1;
    if (now - st.st_mtime >= LOG_MAX_AGE_SEC)
        need = 1;
    if (!need)
        return;

    snprintf(a, sizeof a, "%s.%d", LOG_PATH, LOG_KEEP);
    remove(a);

    for (i = LOG_KEEP - 1; i >= 1; i--) {
        snprintf(a, sizeof a, "%s.%d", LOG_PATH, i);
        snprintf(b, sizeof b, "%s.%d", LOG_PATH, i + 1);
        rename(a, b);
    }

    snprintf(b, sizeof b, "%s.1", LOG_PATH);
    rename(LOG_PATH, b);
    log_event("log rotated");
}

static void append_reading(double value)
{
    char line[64];
    struct stat st;

    /* Occasionally discard the old readings file to keep /tmp small. */
    if (stat(READINGS_PATH, &st) == 0 && st.st_size > READINGS_FILE_MAX)
        remove(READINGS_PATH);

    snprintf(line, sizeof line, "%ld,%.2f\n", (long)time(NULL), value);
    append_file(READINGS_PATH, line, strlen(line));
}

/* Read back the most recent readings (at most max) into out. */
static size_t load_readings(double *out, size_t max)
{
    FILE *f = fopen(READINGS_PATH, "r");
    char line[64];
    size_t n = 0;

    if (!f)
        return 0;

    while (fgets(line, sizeof line, f)) {
        double v;
        if (sscanf(line, "%*[^,],%lf", &v) == 1) {
            if (n < max) {
                out[n++] = v;
            } else {
                memmove(out, out + 1, (max - 1) * sizeof *out);
                out[max - 1] = v;
            }
        }
    }
    fclose(f);
    return n;
}

static void compute_stats(const double *v, size_t n, double *mean, double *var)
{
    double sum = 0.0, acc = 0.0;
    size_t i;

    if (n == 0) {
        *mean = 0.0;
        *var = 0.0;
        return;
    }
    for (i = 0; i < n; i++)
        sum += v[i];
    *mean = sum / (double)n;

    for (i = 0; i < n; i++) {
        double d = v[i] - *mean;
        acc += d * d;
    }
    *var = acc / (double)n;
}

static void load_state(unsigned long *iter, uint32_t *crc)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned long c = 0;

    if (!f)
        return;
    if (fscanf(f, "%lu %lu", iter, &c) == 2)
        *crc = (uint32_t)c;
    fclose(f);
}

static void save_state(unsigned long iter, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "%lu %lu\n", iter, (unsigned long)crc);
    fclose(f);
}

static void udp_telemetry(const char *ip, const char *msg)
{
    struct sockaddr_in sa;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof sa);

    close(fd);
}

/* Non-blocking connect with a bounded wait. Returns 0 on success. */
static int connect_timed(int fd, const struct sockaddr *sa, socklen_t len, int timeout_ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, sa, len);

    if (rc != 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;

        if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0) {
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

static int open_tcp(const struct sockaddr *sa, socklen_t len)
{
    struct timeval tv;
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);

    if (fd < 0)
        return -1;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    if (connect_timed(fd, sa, len, CONNECT_TIMEOUT_MS) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sa;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    fd = open_tcp((struct sockaddr *)&sa, sizeof sa);
    log_event("tcp %s:%u %s", ip, (unsigned)port, fd >= 0 ? "open" : "unreachable");
    if (fd >= 0)
        close(fd);
}

static int http_fetch(const struct sockaddr *sa, socklen_t len, const char *host)
{
    char req[256];
    char buf[HTTP_RESP_MAX];
    int n, fd;
    ssize_t got;

    fd = open_tcp(sa, len);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET / HTTP/1.0\r\nHost: %s\r\n"
                 "User-Agent: telemetry-agent/1.2\r\n"
                 "Connection: close\r\n\r\n", host);

    if (n <= 0 || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    got = recv(fd, buf, sizeof buf - 1, 0);
    if (got > 0) {
        char *eol;
        buf[got] = '\0';
        eol = strstr(buf, "\r\n");
        if (eol)
            *eol = '\0';
        log_event("http %s -> %s", host, buf);
    }

    close(fd);
    return 0;
}

static void http_internal(const char *ip)
{
    struct sockaddr_in sa;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(80);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    http_fetch((struct sockaddr *)&sa, sizeof sa, ip);
}

static void resolve_and_fetch(const char *host)
{
    struct addrinfo hints, *res = NULL, *ai;
    int rc, done = 0;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || !res) {
        log_event("dns %s failed", host);
        return;
    }

    for (ai = res; ai && !done; ai = ai->ai_next) {
        char addr[INET_ADDRSTRLEN];
        struct sockaddr_in *in = (struct sockaddr_in *)ai->ai_addr;

        inet_ntop(AF_INET, &in->sin_addr, addr, sizeof addr);
        log_event("dns %s -> %s", host, addr);

        if (http_fetch(ai->ai_addr, ai->ai_addrlen, host) == 0)
            done = 1;
    }

    freeaddrinfo(res);
}

int main(void)
{
    unsigned long iter = 0;
    uint32_t last_crc = 0;
    double ring[READINGS_MAX];
    size_t n;
    size_t i;

    g_start = time(NULL);
    srand((unsigned)g_start ^ (unsigned)getpid());

    ensure_dir();
    load_state(&iter, &last_crc);
    log_event("agent start, previous iteration %lu", iter);

    while (!expired()) {
        double reading, mean, var;
        char summary[96];
        char msg[128];
        time_t left;

        iter++;

        rotate_logs();

        reading = 20.0 + (rand() % 1000) / 100.0;
        append_reading(reading);

        n = load_readings(ring, READINGS_MAX);
        compute_stats(ring, n, &mean, &var);

        snprintf(summary, sizeof summary, "n=%lu mean=%.3f var=%.3f", (unsigned long)n, mean, var);
        last_crc = crc32_buf((const unsigned char *)summary, strlen(summary));
        log_event("stats %s crc=%08lx", summary, (unsigned long)last_crc);

        snprintf(msg, sizeof msg, "dev=%s iter=%lu mean=%.2f", "gw-telemetry", iter, mean);
        for (i = 0; i < N_INTERNAL && !expired(); i++)
            udp_telemetry(internal_hosts[i], msg);

        for (i = 0; i < N_INTERNAL && !expired(); i++)
            tcp_probe(internal_hosts[i], PROBE_PORT);

        for (i = 0; i < N_INTERNAL && !expired(); i++)
            http_internal(internal_hosts[i]);

        for (i = 0; i < N_EXTERNAL && !expired(); i++)
            resolve_and_fetch(external_hosts[i]);

        save_state(iter, last_crc);

        left = RUN_SECONDS - (time(NULL) - g_start);
        if (left > 0)
            sleep((unsigned)(left < ITER_SLEEP_SEC ? left : ITER_SLEEP_SEC));
    }

    log_event("agent stop after %lu iterations", iter);
    save_state(iter, last_crc);
    return 0;
}
