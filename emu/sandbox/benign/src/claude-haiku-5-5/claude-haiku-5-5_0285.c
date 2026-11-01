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
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC      5
#define IO_TIMEOUT_MS    800
#define TELEMETRY_PORT  9999
#define HTTP_PORT         80
#define SAMPLE_CAP        32
#define ROTATE_BYTES    4096
#define RESP_CAP         256
#define LOG_PATH   "/tmp/edev_telemetry.log"
#define LOG_OLD    "/tmp/edev_telemetry.log.1"
#define STATE_PATH "/tmp/edev_state.dat"

typedef struct {
    double v[SAMPLE_CAP];
    int n;
} series_t;

typedef struct {
    const char *name;
    int external;
    int fails;
    series_t lat;
} target_t;

static target_t targets[] = {
    {"172.50.0.1",     0, 0, {{0}, 0}},
    {"172.50.0.2",     0, 0, {{0}, 0}},
    {"192.168.1.1",    0, 0, {{0}, 0}},
    {"www.google.com", 1, 0, {{0}, 0}},
    {"www.bing.com",   1, 0, {{0}, 0}},
    {"example.com",    1, 0, {{0}, 0}},
};
#define N_TARGETS (sizeof(targets) / sizeof(targets[0]))

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1000000.0;
}

static void series_add(series_t *s, double value)
{
    if (s->n < SAMPLE_CAP) {
        s->v[s->n++] = value;
    } else {
        memmove(&s->v[0], &s->v[1], (SAMPLE_CAP - 1) * sizeof(double));
        s->v[SAMPLE_CAP - 1] = value;
    }
}

static void series_summary(const series_t *s, double *mean, double *var,
                           double *lo, double *hi, double *med)
{
    double tmp[SAMPLE_CAP];
    double sum = 0.0, sq = 0.0;
    int i, j;

    *mean = *var = *lo = *hi = *med = 0.0;
    if (s->n == 0)
        return;

    *lo = *hi = s->v[0];
    for (i = 0; i < s->n; i++) {
        sum += s->v[i];
        if (s->v[i] < *lo) *lo = s->v[i];
        if (s->v[i] > *hi) *hi = s->v[i];
    }
    *mean = sum / s->n;

    for (i = 0; i < s->n; i++) {
        double d = s->v[i] - *mean;
        sq += d * d;
    }
    *var = sq / s->n;

    memcpy(tmp, s->v, s->n * sizeof(double));
    for (i = 1; i < s->n; i++) {
        double key = tmp[i];
        j = i - 1;
        while (j >= 0 && tmp[j] > key) {
            tmp[j + 1] = tmp[j];
            j--;
        }
        tmp[j + 1] = key;
    }
    *med = (s->n % 2) ? tmp[s->n / 2]
                      : (tmp[s->n / 2 - 1] + tmp[s->n / 2]) / 2.0;
}

