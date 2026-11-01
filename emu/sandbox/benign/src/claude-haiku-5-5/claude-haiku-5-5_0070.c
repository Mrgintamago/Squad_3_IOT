#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <netdb.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define RUN_SECONDS       120
#define LOOP_SLEEP_MS    4000
#define CONNECT_TIMEOUT_MS 1000
#define IO_TIMEOUT_SEC      1
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define READING_PATH     "/tmp/iot_readings.csv"
#define STATE_PATH       "/tmp/iot_state.txt"
#define LOG_MAX_BYTES    16384
#define UDP_PORT          9001
#define TCP_PORT          8080
#define DELETE_EVERY        10
#define SEED 0x3739c09d2561ULL

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    double temperature;
    double humidity;
} reading_t;

typedef struct {
    unsigned long count;
    double sum_t;
    double min_t;
    double max_t;
    uint16_t crc;
} summary_t;

static uint64_t rng_state = SEED;

static uint32_t next_rand(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state >> 16);
}

static double rand_unit(void)
{
    return (next_rand() % 10000) / 10000.0;
}

static double now_sec(void)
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
    nanosleep(&ts, NULL);
}

static uint16_t fletcher16(const unsigned char *d, size_t n)
{
    uint32_t s1 = 0, s2 = 0;
    for (size_t i = 0; i < n; i++) {
        s1 = (s1 + d[i]) % 255;
        s2 = (s2 + s1) % 255;
    }
    return (uint16_t)((s2 << 8) | s1);
}

/* ---------- simulated sensors ---------- */

static reading_t read_sensors(void)
{
    reading_t r;
    r.temperature = 18.0 + rand_unit() * 12.0;
    r.humidity = 35.0 + rand_unit() * 40.0;
    return r;
}

/* ---------- networking helpers ---------- */

