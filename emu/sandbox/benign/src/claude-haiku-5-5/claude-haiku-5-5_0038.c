/*
 * iot_telemetry.c - IoT device telemetry agent for OpenWrt (musl libc).
 *
 * Sends heartbeats to a controller and tracks missed replies, sends telemetry
 * to an internal collector, probes internal HTTP endpoints, performs DNS
 * lookups and HTTP GETs for public hosts, samples and summarises local
 * readings, and keeps logs and state under /tmp. Runs for about 120 seconds
 * and exits with status 0.
 */

#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdarg.h>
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
#define LOOP_SLEEP_SECS    5
#define IO_TIMEOUT_SECS    1
#define MAX_MISSED         3
#define HEARTBEAT_PORT     9000
#define TELEMETRY_PORT     9001
#define HTTP_PORT          80
#define READINGS_PER_ITER  32
#define BUF_SIZE           512
#define LOG_PATH           "/tmp/iot_telemetry.log"
#define STATE_PATH         "/tmp/iot_state.dat"
#define READINGS_PATH      "/tmp/iot_readings.dat"
#define LOG_ROTATE_BYTES   4096L
#define READINGS_ROTATE_BYTES 8192L
#define RNG_SEED           0x46c89585u

#define CONTROLLER_IP      "172.50.0.1"
#define TELEMETRY_IP       "172.50.0.2"
#define GATEWAY_IP         "192.168.1.1"

static const char *external_hosts[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define NUM_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

typedef struct {
    unsigned int seq;
    unsigned int missed;
    int iteration;
} state_t;

typedef struct {
    double mean;
    double variance;
    double min;
    double max;
} stats_t;

/* ---------- logging and file housekeeping ---------- */

static void rotate_if_needed(const char *path, long limit)
{
    struct stat st;
    char old[128];

    if (stat(path, &st) != 0 || st.st_size <= limit)
        return;

    snprintf(old, sizeof old, "%s.1", path);
    remove(old);
    rename(path, old);
}

static void log_msg(const char *fmt, ...)
{
    char ts[32];
    time_t now;
    FILE *f;
    va_list ap;

    rotate_if_needed(LOG_PATH, LOG_ROTATE_BYTES);

    f = fopen(LOG_PATH, "a");
    if (!f)
        return;

    now = time(NULL);
    strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", localtime(&now));
    fprintf(f, "[%s] ", ts);

    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);

    fputc('\n', f);
    fclose(f);
}

/* ---------- persistent state ---------- */

static void load_state(state_t *st)
{
    FILE *f = fopen(STATE_PATH, "r");

    memset(st, 0, sizeof *st);
    if (!f)
        return;

    if (fscanf(f, "seq=%u missed=%u iter=%d",
               &st->seq, &st->missed, &st->iteration) != 3) {
        memset(st, 0, sizeof *st);
    }
    fclose(f);
}

static void save_state(const state_t *st)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;

    fprintf(f, "seq=%u missed=%u iter=%d\n", st->seq, st->missed, st->iteration);
    fclose(f);
}

/* ---------- socket helpers ---------- */

static void set_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = IO_TIMEOUT_SECS;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int make_addr(struct sockaddr_in *sa, const char *ip, int port)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons((uint16_t)port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static int connect_tcp(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd;

    if (make_addr(&sa, ip, port) != 0)
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    set_timeouts(fd);
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/* Sends "HB seq=N" over UDP and expects an "ACK..." reply. */
static int send_heartbeat(uint32_t seq)
{
    struct sockaddr_in sa;
    char msg[64];
    char reply[64];
    int n, fd, ok = 0;
    ssize_t r;

    if (make_addr(&sa, CONTROLLER_IP, HEARTBEAT_PORT) != 0)
        return 0;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return 0;

    set_timeouts(fd);

    n = snprintf(msg, sizeof msg, "HB seq=%u\n", seq);
    if (sendto(fd, msg, (size_t)n, 0, (struct sockaddr *)&sa, sizeof sa) == n) {
        r = recvfrom(fd, reply, sizeof reply - 1, 0, NULL, NULL);
        if (r > 0) {
            reply[r] = '\0';
            if (strncmp(reply, "ACK", 3) == 0)
                ok = 1;
        }
    }

    close(fd);
    return ok;
}

/* Fire-and-forget UDP telemetry datagram. */
static void send_telemetry(const char *ip, int port, const char *data, size_t len)
{
    struct sockaddr_in sa;
    int fd;

    if (make_addr(&sa, ip, port) != 0)
        return;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    set_timeouts(fd);
    sendto(fd, data, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/* Plain TCP connection attempt; returns 1 if the port accepted. */
static int tcp_probe(const char *ip, int port)
{
    int fd = connect_tcp(ip, port);

    if (fd < 0)
        return 0;
    close(fd);
    return 1;
}

/* Minimal HTTP/1.0 GET; returns the status code or -1 on failure. */
static int http_get(const char *ip, const char *host_hdr, const char *path)
{
    char req[BUF_SIZE];
    char resp[BUF_SIZE];
    int status = -1;
    int n, fd;
    ssize_t r;

    fd = connect_tcp(ip, HTTP_PORT);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\n"
                 "Host: %s\r\n"
                 "User-Agent: iot-telemetry/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host_hdr);
    if (n < 0 || (size_t)n >= sizeof req) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    r = recv(fd, resp, sizeof resp - 1, 0);
    close(fd);

    if (r <= 0)
        return -1;

    resp[r] = '\0';
    if (sscanf(resp, "HTTP/%*d.%*d %d", &status) != 1)
        return -1;

    return status;
}

/* IPv4 DNS lookup. musl applies its own resolver timeouts. */
static int resolve_ipv4(const char *name, char *out, size_t outlen)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct sockaddr_in *sin;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(name, NULL, &hints, &res) != 0 || !res)
        return -1;

    sin = (struct sockaddr_in *)res->ai_addr;
    if (!inet_ntop(AF_INET, &sin->sin_addr, out, (socklen_t)outlen)) {
        freeaddrinfo(res);
        return -1;
    }

    freeaddrinfo(res);
    return 0;
}

/* ---------- sensor work and CPU-bound processing ---------- */

static void sample_readings(uint32_t *rng, double *out, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        *rng = *rng * 1664525u + 1013904223u;
        out[i] = 20.0 + ((*rng >> 8) & 0x3FF) / 100.0;
    }
}

static uint32_t fletcher16(const unsigned char *data, size_t len)
{
    uint32_t c0 = 0, c1 = 0;
    size_t i;

    for (i = 0; i < len; i++) {
        c0 = (c0 + data[i]) % 255u;
        c1 = (c1 + c0) % 255u;
    }
    return (c1 << 8) | c0;
}

static void compute_stats(const double *v, size_t n, stats_t *s)
{
    double sum = 0.0, sq = 0.0;
    size_t i;

    s->min = s->max = v[0];
    for (i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < s->min)
            s->min = v[i];
        if (v[i] > s->max)
            s->max = v[i];
    }
    s->mean = sum / (double)n;

    for (i = 0; i < n; i++) {
        double d = v[i] - s->mean;
        sq += d * d;
    }
    s->variance = sq / (double)n;
}

