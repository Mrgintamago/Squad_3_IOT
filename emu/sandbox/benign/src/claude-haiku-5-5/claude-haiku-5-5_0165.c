#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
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

#define RUN_SECONDS          120
#define ITER_SLEEP_SEC       4
#define IO_TIMEOUT_SEC       2
#define CONNECT_TIMEOUT_SEC  2
#define TELEMETRY_PORT       9999
#define MAX_SAMPLES          64
#define ROTATE_BYTES         4096
#define VERIFY_EVERY         5

#define DATA_DIR             "/tmp/iotprobe"
#define LOG_PATH             DATA_DIR "/latency.log"
#define ROTATED_PATH         DATA_DIR "/latency.log.1"
#define STATE_PATH           DATA_DIR "/state.dat"

#define FNV_OFFSET           2166136261u
#define FNV_PRIME            16777619u

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
#define NUM_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))

static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define NUM_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

static unsigned g_seq;
static unsigned long g_ok;
static unsigned long g_fail;
static uint32_t g_checksum = FNV_OFFSET;
static long g_samples[MAX_SAMPLES];
static int g_nsamples;
static int g_sidx;

static uint32_t fnv1a(uint32_t h, const void *data, size_t len)
{
    const unsigned char *p = data;
    while (len--) {
        h ^= *p++;
        h *= FNV_PRIME;
    }
    return h;
}

static long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static void make_addr(struct sockaddr_in *sa, const char *ip, unsigned short port)
{
    memset(sa, 0, sizeof(*sa));
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    inet_pton(AF_INET, ip, &sa->sin_addr);
}

static int resolve_ipv4(const char *name, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(name, "80", &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;

    memcpy(out, res->ai_addr, sizeof(*out));
    freeaddrinfo(res);
    return 0;
}

/* Non-blocking connect with a hard timeout; returns a blocking fd or -1. */
static int connect_timeout(const struct sockaddr_in *sa, int timeout_sec)
{
    int fd, flags, err = 0;
    socklen_t len = sizeof(err);
    fd_set wfds;
    struct timeval tv;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, (const struct sockaddr *)sa, sizeof(*sa)) < 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    return fd;
}

static long tcp_probe(const struct sockaddr_in *sa)
{
    long start = now_ms();
    int fd = connect_timeout(sa, CONNECT_TIMEOUT_SEC);
    if (fd < 0)
        return -1;
    close(fd);
    return now_ms() - start;
}

static long http_probe(const struct sockaddr_in *sa, const char *host, int *status)
{
    char req[256];
    char resp[256];
    long start = now_ms();
    long elapsed;
    ssize_t n;
    int fd, code = 0;

    *status = 0;

    fd = connect_timeout(sa, CONNECT_TIMEOUT_SEC);
    if (fd < 0)
        return -1;

    snprintf(req, sizeof(req),
             "GET / HTTP/1.1\r\nHost: %s\r\nUser-Agent: iotprobe/1.0\r\n"
             "Connection: close\r\n\r\n", host);

    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    n = recv(fd, resp, sizeof(resp) - 1, 0);
    elapsed = now_ms() - start;
    close(fd);

    if (n <= 0)
        return -1;

    resp[n] = '\0';
    if (sscanf(resp, "HTTP/%*d.%*d %d", &code) == 1)
        *status = code;

    return elapsed;
}

static void send_telemetry(unsigned seq)
{
    char pkt[160];
    struct sockaddr_in dst;
    uint32_t ck;
    int fd, n;
    size_t i;

    ck = fnv1a(FNV_OFFSET, &seq, sizeof(seq));
    n = snprintf(pkt, sizeof(pkt),
                 "{\"dev\":\"owrt-probe\",\"seq\":%u,\"t\":%ld,\"ck\":\"%08lx\"}",
                 seq, (long)time(NULL), (unsigned long)ck);

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    for (i = 0; i < NUM_INTERNAL; i++) {
        make_addr(&dst, internal_hosts[i], TELEMETRY_PORT);
        sendto(fd, pkt, (size_t)n, 0, (const struct sockaddr *)&dst, sizeof(dst));
    }
    close(fd);
}

