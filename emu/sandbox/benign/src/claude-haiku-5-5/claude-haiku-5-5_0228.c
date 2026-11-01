/*
 * iot_agent.c - heartbeat and telemetry agent for an embedded OpenWrt device.
 * Build: $(CC) -std=c99 -Wall -Wextra -o iot_agent iot_agent.c
 */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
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

#define RUN_SECONDS           120
#define LOOP_SLEEP_SEC        5
#define NET_TIMEOUT_SEC       2
#define MAX_MISSED            3
#define READINGS_PER_ITER     32
#define DEVICE_ID             "dev-31aa1798af2d"

#define CONTROLLER_IP         "172.50.0.1"
#define CONTROLLER_PORT       9999
#define PEER_IP               "172.50.0.2"
#define PEER_PORT             8080
#define GATEWAY_IP            "192.168.1.1"

#define STATE_FILE            "/tmp/iot_agent_state.dat"
#define LOG_FILE              "/tmp/iot_agent.log"
#define READINGS_FILE         "/tmp/iot_readings.csv"
#define LOG_ROTATE_BYTES      4096L
#define READINGS_ROTATE_BYTES 8192L

static const char *EXT_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };
#define EXT_COUNT (sizeof(EXT_HOSTS) / sizeof(EXT_HOSTS[0]))

struct agent_state {
    unsigned seq;
    unsigned missed;
    unsigned long hb_ok;
    unsigned long hb_fail;
};

static uint32_t rng_state = 1u;

/* ---------- small utilities ---------- */

static double mono_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void sleep_sec(double s)
{
    struct timespec req, rem;
    if (s <= 0.0)
        return;
    req.tv_sec = (time_t)s;
    req.tv_nsec = (long)((s - (double)req.tv_sec) * 1e9);
    while (nanosleep(&req, &rem) == -1 && errno == EINTR)
        req = rem;
}

static uint32_t rng_next(void)
{
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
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

static long file_size(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0)
        return 0;
    return (long)st.st_size;
}

/* Rotate a file under /tmp once it grows past the limit. */
static void rotate_if_big(const char *path, long limit)
{
    char old[128];
    if (file_size(path) <= limit)
        return;
    snprintf(old, sizeof(old), "%s.1", path);
    rename(path, old);
}

static void log_msg(const char *fmt, ...)
{
    FILE *f;
    va_list ap;
    time_t t = time(NULL);
    char ts[32];

    rotate_if_big(LOG_FILE, LOG_ROTATE_BYTES);
    f = fopen(LOG_FILE, "a");
    if (!f)
        return;
    strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", localtime(&t));
    fprintf(f, "[%s] ", ts);
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

/* ---------- sensor-style CPU work and readings file ---------- */

static void sample_readings(double *mean, double *var, double *vmin, double *vmax,
                            uint32_t *crc, char *csv, size_t csvlen)
{
    double v[READINGS_PER_ITER];
    double sum = 0.0, acc = 0.0;
    size_t off = 0;
    int i, n = READINGS_PER_ITER;

    for (i = 0; i < n; i++) {
        v[i] = 18.0 + (double)(rng_next() % 1000u) / 100.0;
        sum += v[i];
    }
    *mean = sum / n;
    *vmin = *vmax = v[0];

    for (i = 0; i < n; i++) {
        double d = v[i] - *mean;
        int w;
        acc += d * d;
        if (v[i] < *vmin) *vmin = v[i];
        if (v[i] > *vmax) *vmax = v[i];
        w = snprintf(csv + off, csvlen - off, "%.2f;", v[i]);
        if (w > 0 && (size_t)w < csvlen - off)
            off += (size_t)w;
    }
    *var = acc / n;
    *crc = crc32_buf((const unsigned char *)csv, off);
}

static void append_row(const char *path, unsigned seq, double mean, double var,
                       double vmin, double vmax, uint32_t crc)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    fprintf(f, "%u,%.3f,%.3f,%.2f,%.2f,%08lx\n", seq, mean, var, vmin, vmax,
            (unsigned long)crc);
    fclose(f);
}

static unsigned count_lines(const char *path)
{
    FILE *f = fopen(path, "r");
    char line[128];
    unsigned n = 0;
    if (!f)
        return 0;
    while (fgets(line, sizeof(line), f))
        n++;
    fclose(f);
    return n;
}

/* ---------- state file ---------- */

static void load_state(struct agent_state *st)
{
    FILE *f = fopen(STATE_FILE, "r");
    memset(st, 0, sizeof(*st));
    if (!f)
        return;
    if (fscanf(f, "%u %u %lu %lu", &st->seq, &st->missed,
               &st->hb_ok, &st->hb_fail) != 4)
        memset(st, 0, sizeof(*st));
    fclose(f);
}

static int save_state(const struct agent_state *st)
{
    char tmp[160];
    FILE *f;

    snprintf(tmp, sizeof(tmp), "%s.tmp", STATE_FILE);
    f = fopen(tmp, "w");
    if (!f)
        return -1;
    fprintf(f, "%u %u %lu %lu\n", st->seq, st->missed, st->hb_ok, st->hb_fail);
    fclose(f);
    return rename(tmp, STATE_FILE);
}

/* ---------- networking (all operations bounded by timeouts) ---------- */

