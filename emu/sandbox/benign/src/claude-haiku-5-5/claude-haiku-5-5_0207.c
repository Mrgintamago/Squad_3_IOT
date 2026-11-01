/*
 * iot_telemetry.c
 * Sensor telemetry agent for an OpenWrt (musl libc) device.
 * Runs for about 120 seconds, then exits with status 0.
 */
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

#define SEED_STR          "6ce83ff2d15d"
#define RUN_SECONDS       120
#define MIN_SLEEP_S       3
#define MAX_SLEEP_S       6
#define SAMPLES_PER_ITER  32
#define IO_TIMEOUT_S      2
#define CONNECT_TIMEOUT_S 2
#define TELEMETRY_PORT    5683
#define CONTROL_PORT      8080
#define HTTP_PORT         80
#define LOG_PATH          "/tmp/iot_readings.log"
#define LOG_OLD_PATH      "/tmp/iot_readings.log.1"
#define STATE_PATH        "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES  8192

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

static uint64_t rng_state;

/* ---------- PRNG seeded from the variation string ---------- */

static void rng_seed(const char *s)
{
    uint64_t h = 1469598103934665603ULL; /* FNV-1a */
    for (; *s; s++) {
        h ^= (unsigned char)*s;
        h *= 1099511628211ULL;
    }
    rng_state = h ? h : 0x9E3779B97F4A7C15ULL;
}

static uint64_t rng_next(void)
{
    uint64_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    rng_state = x;
    return x;
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 11) / 9007199254740992.0;
}

/* ---------- checksums and statistics ---------- */

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static uint32_t adler32_buf(const unsigned char *p, size_t n)
{
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < n; i++) {
        a = (a + p[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

static double simple_sqrt(double v)
{
    if (v <= 0.0)
        return 0.0;
    double x = v;
    for (int i = 0; i < 30; i++)
        x = 0.5 * (x + v / x);
    return x;
}

static void stats(const double *v, int n, double *mean, double *sd)
{
    double sum = 0.0, sq = 0.0;
    for (int i = 0; i < n; i++)
        sum += v[i];
    *mean = sum / n;
    for (int i = 0; i < n; i++) {
        double d = v[i] - *mean;
        sq += d * d;
    }
    *sd = simple_sqrt(sq / n);
}

static double median(const double *v, int n)
{
    double tmp[SAMPLES_PER_ITER];
    memcpy(tmp, v, sizeof(double) * (size_t)n);
    for (int i = 1; i < n; i++) {
        double key = tmp[i];
        int j = i - 1;
        while (j >= 0 && tmp[j] > key) {
            tmp[j + 1] = tmp[j];
            j--;
        }
        tmp[j + 1] = key;
    }
    return (n % 2) ? tmp[n / 2] : 0.5 * (tmp[n / 2 - 1] + tmp[n / 2]);
}

/* ---------- sensor simulation ---------- */

static void gen_samples(double *t, double *h, double *p, int n)
{
    double tv = 21.0, hv = 45.0, pv = 1013.0;
    for (int i = 0; i < n; i++) {
        tv += (rng_unit() - 0.5) * 0.4;
        hv += (rng_unit() - 0.5) * 1.2;
        pv += (rng_unit() - 0.5) * 0.3;
        t[i] = tv;
        h[i] = hv;
        p[i] = pv;
    }
}

/* ---------- local log and state files under /tmp ---------- */

static int append_line(const char *line)
{
    int fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0)
        return -1;
    ssize_t w = write(fd, line, strlen(line));
    close(fd);
    return w < 0 ? -1 : 0;
}

static int read_last_line(char *out, size_t cap)
{
    FILE *f = fopen(LOG_PATH, "r");
    if (!f)
        return -1;
    char buf[512];
    int have = 0;
    while (fgets(buf, sizeof buf, f)) {
        strncpy(out, buf, cap - 1);
        out[cap - 1] = '\0';
        have = 1;
    }
    fclose(f);
    return have ? 0 : -1;
}

/* Line format: "<body> crc=XXXXXXXX"; the crc covers <body>. */
static int verify_line(const char *line)
{
    const char *sp = strrchr(line, ' ');
    if (!sp || strncmp(sp, " crc=", 5) != 0)
        return 0;
    unsigned int want = 0;
    if (sscanf(sp + 5, "%x", &want) != 1)
        return 0;
    size_t blen = (size_t)(sp - line);
    return crc32_buf((const unsigned char *)line, blen) == want;
}

static void rotate_if_big(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_OLD_PATH);
        rename(LOG_PATH, LOG_OLD_PATH);
    }
}

static void read_state(long *iter, uint32_t *running)
{
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return;
    long it = 0;
    unsigned int r = 0;
    if (fscanf(f, "iter=%ld\nrunning=%x", &it, &r) == 2) {
        *iter = it;
        *running = (uint32_t)r;
    }
    fclose(f);
}