static void write_line(const char *line)
{
    struct stat st;
    FILE *f;
    size_t len = strlen(line);

    g_checksum = fnv1a(g_checksum, line, len);

    if (stat(LOG_PATH, &st) == 0 && st.st_size > ROTATE_BYTES) {
        unlink(ROTATED_PATH);
        rename(LOG_PATH, ROTATED_PATH);
    }

    f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

static void push_sample(long v)
{
    g_samples[g_sidx] = v;
    g_sidx = (g_sidx + 1) % MAX_SAMPLES;
    if (g_nsamples < MAX_SAMPLES)
        g_nsamples++;
}

static void record(unsigned seq, const char *target, const char *op, long rtt, int status)
{
    char line[256];
    int n;

    n = snprintf(line, sizeof(line),
                 "%ld seq=%u target=%s op=%s rtt_ms=%ld status=%d\n",
                 (long)time(NULL), seq, target, op, rtt, status);
    if (n > 0)
        write_line(line);

    if (rtt >= 0) {
        g_ok++;
        push_sample(rtt);
    } else {
        g_fail++;
    }
}

static void print_stats(unsigned seq)
{
    char line[256];
    double mean = 0.0, mad = 0.0;
    long sum = 0, mn = LONG_MAX, mx = LONG_MIN;
    int i;

    if (g_nsamples == 0)
        return;

    for (i = 0; i < g_nsamples; i++) {
        sum += g_samples[i];
        if (g_samples[i] < mn) mn = g_samples[i];
        if (g_samples[i] > mx) mx = g_samples[i];
    }
    mean = (double)sum / g_nsamples;
    for (i = 0; i < g_nsamples; i++) {
        double d = g_samples[i] - mean;
        mad += (d < 0) ? -d : d;
    }
    mad /= g_nsamples;

    snprintf(line, sizeof(line),
             "%ld seq=%u stats n=%d mean_ms=%.2f mad_ms=%.2f min=%ld max=%ld\n",
             (long)time(NULL), seq, g_nsamples, mean, mad, mn, mx);
    write_line(line);
}

static void verify_log(unsigned seq)
{
    FILE *f;
    char buf[256];
    char line[320];
    unsigned long lines = 0;
    uint32_t h = FNV_OFFSET;
    size_t n;

    f = fopen(LOG_PATH, "r");
    if (!f)
        return;

    while (fgets(buf, sizeof(buf), f)) {
        lines++;
        h = fnv1a(h, buf, strlen(buf));
    }
    fclose(f);

    snprintf(line, sizeof(line),
             "%ld seq=%u verify lines=%lu crc=%08lx\n",
             (long)time(NULL), seq, lines, (unsigned long)h);
    n = strlen(line);
    (void)n;
    write_line(line);
}

static void load_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned seq = 0;
    unsigned long ok = 0, fail = 0;

    if (!f)
        return;
    if (fscanf(f, "%u %lu %lu", &seq, &ok, &fail) == 3) {
        g_seq = seq;
        g_ok = ok;
        g_fail = fail;
    }
    fclose(f);
}

static void save_state(void)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "%u %lu %lu\n", g_seq, g_ok, g_fail);
    fclose(f);
}

static void sleep_remaining(long start)
{
    long left = RUN_SECONDS - (now_ms() - start) / 1000L;
    unsigned int s = ITER_SLEEP_SEC;

    if (left <= 0)
        return;
    if (left < (long)s)
        s = (unsigned int)left;
    sleep(s);
}

int main(void)
{
    long start = now_ms();
    unsigned seq;
    size_t i;

    mkdir(DATA_DIR, 0755);
    load_state();

    while (now_ms() - start < RUN_SECONDS * 1000L) {
        seq = ++g_seq;

        send_telemetry(seq);

        for (i = 0; i < NUM_INTERNAL; i++) {
            struct sockaddr_in sa;
            int status = 0;
            long rtt;

            make_addr(&sa, internal_hosts[i], 80);
            rtt = tcp_probe(&sa);
            record(seq, internal_hosts[i], "tcp", rtt, 0);

            if (rtt >= 0) {
                rtt = http_probe(&sa, internal_hosts[i], &status);
                record(seq, internal_hosts[i], "http", rtt, status);
            }
        }

        for (i = 0; i < NUM_EXTERNAL; i++) {
            struct sockaddr_in sa;
            int status = 0;
            long rtt;

            if (resolve_ipv4(external_hosts[i], &sa) != 0) {
                record(seq, external_hosts[i], "dns", -1, 0);
                continue;
            }
            rtt = http_probe(&sa, external_hosts[i], &status);
            record(seq, external_hosts[i], "http", rtt, status);
        }

        print_stats(seq);

        if (seq % VERIFY_EVERY == 0)
            verify_log(seq);

        save_state();
        sleep_remaining(start);
    }

    save_state();
    return 0;
}
