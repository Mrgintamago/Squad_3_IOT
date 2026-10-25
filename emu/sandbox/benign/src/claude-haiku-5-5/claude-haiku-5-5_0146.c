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
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS      120
#define CONNECT_TIMEOUT  2
#define IO_TIMEOUT       3
#define TELEMETRY_PORT   9999
#define SEED_HEX         "a440eeff9943"

#define DIR_PATH      "/tmp/telemetry"
#define LOG_PATH      "/tmp/telemetry/device.log"
#define READINGS_PATH "/tmp/telemetry/readings.csv"
#define STATE_PATH    "/tmp/telemetry/state.dat"

static uint64_t rng_state;

/* xorshift64* generator, seeded from the variation seed */
static uint32_t rng_next(void)
{
    rng_state ^= rng_state >> 12;
    rng_state ^= rng_state << 25;
    rng_state ^= rng_state >> 27;
    return (uint32_t)((rng_state * 0x2545F4914F6CDD1DULL) >> 32);
}

static uint32_t rng_range(uint32_t lo, uint32_t hi)
{
    return lo + rng_next() % (hi - lo + 1);
}

static void log_event(const char *msg)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%ld %s\n", (long)time(NULL), msg);
    fclose(f);
}

/* Rotate by size or age: path -> path.1 (only ever under /tmp) */
static void rotate_if_needed(const char *path, long max_bytes, time_t max_age)
{
    struct stat st;
    char rotated[256];

    if (stat(path, &st) != 0)
        return;
    if ((long)st.st_size < max_bytes && time(NULL) - st.st_mtime < max_age)
        return;

    snprintf(rotated, sizeof rotated, "%s.1", path);
    remove(rotated);
    if (rename(path, rotated) == 0)
        log_event("rotated file");
}

static void record_readings(long iter)
{
    FILE *f = fopen(READINGS_PATH, "a");
    int i;

    if (!f)
        return;
    for (i = 0; i < 16; i++) {
        double v = 20.0 + (double)(rng_next() % 2000) / 100.0;
        fprintf(f, "%ld %.2f\n", iter, v);
    }
    fclose(f);
}

static void summarize_readings(void)
{
    FILE *f = fopen(READINGS_PATH, "r");
    long iter;
    double v;
    double sum = 0.0, sumsq = 0.0;
    long n = 0;
    char msg[160];

    if (!f)
        return;
    while (fscanf(f, "%ld %lf", &iter, &v) == 2) {
        sum += v;
        sumsq += v * v;
        n++;
    }
    fclose(f);

    if (n > 0) {
        double mean = sum / n;
        double var = sumsq / n - mean * mean;
        snprintf(msg, sizeof msg, "readings n=%ld mean=%.3f var=%.3f", n, mean, var);
        log_event(msg);
    }
}

static size_t read_file_blob(const char *path, unsigned char *buf, size_t cap)
{
    FILE *f = fopen(path, "rb");
    size_t n;

    if (!f)
        return 0;
    n = fread(buf, 1, cap, f);
    fclose(f);
    return n;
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

static long load_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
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
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "iter=%ld crc=%08lx\n", iter, (unsigned long)crc);
    fclose(f);
}

/* Non-blocking connect with a bounded wait */
static int connect_with_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, sa, len);
    if (rc != 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t el = sizeof err;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return rc == 0 ? 0 : -1;
}

/* Returns number of response bytes read, or -1 if the connection failed */
static int tcp_request(const char *host, const char *port, const char *req,
                       char *resp, size_t resp_len)
{
    struct addrinfo hints, *res, *ai;
    struct timeval tv;
    int fd = -1;
    size_t total = 0;
    size_t rlen = strlen(req);

    resp[0] = '\0';

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        if (connect_with_timeout(fd, ai->ai_addr, ai->ai_addrlen, CONNECT_TIMEOUT) == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0)
        return -1;

    tv.tv_sec = IO_TIMEOUT;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    if (send(fd, req, rlen, 0) == (ssize_t)rlen) {
        while (total + 1 < resp_len) {
            ssize_t n = recv(fd, resp + total, resp_len - 1 - total, 0);
            if (n <= 0)
                break;
            total += (size_t)n;
        }
    }
    resp[total] = '\0';
    close(fd);
    return (int)total;
}

