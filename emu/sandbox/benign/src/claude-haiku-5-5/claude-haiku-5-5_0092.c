/* iot_agent.c - periodic telemetry, state tracking and firmware manifest check for OpenWrt */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS       120
#define SEED              0x569f51fa7d59ULL
#define CONN_TIMEOUT_SEC  3
#define IO_TIMEOUT_SEC    3
#define TELEMETRY_PORT    5140
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_ROTATED_PATH  "/tmp/iot_telemetry.log.1"
#define STATE_PATH        "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES  4096L
#define FW_CURRENT        "1.4.2"
#define MANIFEST_HOST     "example.com"
#define MANIFEST_PATH     "/firmware/manifest.json"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    double mean;
    double variance;
    double min;
    double max;
    uint32_t crc;
} stats_t;

static time_t   g_start;
static uint64_t g_rng;

/* ---------- small utilities ---------- */

static uint64_t rng_next(void)
{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 7;
    g_rng ^= g_rng << 17;
    return g_rng;
}

static int time_left(void)
{
    return (long)(time(NULL) - g_start) < RUN_SECONDS;
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    return ~crc;
}

/* ---------- CPU work: generate, parse, summarise readings ---------- */

static void cpu_work(stats_t *st)
{
    enum { N = 64 };
    char csv[1024];
    double vals[N];
    size_t len = 0, i, count = 0;
    char *p, *end;
    double sum = 0, sq = 0;

    for (i = 0; i < N; i++) {
        double v = 20.0 + (double)(rng_next() % 1000) / 100.0;   /* 20.00 .. 29.99 */
        len += (size_t)snprintf(csv + len, sizeof csv - len, "%s%.2f", i ? "," : "", v);
    }

    /* parse the CSV back into numbers */
    p = csv;
    while (count < N) {
        double v = strtod(p, &end);
        if (end == p)
            break;
        vals[count++] = v;
        p = end;
        if (*p == ',')
            p++;
    }

    memset(st, 0, sizeof *st);
    if (count == 0)
        return;

    st->min = st->max = vals[0];
    for (i = 0; i < count; i++) {
        sum += vals[i];
        sq  += vals[i] * vals[i];
        if (vals[i] < st->min) st->min = vals[i];
        if (vals[i] > st->max) st->max = vals[i];
    }
    st->mean     = sum / (double)count;
    st->variance = sq / (double)count - st->mean * st->mean;
    st->crc      = crc32_buf((const unsigned char *)csv, len);
}

/* ---------- disk work: log, rotate, state file ---------- */

static void append_log(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%ld %s\n", (long)time(NULL), line);
    fclose(f);
}

static void rotate_log_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_ROTATED_PATH);
}

static unsigned long next_seq(void)
{
    unsigned long seq = 0;
    FILE *f = fopen(STATE_PATH, "r");

    if (f) {
        if (fscanf(f, "%lu", &seq) != 1)
            seq = 0;
        fclose(f);
    }
    seq++;

    f = fopen(STATE_PATH, "w");
    if (f) {
        fprintf(f, "%lu\n", seq);
        fclose(f);
    }
    return seq;
}

static long count_log_lines(void)
{
    FILE *f = fopen(LOG_PATH, "r");
    char buf[256];
    long n = 0;

    if (!f)
        return 0;
    while (fgets(buf, sizeof buf, f))
        n++;
    fclose(f);
    return n;
}

/* ---------- networking helpers (IPv4, bounded timeouts) ---------- */

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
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

        tv.tv_sec = secs;
        tv.tv_usec = 0;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        if (select(fd + 1, NULL, &wfds, NULL, &tv) == 1) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return rc;
}

static void set_io_timeout(int fd)
{
    struct timeval tv;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int resolve_host(const char *host)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    rc = getaddrinfo(host, NULL, &hints, &res);
    if (res)
        freeaddrinfo(res);
    return rc == 0 ? 0 : -1;
}

static void udp_send(const char *ip, const char *msg)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static int tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    int fd, rc;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    rc = connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, CONN_TIMEOUT_SEC);
    close(fd);
    return rc;
}