static void set_io_timeout(int fd, int sec)
{
    struct timeval tv;
    tv.tv_sec = sec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

/* Non-blocking connect with a bounded wait; returns a blocking socket or -1. */
static int connect_timeout(const struct addrinfo *ai, int sec)
{
    int fd, flags, err = 0, rc;
    socklen_t len = sizeof(err);
    fd_set wfds;
    struct timeval tv;

    fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
    if (rc != 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = sec;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0 ||
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0 ||
            err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

static int tcp_connect_host(const char *host, int port, int sec)
{
    struct addrinfo hints, *res = NULL, *p;
    char portstr[8];
    int fd = -1;

    snprintf(portstr, sizeof(portstr), "%d", port);
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, portstr, &hints, &res) != 0)
        return -1;
    for (p = res; p != NULL && fd < 0; p = p->ai_next)
        fd = connect_timeout(p, sec);
    freeaddrinfo(res);

    if (fd >= 0)
        set_io_timeout(fd, sec);
    return fd;
}

/* UDP request/reply heartbeat. Returns reply length, or -1 on timeout/error. */
static int udp_exchange(const char *ip, int port, const char *msg,
                        char *reply, size_t rlen)
{
    int fd;
    struct sockaddr_in sa;
    ssize_t n;

    if (rlen < 2)
        return -1;

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    set_io_timeout(fd, NET_TIMEOUT_SEC);

    if (sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        close(fd);
        return -1;
    }
    n = recvfrom(fd, reply, rlen - 1, 0, NULL, NULL);
    close(fd);
    if (n <= 0)
        return -1;
    reply[n] = '\0';
    return (int)n;
}

/* Plain HTTP/1.0 GET on port 80. Stores the status code on success. */
static int http_get(const char *host, const char *path, int *status_out)
{
    char req[512], buf[512];
    ssize_t n;
    int fd;

    fd = tcp_connect_host(host, 80, NET_TIMEOUT_SEC);
    if (fd < 0)
        return -1;

    snprintf(req, sizeof(req),
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/1.0\r\n"
             "Connection: close\r\n\r\n", path, host);

    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }
    n = recv(fd, buf, sizeof(buf) - 1, 0);
    close(fd);
    if (n <= 0)
        return -1;

    buf[n] = '\0';
    *status_out = -1;
    sscanf(buf, "HTTP/%*d.%*d %d", status_out);
    return 0;
}

static void probe_external(unsigned idx, unsigned *ok, unsigned *fail)
{
    const char *host = EXT_HOSTS[idx % EXT_COUNT];
    int status = -1;

    if (http_get(host, "/", &status) == 0 && status > 0) {
        (*ok)++;
        log_msg("GET %s -> %d", host, status);
    } else {
        (*fail)++;
    }
}

/* ---------- main loop ---------- */

int main(void)
{
    struct agent_state st, check;
    double start = mono_now();
    unsigned iter = 0, ext_ok = 0, ext_fail = 0;
    char msg[256], reply[128];
    char csv[READINGS_PER_ITER * 8];
    double mean, var, vmin, vmax, left;
    uint32_t crc;
    int status = -1, fd;

    rng_state = 0x31aa1798u | 1u;
    load_state(&st);
    log_msg("agent start device=%s seq=%u", DEVICE_ID, st.seq);

    while (RUN_SECONDS - (mono_now() - start) > 0.0) {
        iter++;
        st.seq++;

        /* CPU work: synthesize readings, statistics, checksum */
        sample_readings(&mean, &var, &vmin, &vmax, &crc, csv, sizeof(csv));

        /* Disk work: append readings, then read the file back */
        rotate_if_big(READINGS_FILE, READINGS_ROTATE_BYTES);
        append_row(READINGS_FILE, st.seq, mean, var, vmin, vmax, crc);
        (void)count_lines(READINGS_FILE);

        /* Heartbeat to controller and missed-reply tracking */
        snprintf(msg, sizeof(msg), "HB dev=%s seq=%u ts=%ld mean=%.3f crc=%08lx",
                 DEVICE_ID, st.seq, (long)time(NULL), mean, (unsigned long)crc);
        if (udp_exchange(CONTROLLER_IP, CONTROLLER_PORT, msg,
                         reply, sizeof(reply)) > 0) {
            st.missed = 0;
            st.hb_ok++;
        } else {
            st.missed++;
            st.hb_fail++;
            if (st.missed >= MAX_MISSED)
                log_msg("controller silent: %u missed heartbeats", st.missed);
        }

        /* Peer TCP connection check */
        fd = tcp_connect_host(PEER_IP, PEER_PORT, NET_TIMEOUT_SEC);
        if (fd >= 0) {
            close(fd);
            log_msg("peer %s:%d reachable", PEER_IP, PEER_PORT);
        }

        /* Gateway status request */
        if (http_get(GATEWAY_IP, "/status", &status) == 0)
            log_msg("gateway status %d", status);

        /* External reachability, every third iteration */
        if (iter % 3 == 0)
            probe_external(iter / 3, &ext_ok, &ext_fail);

        /* Persist state and verify it reads back */
        if (save_state(&st) == 0) {
            load_state(&check);
            if (check.seq != st.seq)
                log_msg("state readback mismatch");
        }

        left = RUN_SECONDS - (mono_now() - start);
        sleep_sec(left < LOOP_SLEEP_SEC ? left : LOOP_SLEEP_SEC);
    }

    log_msg("run complete iterations=%u ext_ok=%u ext_fail=%u", iter, ext_ok, ext_fail);
    return 0;
}
