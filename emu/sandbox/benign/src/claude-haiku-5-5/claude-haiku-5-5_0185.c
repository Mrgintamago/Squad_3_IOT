/*
 * latency_monitor.c
 *
 * Periodic network latency sampler for an OpenWrt (musl libc) device.
 * Each cycle it:
 *   - sends UDP telemetry and TCP/HTTP probes to internal gateways,
 *   - resolves and fetches a few external hosts over HTTP (port 80),
 *   - appends readings to a CSV log under /tmp and rotates it when large,
 *   - reads the log back to compute statistics and a CRC,
 *   - writes a small state file and a rolling set of scratch files in /tmp.
 *
 * Build: gcc -std=c99 -Wall -Wextra -O2 -o latency_monitor latency_monitor.c
 * Runs for about RUN_SECONDS, then exits with status 0.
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

#define RUN_SECONDS        120
#define CYCLE_SLEEP_SEC    5
#define CONNECT_TIMEOUT_MS 1000
#define IO_TIMEOUT_SEC     1
#define HTTP_BUF_SIZE      1024
#define MAX_LOG_BYTES      8192
#define BURST_SIZE         2048
#define BURST_KEEP         3
#define WORK_DIR           "/tmp/latency_monitor"
#define READINGS_PATH      WORK_DIR "/readings.csv"
#define READINGS_OLD_PATH  WORK_DIR "/readings.csv.1"
#define STATE_PATH         WORK_DIR "/state.txt"
#define STATE_TMP_PATH     WORK_DIR "/state.tmp"
#define TELEMETRY_PORT     5140
#define VARIATION_SEED     0xe84d8517u

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

/* Monotonic clock in milliseconds. */
static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

/* Bitwise CRC-32 (IEEE polynomial), chainable across buffers. */
static uint32_t crc32_update(uint32_t crc, const unsigned char *p, size_t n)
{
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

/*
 * Connect a socket with a bounded wait, then restore blocking mode and
 * set send/receive timeouts so later I/O cannot block forever.
 */
static int connect_with_timeout(int fd, const struct sockaddr *sa, socklen_t len, int timeout_ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    int rc = connect(fd, sa, len);
    if (rc < 0) {
        if (errno != EINPROGRESS)
            return -1;

        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { timeout_ms / 1000, (timeout_ms % 1000) * 1000 };
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0)
            return -1;

        int err = 0;
        socklen_t elen = sizeof err;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0)
            return -1;
    }

    if (fcntl(fd, F_SETFL, flags) < 0)
        return -1;

    struct timeval io = { IO_TIMEOUT_SEC, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
    return 0;
}

/* TCP connect latency to ip:port in ms, or -1.0 on failure. */
static double tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1.0;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1.0;

    double t0 = now_ms();
    int ok = connect_with_timeout(fd, (struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT_MS);
    double dt = now_ms() - t0;
    close(fd);
    return ok == 0 ? dt : -1.0;
}

/* Fire-and-forget UDP telemetry datagram. Failures are ignored. */
static void udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/*
 * HTTP GET on port 80. Returns time-to-first-response in ms, or -1.0.
 * *dns_ms_out receives the resolution time (near zero for IP literals).
 * Name resolution is bounded by the system resolver timeout.
 */
static double http_fetch(const char *host, int *status_out, double *dns_ms_out)
{
    struct addrinfo hints, *res = NULL, *ai;
    char req[256];
    char buf[HTTP_BUF_SIZE];

    *status_out = -1;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    double t0 = now_ms();
    int gai = getaddrinfo(host, "80", &hints, &res);
    *dns_ms_out = now_ms() - t0;
    if (gai != 0)
        return -1.0;

    int fd = -1;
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

    snprintf(req, sizeof req,
             "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: latency-monitor/1.0\r\nConnection: close\r\n\r\n",
             host);

    double t_req = now_ms();
    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1.0;
    }

    ssize_t n = recv(fd, buf, sizeof buf - 1, 0);
    double lat = now_ms() - t_req;
    close(fd);

    if (n <= 0)
        return -1.0;

    buf[n] = '\0';
    if (n >= 12 && strncmp(buf, "HTTP/1.", 7) == 0)
        *status_out = atoi(buf + 9);

    return lat;
}

