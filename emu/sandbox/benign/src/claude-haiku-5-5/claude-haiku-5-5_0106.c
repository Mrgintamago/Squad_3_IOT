/*
 * iot_telemetry.c - sensor telemetry and log maintenance task for an
 * OpenWrt gateway. Build: gcc -std=c99 -Wall -Os -o iot_telemetry iot_telemetry.c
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

#define RUN_SECONDS         120
#define LOOP_SLEEP_SEC      3
#define TELEMETRY_DIR       "/tmp/iot_telemetry"
#define LOG_FILE            TELEMETRY_DIR "/device.log"
#define READINGS_FILE       TELEMETRY_DIR "/readings.csv"
#define STATE_FILE          TELEMETRY_DIR "/state.txt"
#define LOG_MAX_BYTES       (16 * 1024)
#define LOG_MAX_AGE_SEC     40
#define LOG_KEEP            3
#define READINGS_MAX_BYTES  (8 * 1024)
#define READINGS_PER_ROUND  8
#define NET_TIMEOUT_MS      1000
#define IO_TIMEOUT_SEC      2
#define TELEMETRY_UDP_PORT  5140
#define HTTP_PORT           80
#define HTTP_MAX_READ       4096
#define LINE_MAX_LEN        160

static const char *const internal_hosts[] = {
    "172.50.0.1", "172.50.0.2", "192.168.1.1"
};
static const char *const external_hosts[] = {
    "www.google.com", "www.bing.com", "example.com"
};

typedef struct {
    unsigned long rounds;
    unsigned long net_ok;
    unsigned long net_fail;
    unsigned long readings_total;
    uint32_t last_crc;
} state_t;

typedef struct {
    size_t count;
    double mean;
    double m2;
    double min;
    double max;
    uint32_t crc;
} summary_t;

static state_t g_state;
static uint32_t crc_table[256];
static time_t log_opened_at;
static uint64_t rng_state = 0x4c0856b2516aULL; /* variation seed */

/* ---------- small utilities ---------- */

static uint32_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static double rng_range(double lo, double hi)
{
    return lo + (hi - lo) * ((rng_next() % 10000) / 10000.0);
}

static void crc32_init(void)
{
    uint32_t i;
    int k;
    for (i = 0; i < 256; i++) {
        uint32_t c = i;
        for (k = 0; k < 8; k++)
            c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crc_table[i] = c;
    }
}

