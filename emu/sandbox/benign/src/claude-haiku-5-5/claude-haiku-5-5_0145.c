/*
 * telemetry_probe.c - periodic network latency sampler and telemetry logger
 * for an OpenWrt IoT gateway. Plain C99, POSIX only, musl compatible.
 */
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

#define DEVICE_ID          "gw-3640eda7abb9"
#define RUN_SECONDS        120
#define LOOP_INTERVAL_S    10
#define IO_TIMEOUT_S       2
#define CONNECT_TIMEOUT_MS 1500
#define UDP_PORT           1514
#define LOG_DIR            "/tmp/telemetry"
#define LOG_FILE           LOG_DIR "/readings.log"
#define STATE_FILE         LOG_DIR "/state.dat"
#define MAX_LOG_BYTES      8192
#define REPLY_BUF          512
#define PATH_BUF           256

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

typedef struct {
    unsigned long count;
    double min_ms;
    double max_ms;
    double sum_ms;
} stats_t;

static double now_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec * 1000.0 + tv.tv_usec / 1000.0;
}

static void stats_add(stats_t *s, double v)
{
    if (s->count == 0 || v < s->min_ms) s->min_ms = v;
    if (s->count == 0 || v > s->max_ms) s->max_ms = v;
    s->sum_ms += v;
    s->count++;
}

static void report(const char *name, const stats_t *s)
{
    if (s->count == 0) {
        printf("%-5s no successful samples\n", name);
        return;
    }
    printf("%-5s n=%lu min=%.2f max=%.2f mean=%.2f ms\n",
           name, s->count, s->min_ms, s->max_ms, s->sum_ms / s->count);
}

/* Bitwise CRC-32 (IEEE 802.3), no lookup table to keep the code small. */
static uint32_t crc32_update(uint32_t crc, const unsigned char *p, size_t n)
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

static void ensure_dir(void)
{
    mkdir(LOG_DIR, 0755); /* EEXIST is fine */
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

/* Rotate the log once it exceeds MAX_LOG_BYTES; only touches files under /tmp. */
static void rotate_log(void)
{
    struct stat st;
    char old[PATH_BUF];

    if (stat(LOG_FILE, &st) != 0 || st.st_size <= MAX_LOG_BYTES)
        return;
    snprintf(old, sizeof old, "%s.1", LOG_FILE);
    remove(old);
    rename(LOG_FILE, old);
}

/* Read the log back and checksum it. */
static uint32_t log_checksum(void)
{
    static unsigned char buf[MAX_LOG_BYTES * 2];
    size_t n;
    FILE *f = fopen(LOG_FILE, "rb");

    if (!f)
        return 0;
    n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    return crc32_update(0, buf, n);
}

static unsigned long load_state(void)
{
    unsigned long v = 0;
    FILE *f = fopen(STATE_FILE, "r");

    if (!f)
        return 0;
    if (fscanf(f, "iters=%lu", &v) != 1)
        v = 0;
    fclose(f);
    return v;
}

static void save_state(unsigned long iters, uint32_t crc, uint32_t lcrc)
{
    FILE *f = fopen(STATE_FILE, "w");

    if (!f)
        return;
    fprintf(f, "iters=%lu crc=%08lx logcrc=%08lx\n",
            iters, (unsigned long)crc, (unsigned long)lcrc);
    fclose(f);
}

static struct addrinfo *resolve_host(const char *host, const char *port)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0)
        return NULL;
    return res;
}

/* Non-blocking connect bounded by timeout_ms. Returns a connected fd or -1. */
static int connect_timeout(const struct addrinfo *ai, int timeout_ms)
{
    int fd, flags, rc, err;
    fd_set wfds;
    struct timeval tv, io;
    socklen_t len;

    fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }
        err = 0;
        len = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    io.tv_sec = IO_TIMEOUT_S;
    io.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
    return fd;
}

/* Fire-and-forget UDP telemetry datagram. */
static int udp_telemetry(const char *ip, uint16_t port, const char *payload)
{
    struct sockaddr_in sa;
    ssize_t n;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return -1;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    n = sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return n < 0 ? -1 : 0;
}

/* TCP connection latency in ms, or -1 on failure. */
static double tcp_probe(const struct addrinfo *res)
{
    double t0 = now_ms();
    int fd = connect_timeout(res, CONNECT_TIMEOUT_MS);

    if (fd < 0)
        return -1.0;
    close(fd);
    return now_ms() - t0;
}