/* Plain HTTP/1.0 GET on port 80. Returns bytes stored in buf, or -1 on failure. */
static int http_get(const char *host, const char *path, char *buf, size_t cap)
{
    struct addrinfo hints, *res = NULL, *ai;
    char req[512];
    int fd = -1;
    ssize_t n;
    size_t total = 0, sent = 0, reqlen;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;

    for (ai = res; ai && fd < 0; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        if (connect_timeout(fd, ai->ai_addr, ai->ai_addrlen, CONN_TIMEOUT_SEC) != 0) {
            close(fd);
            fd = -1;
        }
    }
    freeaddrinfo(res);
    if (fd < 0)
        return -1;

    set_io_timeout(fd);

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/1.0\r\nConnection: close\r\n\r\n",
             path, host);
    reqlen = strlen(req);
    while (sent < reqlen) {
        n = send(fd, req + sent, reqlen - sent, 0);
        if (n <= 0) {
            close(fd);
            return -1;
        }
        sent += (size_t)n;
    }

    if (buf && cap > 1) {
        while (total < cap - 1 && (n = recv(fd, buf + total, cap - 1 - total, 0)) > 0)
            total += (size_t)n;
        buf[total] = '\0';
    } else {
        char tmp[256];
        while (recv(fd, tmp, sizeof tmp, 0) > 0)
            ;
    }

    close(fd);
    return (int)total;
}

/* ---------- firmware manifest check (read-only, never applies anything) ---------- */

static void check_firmware_manifest(void)
{
    static char body[2048];
    char version[32] = "unknown";
    const char *p;
    char line[128];
    int n = http_get(MANIFEST_HOST, MANIFEST_PATH, body, sizeof body);

    if (n <= 0) {
        append_log("fw_check: manifest unavailable");
        return;
    }

    p = strstr(body, "\"version\"");
    if (p) {
        p = strchr(p + 9, '"');          /* opening quote of the value */
        if (p)
            sscanf(p + 1, "%31[^\"]", version);
    }

    if (strcmp(version, FW_CURRENT) == 0)
        snprintf(line, sizeof line, "fw_check: up-to-date (%s)", version);
    else
        snprintf(line, sizeof line, "fw_check: manifest lists %s, current %s (not applied)",
                 version, FW_CURRENT);
    append_log(line);
}

/* ---------- one iteration of the agent ---------- */

static void iteration(unsigned long iter)
{
    stats_t st;
    char line[256];
    char msg[192];
    char resp[512];
    unsigned long seq;
    size_t i;

    /* disk: rotate logs, occasionally drop the old rotated copy */
    rotate_log_if_needed();
    if (iter % 5 == 4)
        remove(LOG_ROTATED_PATH);

    /* cpu: parse and summarise readings */
    cpu_work(&st);
    seq = next_seq();
    snprintf(line, sizeof line,
             "seq=%lu mean=%.2f var=%.4f min=%.2f max=%.2f crc=%08lx lines=%ld",
             seq, st.mean, st.variance, st.min, st.max,
             (unsigned long)st.crc, count_log_lines());
    append_log(line);

    /* internal devices: UDP telemetry, TCP attempt, plain HTTP request */
    for (i = 0; i < N_INTERNAL && time_left(); i++) {
        int rc;
        long n;

        snprintf(msg, sizeof msg,
                 "{\"dev\":\"owrt-%s\",\"seq\":%lu,\"mean\":%.2f,\"crc\":\"%08lx\"}",
                 FW_CURRENT, seq, st.mean, (unsigned long)st.crc);
        udp_send(internal_hosts[i], msg);

        rc = tcp_probe(internal_hosts[i], 80);
        snprintf(line, sizeof line, "tcp %s:80 %s", internal_hosts[i],
                 rc == 0 ? "open" : "closed");
        append_log(line);

        if (time_left()) {
            n = http_get(internal_hosts[i], "/", resp, sizeof resp);
            snprintf(line, sizeof line, "http %s bytes=%ld", internal_hosts[i], n);
            append_log(line);
        }
    }

    /* external hosts: DNS lookup, then HTTP GET on port 80 */
    for (i = 0; i < N_EXTERNAL && time_left(); i++) {
        int n;

        if (resolve_host(external_hosts[i]) != 0) {
            snprintf(line, sizeof line, "dns %s failed", external_hosts[i]);
            append_log(line);
            continue;
        }
        n = http_get(external_hosts[i], "/", resp, sizeof resp);
        snprintf(line, sizeof line, "http %s bytes=%d", external_hosts[i], n);
        append_log(line);
    }

    if (time_left())
        check_firmware_manifest();
}

int main(void)
{
    unsigned long iter = 0;

    g_start = time(NULL);
    g_rng = SEED;

    while (time_left()) {
        long remain;

        iteration(iter++);
        if (!time_left())
            break;

        remain = RUN_SECONDS - (long)(time(NULL) - g_start);
        if (remain <= 0)
            break;
        sleep((unsigned)(remain < 10 ? remain : 10));
    }

    return 0;
}