static int connect_timeout(const struct sockaddr *sa, socklen_t len, int type, int timeout_ms)
{
    int fd = socket(sa->sa_family, type, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        struct pollfd p;
        p.fd = fd;
        p.events = POLLOUT;
        p.revents = 0;
        if (poll(&p, 1, timeout_ms) <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t el = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

static void set_io_timeout(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Resolves a host name or dotted IPv4 literal and connects with a timeout. */
static int resolve_connect(const char *host, const char *port, int type, int timeout_ms)
{
    struct addrinfo hints, *res, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = type;

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai && fd < 0; ai = ai->ai_next)
        fd = connect_timeout(ai->ai_addr, ai->ai_addrlen, type, timeout_ms);

    freeaddrinfo(res);
    return fd;
}

static int send_udp_telemetry(const char *host, const char *msg, size_t len)
{
    int fd = resolve_connect(host, "9001", SOCK_DGRAM, CONNECT_TIMEOUT_MS);
    if (fd < 0)
        return -1;

    set_io_timeout(fd);
    ssize_t sent = send(fd, msg, len, 0);
    close(fd);
    return sent < 0 ? -1 : 0;
}

static int tcp_probe(const char *host)
{
    int fd = resolve_connect(host, "8080", SOCK_STREAM, CONNECT_TIMEOUT_MS);
    if (fd < 0)
        return -1;
    close(fd);
    return 0;
}

/* Performs a simple HTTP/1.1 GET and returns the status code, or -1 on failure. */
static int http_get(const char *host, const char *path)
{
    int fd = resolve_connect(host, "80", SOCK_STREAM, CONNECT_TIMEOUT_MS);
    if (fd < 0)
        return -1;

    set_io_timeout(fd);

    char req[512];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.1\r\n"
                     "Host: %s\r\n"
                     "User-Agent: iot-sensor/1.0\r\n"
                     "Connection: close\r\n\r\n",
                     path, host);

    ssize_t sent = send(fd, req, (size_t)n, 0);

    char buf[256];
    ssize_t got = recv(fd, buf, sizeof buf - 1, 0);
    close(fd);

    if (sent < 0 || got <= 0)
        return -1;

    buf[got] = '\0';
    int code = -1;
    if (sscanf(buf, "HTTP/%*d.%*d %d", &code) != 1)
        return -1;
    return code;
}

static void network_round(unsigned long iter, const reading_t *r)
{
    char msg[256];
    int n = snprintf(msg, sizeof msg,
                     "{\"dev\":\"sensor-%02lu\",\"seq\":%lu,\"t\":%.2f,\"h\":%.2f}",
                     iter % 100, iter, r->temperature, r->humidity);

    for (size_t i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
        send_udp_telemetry(internal_hosts[i], msg, (size_t)n);
        tcp_probe(internal_hosts[i]);
        http_get(internal_hosts[i], "/status");
    }

    for (size_t i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
        http_get(external_hosts[i], "/");
    }
}

/* ---------- file handling under /tmp ---------- */

static void append_reading(const reading_t *r, unsigned long iter)
{
    FILE *f = fopen(READING_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%lu,%.2f,%.2f\n", iter, r->temperature, r->humidity);
    fclose(f);
}

static void append_log(unsigned long iter, const reading_t *r, uint16_t crc)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "iter=%lu t=%.2f h=%.2f crc=%04x\n", iter, r->temperature, r->humidity, crc);
    fclose(f);
}

/* Reads the readings file back, computing basic statistics and a checksum. */
static void summarize_readings(summary_t *s)
{
    memset(s, 0, sizeof *s);
    s->min_t = 1e9;
    s->max_t = -1e9;

    FILE *f = fopen(READING_PATH, "rb");
    if (!f)
        return;

    char line[128];
    unsigned char *all = NULL;
    size_t cap = 0, len = 0;

    while (fgets(line, sizeof line, f)) {
        unsigned long ts;
        double t, h;
        if (sscanf(line, "%lu,%lf,%lf", &ts, &t, &h) == 3) {
            s->count++;
            s->sum_t += t;
            if (t < s->min_t) s->min_t = t;
            if (t > s->max_t) s->max_t = t;
        }

        size_t l = strlen(line);
        if (len + l > cap) {
            size_t nc = (len + l) * 2;
            unsigned char *p = realloc(all, nc);
            if (!p)
                break;
            all = p;
            cap = nc;
        }
        memcpy(all + len, line, l);
        len += l;
    }

    fclose(f);
    s->crc = fletcher16(all, len);
    free(all);
}

static void rotate_if_needed(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size <= LOG_MAX_BYTES)
        return;

    char old[256];
    snprintf(old, sizeof old, "%s.1", path);
    remove(old);
    rename(path, old);
}

static unsigned long load_state(void)
{
    unsigned long iter = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (f) {
        if (fscanf(f, "%lu", &iter) != 1)
            iter = 0;
        fclose(f);
    }
    return iter;
}

static void save_state(unsigned long iter)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "%lu\n", iter);
    fclose(f);
}

/* ---------- main loop ---------- */

int main(void)
{
    const double start = now_sec();
    unsigned long iter = load_state();

    while (now_sec() - start < RUN_SECONDS) {
        reading_t r = read_sensors();

        append_reading(&r, iter);

        summary_t s;
        summarize_readings(&s);

        append_log(iter, &r, s.crc);
        network_round(iter, &r);

        rotate_if_needed(LOG_PATH);
        rotate_if_needed(READING_PATH);

        if (iter % DELETE_EVERY == DELETE_EVERY - 1) {
            remove(READING_PATH);
        }

        save_state(iter);
        iter++;

        double remaining = RUN_SECONDS - (now_sec() - start);
        if (remaining <= 0)
            break;

        long sleep_for = LOOP_SLEEP_MS;
        if (remaining * 1000.0 < sleep_for)
            sleep_for = (long)(remaining * 1000.0);
        sleep_ms(sleep_for);
    }

    save_state(iter);
    return 0;
}
