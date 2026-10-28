#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <math.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS           120
#define LOOP_SLEEP_MS         2000
#define CONNECT_TIMEOUT_MS    1500
#define IO_TIMEOUT_SEC        2
#define HTTP_TOTAL_TIMEOUT_MS 5000
#define HTTP_PORT             "80"
#define UDP_TELEMETRY_PORT    5514
#define TCP_PROBE_PORT        80
#define LOG_DIR               "/tmp/latmon"
#define LOG_PATH              "/tmp/latmon/latency.log"
#define LOG_ROTATED_PATH      "/tmp/latmon/latency.log.1"
#define STATE_PATH            "/tmp/latmon/state.txt"
#define LOG_MAX_BYTES         4096
#define LINE_MAX_LEN          256
#define RECV_BUF_SIZE        512

static const char *build_tag = "fee1e57e7c2e";

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

typedef struct {
    unsigned long count;
    double sum;
    double sumsq;
    double min;
    double max;
} stats_t;

static void stats_init(stats_t *s)
{
    s->count = 0;
    s->sum = 0.0;
    s->sumsq = 0.0;
    s->min = 0.0;
    s->max = 0.0;
}

static void stats_add(stats_t *s, double v)
{
    if (s->count == 0 || v < s->min)
        s->min = v;
    if (s->count == 0 || v > s->max)
        s->max = v;
    s->count++;
    s->sum += v;
    s->sumsq += v * v;
}

static double stats_mean(const stats_t *s)
{
    return s->count ? s->sum / (double)s->count : 0.0;
}

static double stats_variance(const stats_t *s)
{
    double m;
    if (!s->count)
        return 0.0;
    m = stats_mean(s);
    return s->sumsq / (double)s->count - m * m;
}

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static uint32_t crc32_update(uint32_t crc, const unsigned char *buf, size_t len)
{
    size_t i;
    int k;

    crc = ~crc;
    for (i = 0; i < len; i++) {
        crc ^= buf[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

/* Non-blocking connect bounded by timeout_ms. Returns 0 on success, -1 otherwise. */
static int connect_with_timeout(int fd, const struct sockaddr *sa, socklen_t len, int timeout_ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, sa, len);
    if (rc != 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t el = sizeof(err);

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = (err == 0) ? 0 : -1;
        } else {
            rc = -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return (rc == 0) ? 0 : -1;
}

static double tcp_probe_ms(const char *ip)
{
    struct sockaddr_in sa;
    double t0, dt;
    int fd, rc;

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TCP_PROBE_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1.0;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1.0;

    t0 = now_ms();
    rc = connect_with_timeout(fd, (struct sockaddr *)&sa, sizeof(sa), CONNECT_TIMEOUT_MS);
    dt = now_ms() - t0;
    close(fd);
    return (rc == 0) ? dt : -1.0;
}

static void udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(UDP_TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof(sa));
    close(fd);
}

static double dns_lookup_ms(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    double t0 = now_ms();

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0)
        return -1.0;
    freeaddrinfo(res);
    return now_ms() - t0;
}

/* Simple HTTP/1.0 GET on port 80. Returns elapsed ms, or -1 on failure. */
static double http_get_ms(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL, *ai;
    struct timeval tv;
    char req[256];
    char buf[RECV_BUF_SIZE];
    double t0 = now_ms();
    double dt;
    size_t total = 0;
    ssize_t r;
    int fd = -1;
    int n;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, HTTP_PORT, &hints, &res) != 0)
        return -1.0;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        if (connect_with_timeout(fd, ai->ai_addr, ai->ai_addrlen, CONNECT_TIMEOUT_MS) == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0)
        return -1.0;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    n = snprintf(req, sizeof(req),
                 "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: latmon/1.0\r\nConnection: close\r\n\r\n",
                 host);
    if (n <= 0 || send(fd, req, (size_t)n, 0) < 0) {
        close(fd);
        return -1.0;
    }

    while ((r = recv(fd, buf, sizeof(buf), 0)) > 0) {
        total += (size_t)r;
        if (now_ms() - t0 > HTTP_TOTAL_TIMEOUT_MS)
            break;
    }

    dt = now_ms() - t0;
    close(fd);
    return (total > 0) ? dt : -1.0;
}

