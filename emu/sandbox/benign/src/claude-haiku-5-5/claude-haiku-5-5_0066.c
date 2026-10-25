/* telemetry_agent.c - sensor logging, log rotation and telemetry for OpenWrt */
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
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS      120
#define DATA_DIR         "/tmp/telemetry"
#define READINGS_PATH    DATA_DIR "/readings.log"
#define EVENTS_PATH      DATA_DIR "/events.log"
#define STATE_PATH       DATA_DIR "/state.dat"
#define ROTATE_BYTES     1024L
#define ROTATE_KEEP      3
#define ROTATE_MAX_AGE   45      /* seconds */
#define NET_TIMEOUT_SEC  2
#define TELEMETRY_PORT   9000
#define TCP_PROBE_PORT   8080
#define READ_BUF         2048
#define SAMPLES_PER_LOOP 8

static const uint64_t RUN_SEED = 0xa651c3108cb5ULL;
static uint64_t rng_state;

static const char *internal_hosts[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))

static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

/* xorshift64 PRNG */
static uint32_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state >> 16);
}

/* bitwise CRC-32 */
static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= buf[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    return ~crc;
}

static void append_line(const char *path, const char *line)
{
    FILE *fp = fopen(path, "a");

    if (!fp)
        return;
    fputs(line, fp);
    fclose(fp);
}

static size_t read_file(const char *path, char *buf, size_t cap)
{
    FILE *fp = fopen(path, "r");
    size_t n;

    if (!fp)
        return 0;
    n = fread(buf, 1, cap - 1, fp);
    fclose(fp);
    buf[n] = '\0';
    return n;
}

static void write_state(const char *text)
{
    char tmp[256];
    FILE *fp;

    snprintf(tmp, sizeof tmp, "%s.tmp", STATE_PATH);
    fp = fopen(tmp, "w");
    if (!fp)
        return;
    fputs(text, fp);
    fclose(fp);
    rename(tmp, STATE_PATH);
}

/* Size-based and age-based rotation of base, base.1 ... base.N */
static void rotate_if_needed(const char *base)
{
    struct stat st;
    char from[256], to[256];
    time_t now = time(NULL);
    int i;

    if (stat(base, &st) == 0 && (long)st.st_size >= ROTATE_BYTES) {
        snprintf(from, sizeof from, "%s.%d", base, ROTATE_KEEP);
        unlink(from);
        for (i = ROTATE_KEEP - 1; i >= 1; i--) {
            snprintf(from, sizeof from, "%s.%d", base, i);
            snprintf(to, sizeof to, "%s.%d", base, i + 1);
            rename(from, to);
        }
        snprintf(to, sizeof to, "%s.1", base);
        rename(base, to);
    }

    for (i = 1; i <= ROTATE_KEEP; i++) {
        snprintf(from, sizeof from, "%s.%d", base, i);
        if (stat(from, &st) == 0 && difftime(now, st.st_mtime) > ROTATE_MAX_AGE)
            unlink(from);
    }
}

static void sample_sensors(void)
{
    char line[96];
    time_t now = time(NULL);
    int i;

    for (i = 0; i < SAMPLES_PER_LOOP; i++) {
        double v = 21.0 + (double)(rng_next() % 1000) / 100.0;

        snprintf(line, sizeof line, "%ld,%.2f\n", (long)now, v);
        append_line(READINGS_PATH, line);
    }
}

/* Read the log back, compute statistics and CRC, store them in the state file */
static void process_readings(void)
{
    char buf[READ_BUF], out[320];
    char *line, *nl;
    size_t n;
    uint32_t crc;
    int count = 0;
    double v, sum = 0.0, sumsq = 0.0, mn = 0.0, mx = 0.0, mean = 0.0, var = 0.0;

    n = read_file(READINGS_PATH, buf, sizeof buf);
    crc = crc32_buf((const unsigned char *)buf, n);

    line = buf;
    while (line && *line) {
        nl = strchr(line, '\n');
        if (nl)
            *nl = '\0';
        if (sscanf(line, "%*ld,%lf", &v) == 1) {
            if (count == 0 || v < mn)
                mn = v;
            if (count == 0 || v > mx)
                mx = v;
            sum += v;
            sumsq += v * v;
            count++;
        }
        line = nl ? nl + 1 : NULL;
    }

    if (count > 0) {
        mean = sum / count;
        var = sumsq / count - mean * mean;
        if (var < 0.0)
            var = 0.0;
    }

    snprintf(out, sizeof out,
             "count=%d\nmean=%.3f\nmin=%.2f\nmax=%.2f\nvar=%.4f\ncrc=%08lx\nseed=%llx\n",
             count, mean, mn, mx, var, (unsigned long)crc,
             (unsigned long long)RUN_SEED);
    write_state(out);
}

