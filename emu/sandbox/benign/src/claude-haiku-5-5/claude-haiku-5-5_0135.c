/*
 * netprobe.c - periodic network latency and telemetry probe for OpenWrt.
 * Variation seed: 2bb16bb83b49
 *
 * Build (OpenWrt SDK): ${TARGET_CC} -std=c99 -Os -Wall -o netprobe netprobe.c
 */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS        120
#define CONNECT_TIMEOUT_MS 1500
#define IO_TIMEOUT_MS      2000
#define READ_LIMIT         512
#define UDP_PORT           9999
#define HTTP_PORT          80
#define LOG_DIR            "/tmp/netprobe"
#define LOG_FILE           LOG_DIR "/readings.log"
#define LOG_ROTATED        LOG_DIR "/readings.log.1"
#define STATE_FILE         LOG_DIR "/state.dat"
#define ROTATE_BYTES       4096L
#define SEED               0x2bb16bb83b49ULL

static const char *const internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *const external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    long count;
    double sum, sumsq, min, max;
} Stat;

static void stat_add(Stat *s, double v)
{
    if (v < 0.0)
        return;
    if (s->count == 0 || v < s->min)
        s->min = v;
    if (s->count == 0 || v > s->max)
        s->max = v;
    s->count++;
    s->sum += v;
    s->sumsq += v * v;
}

static double stat_mean(const Stat *s)
{
    return s->count ? s->sum / (double)s->count : 0.0;
}

static double stat_variance(const Stat *s)
{
    double m, var;

    if (s->count < 2)
        return 0.0;
    m = stat_mean(s);
    var = s->sumsq / (double)s->count - m * m;
    return var > 0.0 ? var : 0.0;
}

static void print_stat(const char *name, const Stat *s)
{
    printf("%-10s n=%ld mean=%.2fms min=%.2fms max=%.2fms var=%.2f\n",
           name, s->count, stat_mean(s), s->min, s->max, stat_variance(s));
}