static uint32_t crc32_update(uint32_t crc, const unsigned char *buf, size_t len)
{
    size_t i;
    crc = ~crc;
    for (i = 0; i < len; i++)
        crc = crc_table[(crc ^ buf[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

static void timestamp(char *buf, size_t n)
{
    time_t now = time(NULL);
    struct tm tmv;
    gmtime_r(&now, &tmv);
    strftime(buf, n, "%Y-%m-%dT%H:%M:%SZ", &tmv);
}

static long file_size(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0)
        return 0;
    return (long)st.st_size;
}

static void ensure_dir(void)
{
    if (mkdir(TELEMETRY_DIR, 0700) < 0 && errno != EEXIST) {
        /* Not fatal: later file operations simply fail quietly. */
    }
}

/* ---------- log handling and rotation ---------- */

static void rotate_logs(void)
{
    char from[256], to[256];
    int i;

    snprintf(to, sizeof to, "%s.%d", LOG_FILE, LOG_KEEP);
    unlink(to);
    for (i = LOG_KEEP - 1; i >= 1; i--) {
        snprintf(from, sizeof from, "%s.%d", LOG_FILE, i);
        snprintf(to, sizeof to, "%s.%d", LOG_FILE, i + 1);
        rename(from, to);
    }
    rename(LOG_FILE, LOG_FILE ".1");
    log_opened_at = time(NULL);
}

static void log_line(const char *msg)
{
    char ts[32];
    time_t now = time(NULL);
    FILE *fp;

    if (file_size(LOG_FILE) >= LOG_MAX_BYTES ||
        now - log_opened_at >= LOG_MAX_AGE_SEC)
        rotate_logs();

    fp = fopen(LOG_FILE, "a");
    if (!fp)
        return;
    timestamp(ts, sizeof ts);
    fprintf(fp, "%s %s\n", ts, msg);
    fclose(fp);
}

/* ---------- readings: write, read back, compute statistics ---------- */

static void append_readings(void)
{
    FILE *fp;
    time_t now = time(NULL);
    int i;

    if (file_size(READINGS_FILE) >= READINGS_MAX_BYTES)
        unlink(READINGS_FILE);

    fp = fopen(READINGS_FILE, "a");
    if (!fp)
        return;
    for (i = 0; i < READINGS_PER_ROUND; i++) {
        fprintf(fp, "%ld,node-%02u,%.2f,%.1f\n",
                (long)now + i,
                (unsigned)(rng_next() % 6),
                rng_range(18.0, 32.0),
                rng_range(30.0, 70.0));
    }
    fclose(fp);
    g_state.readings_total += READINGS_PER_ROUND;
}

static int analyze_readings(summary_t *s)
{
    char line[LINE_MAX_LEN];
    FILE *fp;

    memset(s, 0, sizeof *s);
    fp = fopen(READINGS_FILE, "r");
    if (!fp)
        return -1;

    while (fgets(line, sizeof line, fp)) {
        long ts;
        char sensor[32];
        double temp, hum, delta;

        s->crc = crc32_update(s->crc, (const unsigned char *)line, strlen(line));
        if (sscanf(line, "%ld,%31[^,],%lf,%lf", &ts, sensor, &temp, &hum) != 4)
            continue;

        /* Welford's online mean/variance. */
        s->count++;
        delta = temp - s->mean;
        s->mean += delta / (double)s->count;
        s->m2 += delta * (temp - s->mean);
        if (s->count == 1 || temp < s->min)
            s->min = temp;
        if (s->count == 1 || temp > s->max)
            s->max = temp;
    }
    fclose(fp);
    return 0;
}

/* ---------- state file: write atomically, read back on start ---------- */

static void read_state(void)
{
    char line[128];
    unsigned long v;
    FILE *fp = fopen(STATE_FILE, "r");

    if (!fp)
        return;
    while (fgets(line, sizeof line, fp)) {
        if (sscanf(line, "rounds=%lu", &v) == 1)
            g_state.rounds = v;
        else if (sscanf(line, "net_ok=%lu", &v) == 1)
            g_state.net_ok = v;
        else if (sscanf(line, "net_fail=%lu", &v) == 1)
            g_state.net_fail = v;
        else if (sscanf(line, "readings=%lu", &v) == 1)
            g_state.readings_total = v;
    }
    fclose(fp);
}

static void write_state(time_t start)
{
    char tmp[256];
    FILE *fp;

    snprintf(tmp, sizeof tmp, "%s.tmp", STATE_FILE);
    fp = fopen(tmp, "w");
    if (!fp)
        return;
    fprintf(fp,
            "rounds=%lu\nnet_ok=%lu\nnet_fail=%lu\nreadings=%lu\n"
            "last_crc=%08x\nelapsed=%ld\n",
            g_state.rounds, g_state.net_ok, g_state.net_fail,
            g_state.readings_total, (unsigned int)g_state.last_crc,
            (long)(time(NULL) - start));
    fclose(fp);
    rename(tmp, STATE_FILE);
}

/* ---------- networking (all operations bounded by timeouts) ---------- */

static int send_udp(const char *ip, unsigned short port, const char *payload)
{
    struct sockaddr_in sa;
    struct timeval tv = { 1, 0 };
    ssize_t n;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    n = sendto(fd, payload, strlen(payload), 0,
               (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return n < 0 ? -1 : 0;
}

static int tcp_connect_timeout(const struct sockaddr *sa, socklen_t salen,
                               int timeout_ms)
{
    struct timeval tv, io;
    fd_set wfds;
    int fd, flags, rc, err = 0;
    socklen_t elen = sizeof err;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, salen);
    if (rc < 0 && errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0 &&
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) == 0 &&
            err == 0)
            rc = 0;
        else
            rc = -1;
    }
    if (rc < 0) {
        close(fd);
        return -1;
    }

    /* Restore blocking mode with bounded send/receive timeouts. */
    fcntl(fd, F_SETFL, flags);
    io.tv_sec = IO_TIMEOUT_SEC;
    io.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
    return fd;
}

/* Returns HTTP status code, or -1 on failure. */
static int http_get_on_fd(int fd, const char *host, const char *path,
                          uint32_t *crc_out)
{
    char req[256];
    unsigned char chunk[512];
    int n, status = -1;
    size_t total = 0;
    uint32_t crc = 0;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\n"
                 "User-Agent: iot-telemetry/1.2\r\nConnection: close\r\n\r\n",
                 path, host);
    if (n < 0 || (size_t)n >= sizeof req)
        return -1;
    if (send(fd, req, (size_t)n, MSG_NOSIGNAL) != n)
        return -1;

    for (;;) {
        ssize_t r = recv(fd, chunk, sizeof chunk - 1, 0);
        if (r <= 0)
            break; /* EOF, timeout or error: stop quietly */
        chunk[r] = '\0';
        if (status < 0)
            sscanf((char *)chunk, "HTTP/%*d.%*d %d", &status);
        total += (size_t)r;
        crc = crc32_update(crc, chunk, (size_t)r);
        if (total >= HTTP_MAX_READ)
            break;
    }

    if (crc_out)
        *crc_out = crc;
    return status;
}

static void internal_round(const char *telemetry)
{
    size_t i;
    for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
        const char *ip = internal_hosts[i];
        struct sockaddr_in sa;
        int fd, status;

        if (send_udp(ip, TELEMETRY_UDP_PORT, telemetry) == 0)
            g_state.net_ok++;
        else
            g_state.net_fail++;

        memset(&sa, 0, sizeof sa);
        sa.sin_family = AF_INET;
        sa.sin_port = htons(HTTP_PORT);
        if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
            continue;

        fd = tcp_connect_timeout((struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_MS);
        if (fd < 0) {
            g_state.net_fail++;
            continue;
        }
        status = http_get_on_fd(fd, ip, "/status", NULL);
        close(fd);

        if (status > 0)
            g_state.net_ok++;
        else
            g_state.net_fail++;
    }
}

static void external_round(void)
{
    size_t i;
    for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
        struct addrinfo hints, *res = NULL, *ai;
        char msg[160];
        uint32_t crc = 0;
        int fd = -1, status = -1;

        memset(&hints, 0, sizeof hints);
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;

        if (getaddrinfo(external_hosts[i], "80", &hints, &res) != 0 || !res) {
            g_state.net_fail++;
            snprintf(msg, sizeof msg, "dns lookup failed host=%s", external_hosts[i]);
            log_line(msg);
            continue;
        }

        for (ai = res; ai && fd < 0; ai = ai->ai_next)
            fd = tcp_connect_timeout(ai->ai_addr, ai->ai_addrlen, NET_TIMEOUT_MS);

        if (fd >= 0) {
            status = http_get_on_fd(fd, external_hosts[i], "/", &crc);
            close(fd);
        }
        freeaddrinfo(res);

        if (status > 0)
            g_state.net_ok++;
        else
            g_state.net_fail++;

        snprintf(msg, sizeof msg, "http get host=%s status=%d crc=%08x",
                 external_hosts[i], status, (unsigned int)crc);
        log_line(msg);
    }
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    char msg[256], telemetry[256];
    summary_t sum;

    signal(SIGPIPE, SIG_IGN);
    crc32_init();
    ensure_dir();
    read_state();

    log_opened_at = time(NULL);
    log_line("telemetry task started");

    while (time(NULL) - start < RUN_SECONDS) {
        time_t elapsed;

        g_state.rounds++;
        append_readings();

        if (analyze_readings(&sum) == 0 && sum.count > 0) {
            g_state.last_crc = sum.crc;
            snprintf(msg, sizeof msg,
                     "round=%lu samples=%lu mean=%.2f var=%.3f min=%.2f max=%.2f crc=%08x",
                     g_state.rounds, (unsigned long)sum.count, sum.mean,
                     sum.count > 1 ? sum.m2 / (double)(sum.count - 1) : 0.0,
                     sum.min, sum.max, (unsigned int)sum.crc);
        } else {
            snprintf(msg, sizeof msg, "round=%lu no valid samples", g_state.rounds);
        }
        log_line(msg);

        snprintf(telemetry, sizeof telemetry,
                 "{\"dev\":\"gw-4c0856\",\"round\":%lu,\"samples\":%lu,"
                 "\"mean\":%.2f,\"crc\":\"%08x\"}",
                 g_state.rounds, (unsigned long)sum.count, sum.mean,
                 (unsigned int)sum.crc);

        internal_round(telemetry);
        external_round();
        write_state(start);

        elapsed = time(NULL) - start;
        if (elapsed >= RUN_SECONDS)
            break;
        sleep((unsigned int)((RUN_SECONDS - elapsed) < LOOP_SLEEP_SEC
                                 ? (RUN_SECONDS - elapsed)
                                 : LOOP_SLEEP_SEC));
    }

    log_line("telemetry task finished");
    write_state(start);
    return 0;
}