/* Append one reading row to the CSV log. */
static void record(long seq, const char *target, const char *kind, double ms, int status)
{
    FILE *f = fopen(READINGS_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%ld,%s,%s,%.3f,%d\n", seq, target, kind, ms, status);
    fclose(f);
}

/* Keep the log bounded: move the current file aside once it grows past the limit. */
static void rotate_if_needed(void)
{
    struct stat st;
    if (stat(READINGS_PATH, &st) != 0 || st.st_size < MAX_LOG_BYTES)
        return;
    unlink(READINGS_OLD_PATH);
    rename(READINGS_PATH, READINGS_OLD_PATH);
}

/*
 * Read the log back, compute min/max/mean/variance of successful latencies
 * (Welford's method) and return a CRC over the file contents.
 */
static uint32_t summarize_log(long seq)
{
    FILE *f = fopen(READINGS_PATH, "r");
    char line[256];
    uint32_t crc = VARIATION_SEED;
    double mean = 0.0, m2 = 0.0, mn = 0.0, mx = 0.0;
    long cnt = 0;

    if (!f)
        return crc;

    while (fgets(line, sizeof line, f)) {
        long s;
        char target[64], kind[16];
        double ms;
        int status;

        crc = crc32_update(crc, (const unsigned char *)line, strlen(line));
        if (sscanf(line, "%ld,%63[^,],%15[^,],%lf,%d", &s, target, kind, &ms, &status) == 5 && ms >= 0.0) {
            cnt++;
            double delta = ms - mean;
            mean += delta / cnt;
            m2 += delta * (ms - mean);
            if (cnt == 1 || ms < mn) mn = ms;
            if (cnt == 1 || ms > mx) mx = ms;
        }
    }
    fclose(f);

    if (cnt > 0) {
        printf("cycle=%ld samples=%ld min=%.3f max=%.3f mean=%.3f var=%.3f\n",
               seq, cnt, mn, mx, mean, m2 / cnt);
    }
    return crc;
}

/*
 * Generate a pseudo-random scratch file, read it back, checksum it,
 * and delete the one written BURST_KEEP cycles ago.
 */
static uint32_t scratch_burst(long seq, uint32_t prev_crc)
{
    unsigned char buf[BURST_SIZE];
    unsigned char back[BURST_SIZE];
    char path[128];
    uint32_t lcg = VARIATION_SEED ^ (uint32_t)seq;
    uint32_t crc = prev_crc;

    for (size_t i = 0; i < sizeof buf; i++) {
        lcg = lcg * 1664525u + 1013904223u;
        buf[i] = (unsigned char)(lcg >> 24);
    }

    snprintf(path, sizeof path, WORK_DIR "/burst_%ld.bin", seq);

    FILE *f = fopen(path, "wb");
    if (f) {
        fwrite(buf, 1, sizeof buf, f);
        fclose(f);
    }

    f = fopen(path, "rb");
    if (f) {
        size_t n = fread(back, 1, sizeof back, f);
        fclose(f);
        crc = crc32_update(crc, back, n);
    }

    if (seq > BURST_KEEP) {
        snprintf(path, sizeof path, WORK_DIR "/burst_%ld.bin", seq - BURST_KEEP);
        unlink(path);
    }
    return crc;
}

/* Rewrite the small state file atomically via rename. */
static void write_state(long seq, time_t start, uint32_t crc)
{
    FILE *f = fopen(STATE_TMP_PATH, "w");
    if (!f)
        return;
    fprintf(f, "cycle=%ld\nstarted=%ld\nupdated=%ld\ncrc=%08lx\n",
            seq, (long)start, (long)time(NULL), (unsigned long)crc);
    fclose(f);
    rename(STATE_TMP_PATH, STATE_PATH);
}

static void probe_internal(long seq)
{
    char payload[96];

    for (size_t i = 0; i < N_INTERNAL; i++) {
        const char *ip = internal_hosts[i];
        int status = -1;
        double dns_ms = 0.0;

        snprintf(payload, sizeof payload, "seq=%ld node=%s t=%ld", seq, ip, (long)time(NULL));
        udp_telemetry(ip, payload);

        record(seq, ip, "tcp", tcp_probe(ip, 80), 0);

        double lat = http_fetch(ip, &status, &dns_ms);
        record(seq, ip, "http", lat, status);
    }
}

static void probe_external(long seq)
{
    for (size_t i = 0; i < N_EXTERNAL; i++) {
        const char *host = external_hosts[i];
        int status = -1;
        double dns_ms = 0.0;

        double lat = http_fetch(host, &status, &dns_ms);
        record(seq, host, "dns", dns_ms, 0);
        record(seq, host, "http", lat, status);
    }
}

int main(void)
{
    time_t start = time(NULL);
    long seq = 0;
    uint32_t crc = VARIATION_SEED;

    signal(SIGPIPE, SIG_IGN);
    mkdir(WORK_DIR, 0755);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        seq++;

        probe_internal(seq);
        probe_external(seq);

        rotate_if_needed();
        crc = summarize_log(seq);
        crc = scratch_burst(seq, crc);
        write_state(seq, start, crc);

        double remaining = RUN_SECONDS - difftime(time(NULL), start);
        if (remaining <= 0)
            break;

        unsigned int nap = (remaining < CYCLE_SLEEP_SEC)
                               ? (unsigned int)remaining + 1u
                               : CYCLE_SLEEP_SEC;
        sleep(nap);
    }

    return 0;
}