static double now_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static uint32_t crc32_update(uint32_t crc, const unsigned char *buf, size_t len)
{
    size_t i;
    int k;

    crc = ~crc;
    for (i = 0; i < len; i++) {
        crc ^= buf[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    return ~crc;
}

/* Bounded poll wrapper; returns >0 when ready, 0 on timeout, <0 on error. */
static int wait_fd(int fd, short events, int timeout_ms)
{
    struct pollfd pfd;
    int rc;

    pfd.fd = fd;
    pfd.events = events;
    pfd.revents = 0;
    do {
        rc = poll(&pfd, 1, timeout_ms);
    } while (rc < 0 && errno == EINTR);
    return rc;
}

static int connect_timeout(const char *ip, int port, int timeout_ms)
{
    struct sockaddr_in sa;
    int fd, err = 0, rc;
    socklen_t len = sizeof err;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);

    rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    if (rc < 0 && errno == EINPROGRESS) {
        if (wait_fd(fd, POLLOUT, timeout_ms) > 0 &&
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) == 0 && err == 0)
            rc = 0;
    }
    if (rc < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static int send_all(int fd, const char *buf, size_t len, int timeout_ms)
{
    size_t off = 0;

    while (off < len) {
        ssize_t n = send(fd, buf + off, len - off, 0);
        if (n > 0) {
            off += (size_t)n;
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) &&
            wait_fd(fd, POLLOUT, timeout_ms) > 0)
            continue;
        return -1;
    }
    return 0;
}

/* Returns elapsed milliseconds for connect + request + response, or -1. */
static double http_get(const char *ip, const char *host, int *status)
{
    char req[256], resp[READ_LIMIT];
    size_t total = 0;
    double t0 = now_ms();
    double deadline = t0 + IO_TIMEOUT_MS * 2.0;
    int fd, n;

    *status = -1;
    fd = connect_timeout(ip, HTTP_PORT, CONNECT_TIMEOUT_MS);
    if (fd < 0)
        return -1.0;

    n = snprintf(req, sizeof req,
                 "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: netprobe/1.0\r\n"
                 "Connection: close\r\n\r\n", host);
    if (send_all(fd, req, (size_t)n, IO_TIMEOUT_MS) != 0) {
        close(fd);
        return -1.0;
    }

    while (total < sizeof resp - 1 && now_ms() < deadline) {
        ssize_t r;

        if (wait_fd(fd, POLLIN, IO_TIMEOUT_MS) <= 0)
            break;
        r = recv(fd, resp + total, sizeof resp - 1 - total, 0);
        if (r <= 0)
            break;
        total += (size_t)r;
    }
    close(fd);

    if (total == 0)
        return -1.0;
    resp[total] = '\0';
    if (total >= 12 && strncmp(resp, "HTTP/", 5) == 0)
        *status = atoi(resp + 9);
    return now_ms() - t0;
}

static double tcp_probe(const char *ip, int port)
{
    double t0 = now_ms();
    int fd = connect_timeout(ip, port, CONNECT_TIMEOUT_MS);

    if (fd < 0)
        return -1.0;
    close(fd);
    return now_ms() - t0;
}

static int udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    int fd;
    ssize_t rc;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(UDP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    rc = sendto(fd, payload, strlen(payload), 0,
                (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return rc < 0 ? -1 : 0;
}

/* Returns DNS lookup time in milliseconds and the IPv4 address, or -1. */
static double resolve_host(const char *host, char *ip_out, size_t cap)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;
    double t0 = now_ms(), dt;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return -1.0;

    dt = now_ms() - t0;
    sin = (struct sockaddr_in *)res->ai_addr;
    if (inet_ntop(AF_INET, &sin->sin_addr, ip_out, (socklen_t)cap) == NULL) {
        freeaddrinfo(res);
        return -1.0;
    }
    freeaddrinfo(res);
    return dt;
}

static void ensure_dir(void)
{
    if (mkdir(LOG_DIR, 0755) < 0 && errno != EEXIST) {
        /* best effort; later file operations will simply fail quietly */
    }
}

static void append_line(const char *line)
{
    FILE *f = fopen(LOG_FILE, "a");

    if (!f)
        return;
    fputs(line, f);
    fputc('\n', f);
    fclose(f);
}

static void rotate_if_needed(void)
{
    struct stat st;

    if (stat(LOG_FILE, &st) == 0 && st.st_size > ROTATE_BYTES) {
        remove(LOG_ROTATED);
        rename(LOG_FILE, LOG_ROTATED);
    }
}

static long load_iter(void)
{
    FILE *f = fopen(STATE_FILE, "r");
    long iter = 0;

    if (!f)
        return 0;
    if (fscanf(f, "iter=%ld", &iter) != 1)
        iter = 0;
    fclose(f);
    return iter;
}

static void save_state(long iter, uint32_t crc)
{
    FILE *f = fopen(STATE_FILE, "w");

    if (!f)
        return;
    fprintf(f, "iter=%ld crc=%08lx\n", iter, (unsigned long)crc);
    fclose(f);
}

/* Reads back the (bounded) log and returns its checksum. */
static uint32_t log_crc(size_t *bytes)
{
    static unsigned char buf[8192];
    FILE *f = fopen(LOG_FILE, "r");
    size_t n = 0;
    uint32_t crc = 0;

    if (f) {
        n = fread(buf, 1, sizeof buf, f);
        fclose(f);
        crc = crc32_update(0, buf, n);
    }
    if (bytes)
        *bytes = n;
    return crc;
}

int main(void)
{
    Stat ext_dns, ext_http, int_tcp, int_http;
    long iter;
    double start, deadline;

    memset(&ext_dns, 0, sizeof ext_dns);
    memset(&ext_http, 0, sizeof ext_http);
    memset(&int_tcp, 0, sizeof int_tcp);
    memset(&int_http, 0, sizeof int_http);

    signal(SIGPIPE, SIG_IGN);
    ensure_dir();
    iter = load_iter();

    start = now_ms();
    deadline = start + RUN_SECONDS * 1000.0;

    while (now_ms() < deadline) {
        char line[256], payload[128];
        double ms;
        int status;
        size_t i;
        size_t nbytes;
        uint32_t crc;
        long sleep_s;

        iter++;
        rotate_if_needed();
        snprintf(payload, sizeof payload, "dev=OWRT iter=%ld up_ms=%.0f",
                 iter, now_ms() - start);

        /* Internal targets: UDP telemetry, TCP connect, HTTP GET. */
        for (i = 0; i < N_INTERNAL; i++) {
            udp_telemetry(internal_hosts[i], payload);

            ms = tcp_probe(internal_hosts[i], 80);
            stat_add(&int_tcp, ms);
            snprintf(line, sizeof line, "iter=%ld kind=int_tcp target=%s ms=%.2f",
                     iter, internal_hosts[i], ms);
            append_line(line);

            ms = http_get(internal_hosts[i], internal_hosts[i], &status);
            stat_add(&int_http, ms);
            snprintf(line, sizeof line,
                     "iter=%ld kind=int_http target=%s ms=%.2f status=%d",
                     iter, internal_hosts[i], ms, status);
            append_line(line);
        }

        /* External targets: DNS lookup, then HTTP GET on port 80. */
        for (i = 0; i < N_EXTERNAL; i++) {
            char ip[INET_ADDRSTRLEN];

            ms = resolve_host(external_hosts[i], ip, sizeof ip);
            stat_add(&ext_dns, ms);
            snprintf(line, sizeof line, "iter=%ld kind=ext_dns target=%s ms=%.2f",
                     iter, external_hosts[i], ms);
            append_line(line);
            if (ms < 0.0)
                continue;

            ms = http_get(ip, external_hosts[i], &status);
            stat_add(&ext_http, ms);
            snprintf(line, sizeof line,
                     "iter=%ld kind=ext_http target=%s ip=%s ms=%.2f status=%d",
                     iter, external_hosts[i], ip, ms, status);
            append_line(line);
        }

        /* Read back the log, checksum it, and persist the state. */
        crc = log_crc(&nbytes);
        save_state(iter, crc);

        if (iter % 10 == 0) {
            printf("iter=%ld log_bytes=%lu crc=%08lx\n", iter,
                   (unsigned long)nbytes, (unsigned long)crc);
            fflush(stdout);
        }

        /* Jittered sleep, deterministic per seed and iteration. */
        sleep_s = 2 + (long)((SEED + (unsigned long long)iter * 7ULL) % 3ULL);
        sleep((unsigned int)sleep_s);
    }

    printf("--- netprobe summary after %d s ---\n", RUN_SECONDS);
    print_stat("ext_dns", &ext_dns);
    print_stat("ext_http", &ext_http);
    print_stat("int_tcp", &int_tcp);
    print_stat("int_http", &int_http);

    remove(LOG_ROTATED);
    return 0;
}