static void send_udp(const char *ip, unsigned short port, const char *payload)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static int resolve_ipv4(const char *host, char *out, size_t outlen)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res)
        return -1;

    sin = (struct sockaddr_in *)res->ai_addr;
    if (!inet_ntop(AF_INET, &sin->sin_addr, out, outlen)) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

static void build_get(char *req, size_t cap, const char *host, const char *path)
{
    snprintf(req, cap,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: sensor-node/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);
}

int main(void)
{
    static const char *ext_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
    const size_t ext_count = sizeof ext_hosts / sizeof ext_hosts[0];
    char resp[512];
    char req[512];
    char ip[INET_ADDRSTRLEN];
    char msg[256];
    unsigned char blob[8192];
    time_t start;
    long iter;
    uint32_t crc = 0;
    size_t i;

    rng_state = strtoull(SEED_HEX, NULL, 16);
    if (rng_state == 0)
        rng_state = 1;

    mkdir(DIR_PATH, 0700);
    start = time(NULL);
    iter = load_state();

    for (;;) {
        long elapsed = (long)(time(NULL) - start);
        long remaining;
        unsigned int pause;
        size_t n;
        int got;

        if (elapsed >= RUN_SECONDS)
            break;
        iter++;

        /* Logs and readings: rotate, append, read back, summarise */
        rotate_if_needed(LOG_PATH, 4096, 60);
        rotate_if_needed(READINGS_PATH, 8192, 90);
        record_readings(iter);
        summarize_readings();

        n = read_file_blob(READINGS_PATH, blob, sizeof blob);
        crc = crc32_buf(blob, n);

        /* UDP telemetry to an internal collector */
        snprintf(msg, sizeof msg, "device=sensor-node iter=%ld crc=%08lx",
                 iter, (unsigned long)crc);
        send_udp("172.50.0.1", TELEMETRY_PORT, msg);

        /* TCP connection attempt to an internal service */
        got = tcp_request("172.50.0.2", "8080", "PING\r\n", resp, sizeof resp);
        snprintf(msg, sizeof msg, "tcp 172.50.0.2:8080 bytes=%d", got);
        log_event(msg);

        /* Simple HTTP request to the internal gateway */
        build_get(req, sizeof req, "192.168.1.1", "/status");
        got = tcp_request("192.168.1.1", "80", req, resp, sizeof resp);
        snprintf(msg, sizeof msg, "http 192.168.1.1 bytes=%d", got);
        log_event(msg);

        /* DNS lookup followed by HTTP GET on external hosts */
        for (i = 0; i < ext_count; i++) {
            if (resolve_ipv4(ext_hosts[i], ip, sizeof ip) != 0) {
                snprintf(msg, sizeof msg, "dns %s failed", ext_hosts[i]);
                log_event(msg);
                continue;
            }
            build_get(req, sizeof req, ext_hosts[i], "/");
            got = tcp_request(ip, "80", req, resp, sizeof resp);
            snprintf(msg, sizeof msg, "http %s ip=%s bytes=%d", ext_hosts[i], ip, got);
            log_event(msg);
        }

        save_state(iter, crc);

        /* Pause between iterations, bounded by the total run time */
        elapsed = (long)(time(NULL) - start);
        remaining = RUN_SECONDS - elapsed;
        if (remaining <= 0)
            break;
        pause = rng_range(3, 6);
        if ((long)pause > remaining)
            pause = (unsigned int)remaining;
        sleep(pause);
    }

    log_event("run complete");
    return 0;
}