/* Minimal HTTP/1.0 GET. Returns total latency in ms, or -1; parses status code. */
static double http_get(const struct addrinfo *res, const char *host,
                       const char *path, int *status)
{
    char req[REPLY_BUF];
    char buf[REPLY_BUF];
    double t0 = now_ms();
    int fd, n, got_status = 0;
    ssize_t got;

    *status = 0;

    fd = connect_timeout(res, CONNECT_TIMEOUT_MS);
    if (fd < 0)
        return -1.0;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\n"
                 "User-Agent: telemetry-probe/1.0\r\nConnection: close\r\n\r\n",
                 path, host);
    if (n <= 0 || (size_t)n >= sizeof req || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1.0;
    }

    got = recv(fd, buf, sizeof buf - 1, 0);
    close(fd);
    if (got <= 0)
        return -1.0;

    buf[got] = '\0';
    if (sscanf(buf, "HTTP/%*d.%*d %d", &got_status) == 1)
        *status = got_status;

    return now_ms() - t0;
}

/* DNS lookup latency in ms; the resolved list is returned through out. */
static double dns_lookup(const char *host, struct addrinfo **out)
{
    double t0 = now_ms();

    *out = resolve_host(host, "80");
    if (!*out)
        return -1.0;
    return now_ms() - t0;
}

int main(void)
{
    stats_t s_udp = {0, 0.0, 0.0, 0.0};
    stats_t s_tcp = {0, 0.0, 0.0, 0.0};
    stats_t s_dns = {0, 0.0, 0.0, 0.0};
    stats_t s_http = {0, 0.0, 0.0, 0.0};
    char line[384];
    char summary[512];
    char payload[128];
    time_t start = time(NULL);
    unsigned long prior, iter = 0;
    uint32_t crc = 0, lcrc = 0;
    size_t i;

    ensure_dir();
    prior = load_state();

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        time_t ts;
        double remaining;
        unsigned int wait;

        iter++;
        ts = time(NULL);

        /* Internal endpoints: UDP telemetry, TCP attempt, HTTP request. */
        for (i = 0; i < N_INTERNAL; i++) {
            struct addrinfo *res;
            double t0;

            snprintf(payload, sizeof payload, "dev=%s seq=%lu ip=%s ts=%ld",
                     DEVICE_ID, iter, internal_hosts[i], (long)ts);
            t0 = now_ms();
            if (udp_telemetry(internal_hosts[i], UDP_PORT, payload) == 0)
                stats_add(&s_udp, now_ms() - t0);

            res = resolve_host(internal_hosts[i], "80");
            if (res) {
                int status = 0;
                double tcp = tcp_probe(res);
                double h = http_get(res, internal_hosts[i], "/", &status);

                if (tcp >= 0) stats_add(&s_tcp, tcp);
                if (h >= 0)   stats_add(&s_http, h);
                snprintf(line, sizeof line, "%ld,%s,tcp=%.2f,http=%.2f,status=%d",
                         (long)ts, internal_hosts[i], tcp, h, status);
                freeaddrinfo(res);
            } else {
                snprintf(line, sizeof line, "%ld,%s,unreachable",
                         (long)ts, internal_hosts[i]);
            }
            append_line(line);
        }

        /* External hosts: DNS lookup followed by HTTP GET on port 80. */
        for (i = 0; i < N_EXTERNAL; i++) {
            struct addrinfo *res = NULL;
            int status = 0;
            double dns = dns_lookup(external_hosts[i], &res);
            double h = -1.0;

            if (dns >= 0)
                stats_add(&s_dns, dns);
            if (res) {
                h = http_get(res, external_hosts[i], "/", &status);
                if (h >= 0)
                    stats_add(&s_http, h);
                freeaddrinfo(res);
            }
            snprintf(line, sizeof line, "%ld,%s,dns=%.2f,http=%.2f,status=%d",
                     (long)ts, external_hosts[i], dns, h, status);
            append_line(line);
        }

        /* CPU work: summarise this round and checksum it. */
        snprintf(summary, sizeof summary,
                 "iter=%lu udp=%lu tcp=%lu dns=%lu http=%lu mean_http=%.2f",
                 iter, s_udp.count, s_tcp.count, s_dns.count, s_http.count,
                 s_http.count ? s_http.sum_ms / s_http.count : 0.0);
        crc = crc32_update(crc, (const unsigned char *)summary, strlen(summary));

        /* Housekeeping: rotate and read back the log periodically. */
        if (iter % 3 == 0)
            rotate_log();
        if (iter % 2 == 0)
            lcrc = log_checksum();

        save_state(prior + iter, crc, lcrc);

        /* Sleep between iterations without overrunning the run window. */
        remaining = RUN_SECONDS - difftime(time(NULL), start);
        if (remaining <= 0)
            break;
        wait = remaining < LOOP_INTERVAL_S ? (unsigned int)(remaining + 1) : LOOP_INTERVAL_S;
        sleep(wait);
    }

    printf("%s run complete: iterations=%lu\n", DEVICE_ID, iter);
    report("udp", &s_udp);
    report("tcp", &s_tcp);
    report("dns", &s_dns);
    report("http", &s_http);
    return 0;
}
