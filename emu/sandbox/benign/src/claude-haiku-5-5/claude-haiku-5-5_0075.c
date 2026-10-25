#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS       120
#define PROBE_TIMEOUT_MS  800
#define HTTP_TIMEOUT_MS   1500
#define TELEMETRY_PORT    9000
#define RESPONSE_BUF      512
#define LOG_ROTATE_BYTES  (16 * 1024)

#define LOG_PATH   "/tmp/iot_telemetry.log"
#define LOG_OLD    "/tmp/iot_telemetry.log.1"
#define STATE_PATH "/tmp/iot_telemetry.state"
#define STATE_TMP  "/tmp/iot_telemetry.state.tmp"
#define READ_PATH  "/tmp/iot_readings.dat"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])

static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    uint64_t count;
    double mean;
    double m2;
    double min;
    double max;
} stats_t;

typedef struct {
    uint32_t seq;
    double latency_ms;
} reading_t;

static uint64_t rng_state = 0x699dd9a41f5bULL;

/* xorshift64* for deterministic jitter between iterations */
static uint64_t rng_next(void)
{
    rng_state ^= rng_state >> 12;
    rng_state ^= rng_state << 25;
    rng_state ^= rng_state >> 27;
    return rng_state * 2685821657736338717ULL;
}

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    if (ms <= 0) {
        return;
    }
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {
        /* keep sleeping for the remaining time */
    }
}

/* Welford running statistics */
static void stats_add(stats_t *s, double x)
{
    double d;
    if (s->count == 0) {
        s->min = x;
        s->max = x;
    }
    if (x < s->min) s->min = x;
    if (x > s->max) s->max = x;
    s->count++;
    d = x - s->mean;
    s->mean += d / (double)s->count;
    s->m2 += d * (x - s->mean);
}

static uint32_t checksum32(const void *data, size_t len)
{
    const unsigned char *p = data;
    uint32_t h = 2166136261u;
    size_t i;
    for (i = 0; i < len; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static int make_addr(const char *ip, uint16_t port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

/* Resolve a name to IPv4. Resolver timeouts from resolv.conf bound the wait. */
static int resolve_ipv4(const char *name, struct sockaddr_in *out)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(name, "80", &hints, &res) != 0 || res == NULL) {
        return -1;
    }
    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

/* Non-blocking connect with a bounded wait. Returns 0 on success. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int timeout_ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;
    fd_set wfds;
    struct timeval tv;
    int err = 0;
    socklen_t elen = sizeof err;

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        fcntl(fd, F_SETFL, flags);
        return -1;
    }
    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err != 0) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return 0;
}

/* TCP connection attempt; returns connect latency in ms, or -1 on failure. */
static double tcp_probe(const struct sockaddr_in *dst)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    double t0, dt;
    int ok;

    if (fd < 0) {
        return -1.0;
    }
    t0 = now_ms();
    ok = connect_timeout(fd, (const struct sockaddr *)dst, sizeof *dst, PROBE_TIMEOUT_MS);
    dt = now_ms() - t0;
    close(fd);
    return ok == 0 ? dt : -1.0;
}

/* Fire-and-forget UDP telemetry datagram. */
static void udp_telemetry(const struct sockaddr_in *dst, const char *msg, size_t len)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return;
    }
    sendto(fd, msg, len, 0, (const struct sockaddr *)dst, sizeof *dst);
    close(fd);
}

/* Parse "HTTP/1.x NNN ..." and return NNN, or -1 if the line is not HTTP. */
static int parse_status(const char *resp, size_t n)
{
    if (n < 12 || strncmp(resp, "HTTP/1.", 7) != 0) {
        return -1;
    }
    return atoi(resp + 9);
}