static void write_state(long iter, uint32_t running)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iter=%ld\nrunning=%08x\n", iter, (unsigned int)running);
    fclose(f);
}

/* ---------- networking with bounded timeouts ---------- */

static int make_addr(const char *ip, uint16_t port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static int connect_timeout(const struct sockaddr_in *sa, int secs)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);

    int rc = connect(fd, (const struct sockaddr *)sa, sizeof *sa);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { secs, 0 };
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t elen = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, fl);
    struct timeval io = { IO_TIMEOUT_S, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
    return fd;
}

static void send_udp(const char *ip, const char *msg)
{
    struct sockaddr_in sa;
    if (make_addr(ip, TELEMETRY_PORT, &sa) < 0)
        return;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    struct timeval tv = { IO_TIMEOUT_S, 0 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    sendto(fd, msg, strlen(msg), 0, (const struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static void http_get(const char *host, const struct sockaddr_in *sa, const char *path)
{
    char req[256], resp[256];
    int fd = connect_timeout(sa, CONNECT_TIMEOUT_S);
    if (fd < 0)
        return;

    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                     path, host);
    if (n > 0 && (size_t)n < sizeof req)
        send(fd, req, (size_t)n, 0);

    /* Response is read and discarded; only reachability matters here. */
    recv(fd, resp, sizeof resp - 1, 0);
    close(fd);
}

static int resolve_ipv4(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res)
        return -1;
    int ok = (res->ai_addrlen >= sizeof *out);
    if (ok)
        memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return ok ? 0 : -1;
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    long iter = 0;
    uint32_t running = 0;
    char last[512];

    signal(SIGPIPE, SIG_IGN);
    rng_seed(SEED_STR);
    read_state(&iter, &running);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        iter++;

        /* Sensor readings and statistics */
        double t[SAMPLES_PER_ITER], h[SAMPLES_PER_ITER], p[SAMPLES_PER_ITER];
        gen_samples(t, h, p, SAMPLES_PER_ITER);

        double mean_t, sd_t;
        stats(t, SAMPLES_PER_ITER, &mean_t, &sd_t);
        double med_t = median(t, SAMPLES_PER_ITER);

        /* Checksum the readings before they leave the device */
        char body[256];
        snprintf(body, sizeof body,
                 "ts=%ld iter=%ld t=%.3f h=%.3f p=%.3f mean_t=%.3f sd_t=%.3f med_t=%.3f",
                 (long)time(NULL), iter,
                 t[SAMPLES_PER_ITER - 1], h[SAMPLES_PER_ITER - 1], p[SAMPLES_PER_ITER - 1],
                 mean_t, sd_t, med_t);
        uint32_t crc = crc32_buf((const unsigned char *)body, strlen(body));

        /* Persist the line and read it back to verify it */
        char line[320];
        snprintf(line, sizeof line, "%s crc=%08x\n", body, (unsigned int)crc);

        rotate_if_big();
        if (append_line(line) == 0 &&
            read_last_line(last, sizeof last) == 0 &&
            verify_line(last)) {
            running = ((running << 1) | (running >> 31)) ^ crc;
        }

        /* Telemetry to internal addresses */
        char msg[384];
        snprintf(msg, sizeof msg, "%s crc=%08x adler=%08x\n", body,
                 (unsigned int)crc,
                 (unsigned int)adler32_buf((const unsigned char *)body, strlen(body)));

        for (size_t i = 0; i < N_INTERNAL; i++) {
            send_udp(internal_hosts[i], msg);

            struct sockaddr_in sa;
            if (make_addr(internal_hosts[i], CONTROL_PORT, &sa) == 0) {
                int fd = connect_timeout(&sa, CONNECT_TIMEOUT_S);
                if (fd >= 0)
                    close(fd);
            }
        }

        struct sockaddr_in web;
        if (make_addr("192.168.1.1", HTTP_PORT, &web) == 0)
            http_get("192.168.1.1", &web, "/status");

        /* External lookups and plain HTTP GETs every third iteration */
        if (iter % 3 == 0) {
            for (size_t i = 0; i < N_EXTERNAL; i++) {
                struct sockaddr_in ext;
                if (resolve_ipv4(external_hosts[i], &ext) == 0)
                    http_get(external_hosts[i], &ext, "/");
            }
        }

        /* Housekeeping */
        if (iter % 10 == 0)
            remove(LOG_OLD_PATH);
        write_state(iter, running);

        /* Sleep with random jitter, never past the run window */
        long remaining = RUN_SECONDS - (long)difftime(time(NULL), start);
        if (remaining <= 0)
            break;
        long nap = MIN_SLEEP_S + (long)(rng_unit() * (MAX_SLEEP_S - MIN_SLEEP_S + 1));
        if (nap > remaining)
            nap = remaining;
        sleep((unsigned int)nap);
    }

    return 0;
}
