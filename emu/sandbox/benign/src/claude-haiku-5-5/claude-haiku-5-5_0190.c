#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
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

#define RUN_SECONDS       120
#define LOG_PATH          "/tmp/iot_readings.log"
#define LOG_ROTATED       "/tmp/iot_readings.log.1"
#define STATE_PATH        "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES  (16L * 1024L)
#define SEED              0x9c12f787U
#define CONNECT_MS        800
#define IO_TIMEOUT_SEC    2
#define UDP_PORT          9000
#define HTTP_PORT         80
#define UDP_EVERY         3
#define INTERNAL_EVERY    5
#define EXTERNAL_EVERY    7
#define CHECKSUM_EVERY    4
#define SUMMARY_EVERY     10
#define RECV_MAX          1024
#define RECV_CAP          (64L * 1024L)

static const char *const internal_hosts[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *const external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    double min;
    double max;
    double sum;
    unsigned long n;
} stats_t;

static uint32_t rng_state = SEED;

/* xorshift32: small deterministic PRNG, avoids rand_r portability issues */
static uint32_t rng_next(void) {
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static double rng_range(double lo, double hi) {
    return lo + (hi - lo) * ((double)rng_next() / 4294967296.0);
}

/* Simulated sensors */
static void read_sensors(double *temp, double *hum) {
    *temp = rng_range(15.0, 35.0);
    *hum = rng_range(30.0, 70.0);
}

/* CRC-32 (reflected, polynomial 0xEDB88320), raw state form */
static uint32_t crc32_update(uint32_t crc, const unsigned char *buf, size_t len) {
    for (size_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return crc;
}

static uint32_t crc32_buf(const unsigned char *buf, size_t len) {
    return ~crc32_update(0xFFFFFFFFu, buf, len);
}

static uint32_t file_crc(const char *path) {
    unsigned char buf[512];
    uint32_t crc = 0xFFFFFFFFu;
    size_t r;
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    while ((r = fread(buf, 1, sizeof buf, f)) > 0)
        crc = crc32_update(crc, buf, r);
    fclose(f);
    return ~crc;
}

static void stats_add(stats_t *s, double v) {
    if (v < s->min) s->min = v;
    if (v > s->max) s->max = v;
    s->sum += v;
    s->n++;
}

static void set_io_timeout(int fd) {
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Connect with a bounded timeout; leaves the socket in blocking mode on success */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int ms) {
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS)
        return -1;

    if (rc < 0) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t el = sizeof err;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0)
            return -1;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) < 0 || err != 0)
            return -1;
    }

    if (fcntl(fd, F_SETFL, flags) < 0)
        return -1;
    set_io_timeout(fd);
    return 0;
}

/* Send a minimal HTTP/1.0 GET and drain the response (bounded) */
static long http_get(int fd, const char *host, const char *path) {
    char req[256];
    char buf[RECV_MAX];
    long total = 0;
    int n;
    ssize_t r;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n <= 0 || (size_t)n >= sizeof req)
        return -1;
    if (send(fd, req, (size_t)n, 0) != n)
        return -1;

    for (;;) {
        r = recv(fd, buf, sizeof buf, 0);
        if (r <= 0)
            break;
        total += (long)r;
        if (total > RECV_CAP)
            break;
    }
    return total;
}

static void send_udp_telemetry(const char *ip, const char *msg, size_t len) {
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(UDP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        set_io_timeout(fd);
        sendto(fd, msg, len, 0, (struct sockaddr *)&sa, sizeof sa);
    }
    close(fd);
}

static void tcp_http_internal(const char *ip) {
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0)
        return;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(HTTP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1 &&
        connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, CONNECT_MS) == 0) {
        http_get(fd, ip, "/status");
    }
    close(fd);
}

static void http_external(const char *host) {
    struct addrinfo hints, *res = NULL, *ai;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        if (connect_timeout(fd, ai->ai_addr, ai->ai_addrlen, CONNECT_MS) == 0) {
            http_get(fd, host, "/");
            close(fd);
            break;
        }
        close(fd);
    }
    freeaddrinfo(res);
}

static void append_line(const char *line) {
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fputs(line, f);
    fputc('\n', f);
    fclose(f);
}

static void maybe_rotate(void) {
    struct stat st;
    if (stat(LOG_PATH, &st) != 0 || st.st_size < LOG_ROTATE_BYTES)
        return;
    unlink(LOG_ROTATED);
    rename(LOG_PATH, LOG_ROTATED);
}

static unsigned long load_state(void) {
    unsigned long seq = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (f) {
        if (fscanf(f, "%lu", &seq) != 1)
            seq = 0;
        fclose(f);
    }
    return seq;
}

static void save_state(unsigned long seq, uint32_t crc) {
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "%lu %08lX\n", seq, (unsigned long)crc);
    fclose(f);
}

int main(void) {
    unsigned long seq = load_state();
    unsigned long iter = 0;
    uint32_t last_crc = 0;
    stats_t st = {1e9, -1e9, 0.0, 0};
    time_t start = time(NULL);

    rng_state ^= (uint32_t)seq;
    if (rng_state == 0)
        rng_state = SEED;

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        double t, h;
        char body[160];
        char line[200];
        double pt = 0.0, ph = 0.0;
        unsigned long ps = 0;
        uint32_t crc;
        int n;

        /* Sense and format telemetry */
        read_sensors(&t, &h);
        seq++;
        n = snprintf(body, sizeof body, "dev=ow-3a7 seq=%lu t=%.2f h=%.2f up=%ld",
                     seq, t, h, (long)difftime(time(NULL), start));
        if (n <= 0 || (size_t)n >= sizeof body)
            continue;

        /* CPU work: parse back the record and checksum it */
        if (sscanf(body, "dev=%*s seq=%lu t=%lf h=%lf", &ps, &pt, &ph) == 3 && ps == seq)
            stats_add(&st, pt + ph * 0.0);

        crc = crc32_buf((const unsigned char *)body, strlen(body));
        snprintf(line, sizeof line, "%s crc=%08lX", body, (unsigned long)crc);
        append_line(line);

        /* Periodic network activity */
        if (iter % UDP_EVERY == 0)
            send_udp_telemetry(internal_hosts[iter % N_INTERNAL], line, strlen(line));

        if (iter % INTERNAL_EVERY == 0)
            tcp_http_internal(internal_hosts[(iter / INTERNAL_EVERY) % N_INTERNAL]);

        if (iter % EXTERNAL_EVERY == 0)
            http_external(external_hosts[(iter / EXTERNAL_EVERY) % N_EXTERNAL]);

        /* Periodic disk activity: rotate, read back, summarize */
        if (iter % CHECKSUM_EVERY == 0) {
            maybe_rotate();
            last_crc = file_crc(LOG_PATH);
        }

        if (iter % SUMMARY_EVERY == 0 && st.n > 0) {
            char summary[160];
            snprintf(summary, sizeof summary,
                     "summary seq=%lu n=%lu tmin=%.2f tmax=%.2f tmean=%.2f",
                     seq, st.n, st.min, st.max, st.sum / (double)st.n);
            append_line(summary);
        }

        save_state(seq, last_crc);
        iter++;
        sleep(1);
    }

    /* Clean up our own rotated file inside /tmp */
    unlink(LOG_ROTATED);
    return 0;
}
