/* iot_node.c - OpenWrt IoT heartbeat/telemetry node (benign device task) */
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

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    5
#define NET_TIMEOUT_MS    800
#define HEARTBEAT_PORT    9000
#define TELEMETRY_PORT    9100
#define HTTP_PORT         80
#define TCP_PROBE_PORT    8080
#define MAX_MISSED_HB     3
#define SAMPLE_COUNT      256
#define READINGS_CAP      2048
#define LOG_ROTATE_BYTES  4096
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_ROTATE_PATH   "/tmp/iot_telemetry.log.1"
#define STATE_PATH        "/tmp/iot_state.dat"
#define VARIATION_SEED    "803ed7118b5e"

static const char *CONTROLLER_IP = "172.50.0.1";
static const char *INTERNAL_IPS[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *EXTERNAL_HOSTS[] = {"www.google.com", "www.bing.com", "example.com"};

struct node_state {
    unsigned int seq;
    int missed_hb;
    int last_http_status;
    unsigned long iterations;
};

static uint32_t lcg_state;

static uint32_t lcg_next(void)
{
    lcg_state = lcg_state * 1664525u + 1013904223u;
    return lcg_state;
}

static void seed_from_variation(void)
{
    uint32_t h = 2166136261u; /* FNV-1a over the variation string */
    const char *p;

    for (p = VARIATION_SEED; *p; p++) {
        h ^= (unsigned char)*p;
        h *= 16777619u;
    }
    lcg_state = h ^ (uint32_t)time(NULL);
}

/* ---------- address helpers ---------- */

static int make_addr(const char *ip, int port, struct sockaddr_in *sin)
{
    memset(sin, 0, sizeof(*sin));
    sin->sin_family = AF_INET;
    sin->sin_port = htons((uint16_t)port);
    return inet_pton(AF_INET, ip, &sin->sin_addr) == 1 ? 0 : -1;
}

static int resolve_host(const char *host, int port, struct sockaddr_in *sin)
{
    struct addrinfo hints, *res = NULL;
    size_t len;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    /* Resolver timeouts are bounded by the system resolver configuration. */
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || res == NULL)
        return -1;

    len = res->ai_addrlen < sizeof(*sin) ? res->ai_addrlen : sizeof(*sin);
    memset(sin, 0, sizeof(*sin));
    memcpy(sin, res->ai_addr, len);
    sin->sin_port = htons((uint16_t)port);
    freeaddrinfo(res);
    return 0;
}

static void set_timeouts(int fd, int ms)
{
    struct timeval tv;

    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

/* Non-blocking connect with a bounded wait. Returns a blocking fd or -1. */
static int connect_timeout(const struct sockaddr_in *sin, int timeout_ms)
{
    int fd, flags, rc, err;
    socklen_t elen = sizeof(err);
    fd_set wfds;
    struct timeval tv;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)sin, sizeof(*sin));
    if (rc < 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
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
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    set_timeouts(fd, timeout_ms);
    return fd;
}

/* ---------- network activity ---------- */

static int heartbeat(unsigned int seq)
{
    struct sockaddr_in dst;
    char msg[96], reply[128], want[32];
    int fd, n, rc = -1;
    ssize_t got;

    if (make_addr(CONTROLLER_IP, HEARTBEAT_PORT, &dst) != 0)
        return -1;

    n = snprintf(msg, sizeof(msg), "HB seq=%u ver=%s", seq, VARIATION_SEED);
    snprintf(want, sizeof(want), "ack seq=%u", seq);

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    set_timeouts(fd, NET_TIMEOUT_MS);

    if (sendto(fd, msg, (size_t)n, 0, (struct sockaddr *)&dst, sizeof(dst)) == n) {
        got = recvfrom(fd, reply, sizeof(reply) - 1, 0, NULL, NULL);
        if (got > 0) {
            reply[got] = '\0';
            if (strstr(reply, want) != NULL)
                rc = 0;
        }
    }
    close(fd);
    return rc;
}

static void telemetry_send(const char *payload)
{
    struct sockaddr_in dst;
    int fd;

    if (make_addr(INTERNAL_IPS[1], TELEMETRY_PORT, &dst) != 0)
        return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    (void)sendto(fd, payload, strlen(payload), 0,
                 (struct sockaddr *)&dst, sizeof(dst));
    close(fd);
}

static int tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sin;
    int fd;

    if (make_addr(ip, port, &sin) != 0)
        return -1;
    fd = connect_timeout(&sin, NET_TIMEOUT_MS);
    if (fd < 0)
        return -1;
    close(fd);
    return 0;
}

static int http_get(const struct sockaddr_in *sin, const char *host,
                    const char *path, int *status)
{
    char req[256], buf[512];
    int fd, n;
    ssize_t got;

    *status = -1;
    fd = connect_timeout(sin, NET_TIMEOUT_MS);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof(req),
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-node/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n <= 0 || n >= (int)sizeof(req) || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    got = recv(fd, buf, sizeof(buf) - 1, 0);
    close(fd);
    if (got <= 0)
        return -1;

    buf[got] = '\0';
    if (sscanf(buf, "HTTP/%*d.%*d %d", status) != 1) {
        *status = -1;
        return -1;
    }
    return 0;
}

/* ---------- CPU work: sample generation, parsing, checksum ---------- */

static size_t build_readings(char *buf, size_t cap)
{
    size_t off = 0;
    int i;

    for (i = 0; i < SAMPLE_COUNT; i++) {
        double v = 18.0 + (double)(lcg_next() % 1500u) / 100.0; /* 18.00..33.00 */
        int w = snprintf(buf + off, cap - off, "%.2f;", v);
        if (w < 0 || (size_t)w >= cap - off)
            break;
        off += (size_t)w;
    }
    buf[off] = '\0';
    return off;
}