/* HTTP/1.0 GET over a fresh connection; measures total round trip time. */
static int http_get(const struct sockaddr_in *dst, const char *host, const char *path,
                    double *elapsed_ms, int *status, uint32_t *digest)
{
    char req[256];
    char resp[RESPONSE_BUF + 1];
    size_t total = 0;
    int n;
    int fd;
    struct timeval tv;
    double t0;
    ssize_t r;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
                 "Connection: close\r\n\r\n", path, host);
    if (n <= 0 || (size_t)n >= sizeof req) {
        return -1;
    }

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }

    tv.tv_sec = HTTP_TIMEOUT_MS / 1000;
    tv.tv_usec = (HTTP_TIMEOUT_MS % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    t0 = now_ms();
    if (connect_timeout(fd, (const struct sockaddr *)dst, sizeof *dst, HTTP_TIMEOUT_MS) < 0) {
        close(fd);
        return -1;
    }
    if (send(fd, req, (size_t)n, 0) != (ssize_t)n) {
        close(fd);
        return -1;
    }

    while (total < RESPONSE_BUF) {
        r = recv(fd, resp + total, RESPONSE_BUF - total, 0);
        if (r <= 0) {
            break;
        }
        total += (size_t)r;
    }
    *elapsed_ms = now_ms() - t0;
    close(fd);

    resp[total] = '\0';
    *status = parse_status(resp, total);
    *digest = checksum32(resp, total);
    return total > 0 ? 0 : -1;
}

static void append_log(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (f == NULL) {
        return;
    }
    fputs(line, f);
    fputc('\n', f);
    fclose(f);
}

static void rotate_log_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        rename(LOG_PATH, LOG_OLD);
    }
}

static void append_reading(uint32_t seq, double latency_ms)
{
    reading_t r;
    FILE *f = fopen(READ_PATH, "ab");
    if (f == NULL) {
        return;
    }
    r.seq = seq;
    r.latency_ms = latency_ms;
    fwrite(&r, sizeof r, 1, f);
    fclose(f);
}

/* Read the readings file back and return its count and mean latency. */
static size_t summarize_readings(double *mean_ms)
{
    FILE *f = fopen(READ_PATH, "rb");
    reading_t r;
    size_t n = 0;
    double sum = 0.0;

    *mean_ms = 0.0;
    if (f == NULL) {
        return 0;
    }
    while (fread(&r, sizeof r, 1, f) == 1) {
        n++;
        sum += r.latency_ms;
    }
    fclose(f);
    if (n > 0) {
        *mean_ms = sum / (double)n;
    }
    return n;
}

static uint32_t load_state_seq(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned int seq = 0;
    if (f == NULL) {
        return 0;
    }
    if (fscanf(f, "seq=%u", &seq) != 1) {
        seq = 0;
    }
    fclose(f);
    return (uint32_t)seq;
}

static void write_state(uint32_t seq, const stats_t *tcp, const stats_t *http)
{
    FILE *f = fopen(STATE_TMP, "w");
    if (f == NULL) {
        return;
    }
    fprintf(f,
            "seq=%u\n"
            "tcp_count=%llu\n"
            "tcp_mean_ms=%.3f\n"
            "tcp_var_ms2=%.3f\n"
            "http_count=%llu\n"
            "http_mean_ms=%.3f\n"
            "http_var_ms2=%.3f\n",
            (unsigned int)seq,
            (unsigned long long)tcp->count, tcp->mean,
            tcp->count > 1 ? tcp->m2 / (double)(tcp->count - 1) : 0.0,
            (unsigned long long)http->count, http->mean,
            http->count > 1 ? http->m2 / (double)(http->count - 1) : 0.0);
    fclose(f);
    rename(STATE_TMP, STATE_PATH);
}