static void ensure_log_dir(void)
{
    /* Fails harmlessly if the directory already exists. */
    mkdir(LOG_DIR, 0755);
}

static void append_log(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

static void rotate_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) != 0)
        return;
    if (st.st_size < LOG_MAX_BYTES)
        return;

    remove(LOG_ROTATED_PATH);
    rename(LOG_PATH, LOG_ROTATED_PATH);
}

/* Reads the log back, feeds valid readings into stats, and returns a CRC of the contents. */
static uint32_t read_back_log(stats_t *s)
{
    FILE *f = fopen(LOG_PATH, "r");
    char line[LINE_MAX_LEN];
    char kind[16];
    char target[64];
    double v;
    uint32_t crc = 0;

    if (!f)
        return 0;

    while (fgets(line, sizeof(line), f)) {
        crc = crc32_update(crc, (const unsigned char *)line, strlen(line));
        if (sscanf(line, "%15s %63s %lf", kind, target, &v) == 3 && v >= 0.0)
            stats_add(s, v);
    }
    fclose(f);
    return crc;
}

static unsigned long read_state_iteration(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned long it = 0;

    if (!f)
        return 0;
    if (fscanf(f, "iteration %lu", &it) != 1)
        it = 0;
    fclose(f);
    return it;
}

static void write_state(unsigned long iter, uint32_t crc, const stats_t *s)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "iteration %lu\ncrc %08lx\nmean %.3f\nvariance %.3f\ntag %s\n",
            iter, (unsigned long)crc, stats_mean(s), stats_variance(s), build_tag);
    fclose(f);
}

int main(void)
{
    double start = now_ms();
    unsigned long iter;
    uint32_t crc = 0;
    stats_t stats;
    char line[LINE_MAX_LEN];
    char payload[64];
    size_t i;

    ensure_log_dir();
    iter = read_state_iteration();

    while (now_ms() - start < RUN_SECONDS * 1000.0) {
        iter++;

        /* Internal targets: TCP connect latency and UDP telemetry. */
        for (i = 0; i < N_INTERNAL; i++) {
            double ms = tcp_probe_ms(internal_hosts[i]);

            snprintf(line, sizeof(line), "tcp %s %.2f\n", internal_hosts[i], ms);
            append_log(line);

            snprintf(payload, sizeof(payload), "iter=%lu ip=%s", iter, internal_hosts[i]);
            udp_telemetry(internal_hosts[i], payload);
        }

        /* One simple HTTP request to the internal gateway. */
        snprintf(line, sizeof(line), "http %s %.2f\n", internal_hosts[2],
                 http_get_ms(internal_hosts[2]));
        append_log(line);

        /* External targets: DNS resolution, then HTTP GET on port 80. */
        for (i = 0; i < N_EXTERNAL; i++) {
            double dns = dns_lookup_ms(external_hosts[i]);
            double http = http_get_ms(external_hosts[i]);

            snprintf(line, sizeof(line), "dns %s %.2f\n", external_hosts[i], dns);
            append_log(line);

            snprintf(line, sizeof(line), "http %s %.2f\n", external_hosts[i], http);
            append_log(line);
        }

        rotate_if_needed();

        /* Parse the log back and compute statistics and a checksum. */
        stats_init(&stats);
        crc = read_back_log(&stats);

        /* Light CPU work: a short mixing loop folded into the checksum. */
        {
            unsigned long k;
            uint32_t acc = crc;

            for (k = 0; k < 20000UL; k++)
                acc = acc * 1664525u + 1013904223u + (uint32_t)k;
            crc = acc ^ crc32_update(0, (const unsigned char *)&stats.count,
                                     sizeof(stats.count));
        }

        write_state(iter, crc, &stats);
        sleep_ms(LOOP_SLEEP_MS);
    }

    printf("done iterations=%lu\n", iter);
    return 0;
}