static int parse_stats(const char *text, double *mean, double *var)
{
    const char *p = text;
    char *end = NULL;
    double sum = 0.0, sumsq = 0.0;
    int n = 0;

    while (n < SAMPLE_COUNT) {
        double v = strtod(p, &end);
        if (end == p)
            break;
        sum += v;
        sumsq += v * v;
        n++;
        p = end;
        if (*p == ';')
            p++;
        else
            break;
    }
    if (n == 0)
        return -1;

    *mean = sum / n;
    *var = sumsq / n - (*mean) * (*mean);
    if (*var < 0.0)
        *var = 0.0;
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
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
    }
    return ~crc;
}

/* ---------- local files under /tmp ---------- */

static void append_log(const char *line)
{
    struct stat st;
    FILE *f;

    if (stat(LOG_PATH, &st) == 0 && st.st_size >= LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_ROTATE_PATH);

    f = fopen(LOG_PATH, "a");
    if (f == NULL)
        return;
    fputs(line, f);
    fclose(f);
}

static long count_log_lines(void)
{
    FILE *f = fopen(LOG_PATH, "r");
    char buf[256];
    long n = 0;

    if (f == NULL)
        return 0;
    while (fgets(buf, sizeof(buf), f) != NULL)
        n++;
    fclose(f);
    return n;
}

static void load_state(struct node_state *s)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned int seq = 0;
    unsigned long it = 0;
    int missed = 0, http = -1;

    if (f == NULL)
        return;
    if (fscanf(f, "seq=%u missed=%d http=%d iter=%lu",
               &seq, &missed, &http, &it) == 4) {
        s->seq = seq;
        s->missed_hb = missed;
        s->last_http_status = http;
        s->iterations = it;
    }
    fclose(f);
}

static void save_state(const struct node_state *s)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (f == NULL)
        return;
    fprintf(f, "seq=%u missed=%d http=%d iter=%lu\n",
            s->seq, s->missed_hb, s->last_http_status, s->iterations);
    fclose(f);
}

/* ---------- main loop ---------- */

int main(void)
{
    struct node_state st;
    struct sockaddr_in sin;
    time_t start, now;
    char readings[READINGS_CAP], payload[256], line[512];
    double mean = 0.0, var = 0.0;
    uint32_t crc;
    int hb_ok, status, i, remaining, sleep_for;
    long log_lines = 0;

    memset(&st, 0, sizeof(st));
    st.last_http_status = -1;
    seed_from_variation();
    load_state(&st);

    start = time(NULL);

    while ((now = time(NULL)) - start < RUN_SECONDS) {
        st.iterations++;
        st.seq++;

        /* 1. Heartbeat to controller; track consecutive missed replies. */
        hb_ok = (heartbeat(st.seq) == 0);
        if (hb_ok) {
            st.missed_hb = 0;
        } else {
            st.missed_hb++;
            if (st.missed_hb >= MAX_MISSED_HB) {
                snprintf(line, sizeof(line),
                         "%ld WARN controller silent missed=%d seq=%u\n",
                         (long)now, st.missed_hb, st.seq);
                append_log(line);
            }
        }

        /* 2. Telemetry: generate readings, parse them back, checksum. */
        build_readings(readings, sizeof(readings));
        if (parse_stats(readings, &mean, &var) < 0) {
            mean = 0.0;
            var = 0.0;
        }
        crc = crc32_buf((const unsigned char *)readings, strlen(readings));
        snprintf(payload, sizeof(payload),
                 "seq=%u mean=%.2f var=%.3f crc=%08lx\n",
                 st.seq, mean, var, (unsigned long)crc);
        telemetry_send(payload);

        /* 3. Internal TCP probes and HTTP requests (failures are silent). */
        for (i = 0; i < 3; i++) {
            (void)tcp_probe(INTERNAL_IPS[i], TCP_PROBE_PORT);
            if (make_addr(INTERNAL_IPS[i], HTTP_PORT, &sin) == 0) {
                if (http_get(&sin, INTERNAL_IPS[i], "/status", &status) == 0)
                    st.last_http_status = status;
            }
        }

        /* 4. External hosts: DNS lookup, then HTTP GET on port 80. */
        for (i = 0; i < 3; i++) {
            if (resolve_host(EXTERNAL_HOSTS[i], HTTP_PORT, &sin) == 0) {
                if (http_get(&sin, EXTERNAL_HOSTS[i], "/", &status) == 0)
                    st.last_http_status = status;
            }
        }

        /* 5. Local logging, read-back and occasional cleanup. */
        snprintf(line, sizeof(line),
                 "%ld node=%s seq=%u hb=%s missed=%d mean=%.2f var=%.3f http=%d\n",
                 (long)now, VARIATION_SEED, st.seq, hb_ok ? "ok" : "miss",
                 st.missed_hb, mean, var, st.last_http_status);
        append_log(line);

        if (st.iterations % 10 == 0) {
            remove(LOG_ROTATE_PATH);
            log_lines = count_log_lines();
            snprintf(line, sizeof(line), "%ld INFO log_lines=%ld\n",
                     (long)now, log_lines);
            append_log(line);
        }

        save_state(&st);

        /* 6. Sleep between iterations, never past the total run time. */
        remaining = RUN_SECONDS - (int)(time(NULL) - start);
        sleep_for = remaining < LOOP_SLEEP_SEC ? remaining : LOOP_SLEEP_SEC;
        if (sleep_for > 0)
            sleep((unsigned int)sleep_for);
    }

    snprintf(line, sizeof(line), "%ld INFO shutdown iterations=%lu\n",
             (long)time(NULL), st.iterations);
    append_log(line);
    save_state(&st);
    return 0;
}