static void run_iteration(uint32_t seq, stats_t *tcp_stats, stats_t *http_stats)
{
    char msg[160];
    char line[256];
    struct sockaddr_in dst;
    size_t i;
    double lat;
    double elapsed = 0.0;
    int status = -1;
    uint32_t digest = 0;

    /* Internal: UDP telemetry and TCP connection attempts */
    for (i = 0; i < N_INTERNAL; i++) {
        if (make_addr(internal_hosts[i], TELEMETRY_PORT, &dst) != 0) {
            continue;
        }
        snprintf(msg, sizeof msg, "seq=%u;node=%u;up=%.0f", (unsigned int)seq,
                 (unsigned int)i, now_ms());
        udp_telemetry(&dst, msg, strlen(msg));

        if (make_addr(internal_hosts[i], 80, &dst) == 0) {
            lat = tcp_probe(&dst);
            if (lat >= 0.0) {
                stats_add(tcp_stats, lat);
            }
        }
    }

    /* Internal HTTP status request to the gateway */
    if (make_addr("192.168.1.1", 80, &dst) == 0) {
        if (http_get(&dst, "192.168.1.1", "/", &elapsed, &status, &digest) == 0) {
            stats_add(http_stats, elapsed);
            snprintf(line, sizeof line, "seq=%u gw status=%d elapsed=%.2fms digest=%08x",
                     (unsigned int)seq, status, elapsed, (unsigned int)digest);
            append_log(line);
        }
    }

    /* External: DNS lookup, then HTTP GET on port 80 */
    for (i = 0; i < N_EXTERNAL; i++) {
        if (resolve_ipv4(external_hosts[i], &dst) != 0) {
            snprintf(line, sizeof line, "seq=%u host=%s resolve=failed", (unsigned int)seq,
                     external_hosts[i]);
            append_log(line);
            continue;
        }
        if (http_get(&dst, external_hosts[i], "/", &elapsed, &status, &digest) == 0) {
            stats_add(http_stats, elapsed);
            append_reading(seq, elapsed);
            snprintf(line, sizeof line, "seq=%u host=%s status=%d elapsed=%.2fms digest=%08x",
                     (unsigned int)seq, external_hosts[i], status, elapsed,
                     (unsigned int)digest);
            append_log(line);
        } else {
            snprintf(line, sizeof line, "seq=%u host=%s http=failed", (unsigned int)seq,
                     external_hosts[i]);
            append_log(line);
        }
    }
}

int main(void)
{
    stats_t tcp_stats;
    stats_t http_stats;
    uint32_t seq;
    double start;
    double mean_ms = 0.0;
    size_t n_readings;
    long jitter_ms;
    double remaining_ms;

    memset(&tcp_stats, 0, sizeof tcp_stats);
    memset(&http_stats, 0, sizeof http_stats);

    seq = load_state_seq();
    start = now_ms();

    while ((remaining_ms = RUN_SECONDS * 1000.0 - (now_ms() - start)) > 0.0) {
        seq++;

        run_iteration(seq, &tcp_stats, &http_stats);

        rotate_log_if_needed();

        /* Read the readings back and occasionally discard them */
        n_readings = summarize_readings(&mean_ms);
        if (seq % 10 == 0) {
            char line[160];
            snprintf(line, sizeof line, "seq=%u readings=%lu mean_latency=%.2fms",
                     (unsigned int)seq, (unsigned long)n_readings, mean_ms);
            append_log(line);
            if (rng_next() & 1ULL) {
                remove(READ_PATH);
            }
        }

        write_state(seq, &tcp_stats, &http_stats);

        /* CPU work: checksum over the state file contents */
        {
            FILE *f = fopen(STATE_PATH, "rb");
            unsigned char buf[256];
            size_t got;
            uint32_t d = 0;
            if (f != NULL) {
                got = fread(buf, 1, sizeof buf, f);
                d = checksum32(buf, got);
                fclose(f);
                (void)d;
            }
        }

        jitter_ms = 2000 + (long)(rng_next() % 1500ULL);
        remaining_ms = RUN_SECONDS * 1000.0 - (now_ms() - start);
        if (remaining_ms < (double)jitter_ms) {
            jitter_ms = (long)remaining_ms;
        }
        sleep_ms(jitter_ms);
    }

    write_state(seq, &tcp_stats, &http_stats);
    return 0;
}