/* Wait until fd is readable or writable, bounded by NET_TIMEOUT_SEC */
static int wait_ready(int fd, int writing)
{
    fd_set set;
    struct timeval tv;
    int r;

    do {
        FD_ZERO(&set);
        FD_SET(fd, &set);
        tv.tv_sec = NET_TIMEOUT_SEC;
        tv.tv_usec = 0;
        r = writing ? select(fd + 1, NULL, &set, NULL, &tv)
                    : select(fd + 1, &set, NULL, NULL, &tv);
    } while (r < 0 && errno == EINTR);
    return r;
}

/* Resolve host (DNS lookup if needed) and connect with a timeout. Returns fd or -1. */
static int tcp_connect(const char *host, const char *port)
{
    struct addrinfo hints, *res, *ai;
    socklen_t len = sizeof(int);
    int fd = -1, err, flags;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        err = 0;
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;

        flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);

        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0)
            break;
        if (errno == EINPROGRESS && wait_ready(fd, 1) > 0) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
            if (err == 0)
                break;
        }
        close(fd);
        fd = -1;
    }

    freeaddrinfo(res);
    return fd;
}

/* HTTP/1.0 GET; returns the status code or -1 on failure */
static int http_get(const char *host, const char *path)
{
    char req[320], buf[512];
    ssize_t r;
    int fd, status = -1;

    fd = tcp_connect(host, "80");
    if (fd < 0)
        return -1;

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: telemetry-agent/1.2\r\n"
             "Connection: close\r\n\r\n",
             path, host);

    if (send(fd, req, strlen(req), 0) > 0 && wait_ready(fd, 0) > 0) {
        r = recv(fd, buf, sizeof buf - 1, 0);
        if (r > 12 && strncmp(buf, "HTTP/1.", 7) == 0) {
            buf[r] = '\0';
            status = atoi(buf + 9);
        }
    }

    close(fd);
    return status;
}

static void udp_send(const char *ip, int port, const char *payload)
{
    struct sockaddr_in sa;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);

    close(fd);
}

static void tcp_probe(const char *host, const char *port)
{
    int fd = tcp_connect(host, port);

    if (fd >= 0)
        close(fd);
}

static void network_round(int iter)
{
    char payload[160], line[256], port[8];
    time_t now = time(NULL);
    int i, st;

    snprintf(port, sizeof port, "%d", TCP_PROBE_PORT);

    for (i = 0; i < (int)N_INTERNAL; i++) {
        snprintf(payload, sizeof payload,
                 "{\"dev\":\"gw-%02d\",\"seq\":%d,\"ts\":%ld,\"t\":%u}",
                 i, iter, (long)now, (unsigned)(rng_next() % 100));
        udp_send(internal_hosts[i], TELEMETRY_PORT, payload);
        tcp_probe(internal_hosts[i], port);

        st = http_get(internal_hosts[i], "/status");
        snprintf(line, sizeof line, "%ld internal %s http=%d\n",
                 (long)now, internal_hosts[i], st);
        append_line(EVENTS_PATH, line);
    }

    for (i = 0; i < (int)N_EXTERNAL; i++) {
        st = http_get(external_hosts[i], "/");
        snprintf(line, sizeof line, "%ld external %s http=%d\n",
                 (long)now, external_hosts[i], st);
        append_line(EVENTS_PATH, line);
    }
}

static void sleep_ms(long ms)
{
    struct timespec ts;

    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

int main(void)
{
    time_t start = time(NULL);
    int iter = 0;

    rng_state = RUN_SEED;
    mkdir(DATA_DIR, 0700);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        long elapsed, remaining, pause;

        iter++;
        sample_sensors();
        process_readings();
        rotate_if_needed(READINGS_PATH);
        rotate_if_needed(EVENTS_PATH);
        network_round(iter);

        elapsed = (long)difftime(time(NULL), start);
        remaining = RUN_SECONDS - elapsed;
        if (remaining <= 0)
            break;

        pause = 3000 + (long)(rng_next() % 2000);   /* milliseconds */
        if (pause > remaining * 1000)
            pause = remaining * 1000;
        sleep_ms(pause);
    }

    return 0;
}