static uint32_t crc32_buf(const unsigned char *p, size_t n, uint32_t crc)
{
    size_t i;
    int k;

    crc = ~crc;
    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void fill_pattern(unsigned char *buf, size_t n, uint32_t seed)
{
    uint32_t x = seed * 2654435761u + 1u;
    size_t i;

    for (i = 0; i < n; i++) {
        x = x * 1103515245u + 12345u;
        buf[i] = (unsigned char)(x >> 16);
    }
}

static int tcp_connect_timeout(const struct sockaddr *sa, socklen_t len, int timeout_ms)
{
    struct timeval tv;
    fd_set wfds;
    int err = 0, rc, flags, fd;
    socklen_t elen = sizeof err;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

static double http_probe(const struct sockaddr *sa, socklen_t len, const char *host)
{
    char req[512];
    char resp[RESP_CAP];
    double t0 = now_ms();
    ssize_t sent, got = -1;
    int n, fd;

    fd = tcp_connect_timeout(sa, len, IO_TIMEOUT_MS);
    if (fd < 0)
        return -1.0;

    n = snprintf(req, sizeof req,
                 "GET / HTTP/1.1\r\nHost: %s\r\n"
                 "User-Agent: edev-probe/1.0\r\nConnection: close\r\n\r\n",
                 host);
    sent = send(fd, req, (size_t)n, 0);
    if (sent == n)
        got = recv(fd, resp, sizeof resp - 1, 0);
    close(fd);

    if (got <= 0)
        return -1.0;
    resp[got] = '\0';
    if (strncmp(resp, "HTTP/", 5) != 0)
        return -1.0;

    return now_ms() - t0;
}

static void log_event(unsigned iter, const char *host, double ms)
{
    FILE *f = fopen(LOG_PATH, "a");

    if (!f)
        return;
    if (ms < 0)
        fprintf(f, "%u %s status=unreachable\n", iter, host);
    else
        fprintf(f, "%u %s lat_ms=%.2f\n", iter, host, ms);
    fclose(f);
}

static void probe_internal(target_t *t, unsigned iter)
{
    struct sockaddr_in sin;
    double ms;
    int fd;

    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    if (inet_pton(AF_INET, t->name, &sin.sin_addr) != 1) {
        t->fails++;
        return;
    }

    sin.sin_port = htons(HTTP_PORT);
    ms = http_probe((struct sockaddr *)&sin, sizeof sin, t->name);
    if (ms < 0) {
        t->fails++;
    } else {
        series_add(&t->lat, ms);
    }
    log_event(iter, t->name, ms);

    sin.sin_port = htons(TELEMETRY_PORT);
    fd = tcp_connect_timeout((struct sockaddr *)&sin, sizeof sin, IO_TIMEOUT_MS);
    if (fd >= 0)
        close(fd);
}

static void probe_external(target_t *t, unsigned iter)
{
    struct addrinfo hints, *res = NULL, *rp;
    double ms = -1.0;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(t->name, "80", &hints, &res);
    if (rc != 0 || res == NULL) {
        t->fails++;
        log_event(iter, t->name, -1.0);
        return;
    }

    for (rp = res; rp != NULL; rp = rp->ai_next) {
        ms = http_probe(rp->ai_addr, rp->ai_addrlen, t->name);
        if (ms >= 0)
            break;
    }
    freeaddrinfo(res);

    if (ms < 0) {
        t->fails++;
    } else {
        series_add(&t->lat, ms);
    }
    log_event(iter, t->name, ms);
}

static void send_telemetry(unsigned iter, uint32_t crc)
{
    struct sockaddr_in sin;
    char payload[128];
    double mean, var, lo, hi, med;
    int fd, n, i;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    series_summary(&targets[0].lat, &mean, &var, &lo, &hi, &med);
    n = snprintf(payload, sizeof payload,
                 "EDEV seq=%u crc=%08x mean_ms=%.2f\n", iter, crc, mean);

    for (i = 0; i < 3; i++) {
        memset(&sin, 0, sizeof sin);
        sin.sin_family = AF_INET;
        sin.sin_port = htons(TELEMETRY_PORT);
        if (inet_pton(AF_INET, targets[i].name, &sin.sin_addr) == 1)
            sendto(fd, payload, (size_t)n, 0, (struct sockaddr *)&sin, sizeof sin);
    }
    close(fd);
}

static uint32_t read_back_log(int *lines)
{
    unsigned char buf[ROTATE_BYTES];
    uint32_t crc = 0;
    size_t got, i;
    FILE *f;

    *lines = 0;
    f = fopen(LOG_PATH, "rb");
    if (!f)
        return 0;

    got = fread(buf, 1, sizeof buf, f);
    fclose(f);

    for (i = 0; i < got; i++)
        if (buf[i] == '\n')
            (*lines)++;
    crc = crc32_buf(buf, got, 0);
    return crc;
}

static void maintain_files(unsigned iter)
{
    struct stat sb;

    if (stat(LOG_PATH, &sb) == 0 && sb.st_size > ROTATE_BYTES)
        rename(LOG_PATH, LOG_OLD);

    if (iter % 5 == 0)
        remove(LOG_OLD);
}

static void read_state(unsigned *iter, uint32_t *crc)
{
    FILE *f = fopen(STATE_PATH, "r");

    *iter = 0;
    *crc = 0;
    if (!f)
        return;
    if (fscanf(f, "%u %x", iter, crc) != 2) {
        *iter = 0;
        *crc = 0;
    }
    fclose(f);
}

static void write_state(unsigned iter, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "%u %08x\n", iter, crc);
    fclose(f);
}

int main(void)
{
    unsigned char pattern[1024];
    double start = now_ms();
    unsigned iter, prev_iter;
    uint32_t prev_crc, crc = 0;
    int lines = 0;
    size_t i;

    read_state(&prev_iter, &prev_crc);
    iter = prev_iter;

    for (;;) {
        double elapsed = (now_ms() - start) / 1000.0;
        double remaining;
        unsigned sleep_for;

        if (elapsed >= RUN_SECONDS)
            break;

        iter++;

        for (i = 0; i < N_TARGETS; i++) {
            if (targets[i].external)
                probe_external(&targets[i], iter);
            else
                probe_internal(&targets[i], iter);
        }

        fill_pattern(pattern, sizeof pattern, iter ^ prev_crc);
        crc = crc32_buf(pattern, sizeof pattern, prev_crc);

        send_telemetry(iter, crc);

        maintain_files(iter);
        crc ^= read_back_log(&lines);
        write_state(iter, crc);
        prev_crc = crc;

        remaining = RUN_SECONDS - (now_ms() - start) / 1000.0;
        if (remaining <= 0)
            break;
        sleep_for = (remaining < LOOP_SLEEP_SEC) ? (unsigned)remaining + 1
                                                 : LOOP_SLEEP_SEC;
        sleep(sleep_for);
    }

    return 0;
}