/* ---------- main loop ---------- */

int main(void)
{
    const time_t start = time(NULL);
    uint32_t rng = RNG_SEED;
    state_t st;
    double readings[READINGS_PER_ITER];
    stats_t stats;
    uint32_t csum;
    char summary[BUF_SIZE];
    char ext_ip[INET_ADDRSTRLEN];
    const char *ext_host;
    int status, n;
    long elapsed;

    load_state(&st);
    log_msg("telemetry agent started (seq=%u, prior_missed=%u)", st.seq, st.missed);

    for (;;) {
        elapsed = (long)difftime(time(NULL), start);
        if (elapsed >= RUN_SECONDS)
            break;

        st.iteration++;
        st.seq++;

        /* 1. Heartbeat to controller and missed-reply tracking. */
        if (send_heartbeat(st.seq)) {
            st.missed = 0;
        } else {
            st.missed++;
            log_msg("heartbeat seq=%u: no reply (missed=%u)", st.seq, st.missed);
            if (st.missed >= MAX_MISSED)
                log_msg("controller considered unreachable after %u misses", st.missed);
        }

        /* 2. Local readings: sample, checksum, statistics. */
        sample_readings(&rng, readings, READINGS_PER_ITER);
        csum = fletcher16((const unsigned char *)readings, sizeof readings);
        compute_stats(readings, READINGS_PER_ITER, &stats);

        {
            FILE *f;

            rotate_if_needed(READINGS_PATH, READINGS_ROTATE_BYTES);
            f = fopen(READINGS_PATH, "a");
            if (f) {
                fprintf(f,
                        "iter=%d mean=%.3f var=%.4f min=%.2f max=%.2f csum=%04x\n",
                        st.iteration, stats.mean, stats.variance,
                        stats.min, stats.max, csum);
                fclose(f);
            }
        }

        /* 3. Telemetry to the internal collector. */
        n = snprintf(summary, sizeof summary,
                     "TEL iter=%d seq=%u mean=%.3f csum=%04x\n",
                     st.iteration, st.seq, stats.mean, csum);
        if (n > 0 && (size_t)n < sizeof summary)
            send_telemetry(TELEMETRY_IP, TELEMETRY_PORT, summary, (size_t)n);

        /* 4. Internal TCP probe and HTTP status request. */
        if (tcp_probe(TELEMETRY_IP, HTTP_PORT))
            log_msg("internal probe %s:%d accepted", TELEMETRY_IP, HTTP_PORT);

        status = http_get(GATEWAY_IP, GATEWAY_IP, "/status");
        if (status > 0)
            log_msg("gateway %s GET /status -> %d", GATEWAY_IP, status);

        /* 5. One external host per iteration: DNS lookup, then HTTP GET. */
        ext_host = external_hosts[st.iteration % NUM_EXTERNAL];
        if (resolve_ipv4(ext_host, ext_ip, sizeof ext_ip) == 0) {
            status = http_get(ext_ip, ext_host, "/");
            log_msg("external %s (%s) GET / -> %d", ext_host, ext_ip, status);
        } else {
            log_msg("external %s: DNS lookup failed", ext_host);
        }

        /* 6. Periodic housekeeping in /tmp only. */
        if (st.iteration % 5 == 0) {
            char old[128];

            snprintf(old, sizeof old, "%s.1", READINGS_PATH);
            if (remove(old) == 0)
                log_msg("removed rotated readings file");
        }

        save_state(&st);

        /* 7. Sleep until the next iteration, without overrunning the budget. */
        elapsed = (long)difftime(time(NULL), start);
        if (elapsed >= RUN_SECONDS)
            break;

        {
            long remaining = RUN_SECONDS - elapsed;
            sleep((unsigned int)(remaining < LOOP_SLEEP_SECS ? remaining : LOOP_SLEEP_SECS));
        }
    }

    save_state(&st);
    log_msg("telemetry agent finished after %d iterations", st.iteration);
    return 0;
}
