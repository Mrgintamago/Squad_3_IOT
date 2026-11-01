/*
 * iot_telemetry.c - sensor telemetry agent for an OpenWrt IoT gateway.
 * Samples sensors, checksums and logs readings under /tmp, reports
 * telemetry over UDP, probes peers over TCP and runs short HTTP checks.
 * Runs for about RUN_SECONDS and exits with status 0.
 */
#define _POSIX_C_SOURCE 200809L

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include <math.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS          120
#define ITER_SLEEP_MS       2000
#define NET_EVERY              5
#define READINGS_MAX_LINES    200
#define LOG_MAX_BYTES        4096
#define IO_TIMEOUT_SEC         2
#define CONNECT_TIMEOUT_SEC    3
#define TELEMETRY_PORT      9000
#define PROBE_PORT          8080

#define LOG_PATH      "/tmp/iot_telemetry.log"
#define LOG_ROTATED   "/tmp/iot_telemetry.log.1"
#define STATE_PATH    "/tmp/iot_state.txt"
#define STATE_TMP     "/tmp/iot_state.txt.tmp"
#define READINGS_PATH "/tmp/iot_readings.csv"

typedef struct {
    long ts;
    int  temp_c10;   /* tenths of degrees C */
    int  hum_pct;
    int  press_hpa;
} reading_t;

typedef struct {
    int    count;
    double mean;
    double stddev;
} stats_t;

static uint32_t crc_table[256];
/* Seed derived from the variation seed f8d0f6c73e33 (low 32 bits). */
static uint32_t rng_state = 0x73e33u ^ 0xf8d0f6c7u;

static void crc_init(void)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        crc_table[i] = c;
    }
}

static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++)
        c = crc_table[(c ^ buf[i]) & 0xFFu] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

static uint32_t rng_next(void)
{
    rng_state = rng_state * 1664525u + 1013904223u;
    return (rng_state >> 16) & 0xFFFFu;
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    ts.tv_sec  = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static void append_log(const char *msg)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fputs(msg, f);
    fputc('\n', f);
    fclose(f);
}

static reading_t sample_sensors(void)
{
    reading_t r;
    r.ts        = (long)time(NULL);
    r.temp_c10  = 180 + (int)(rng_next() % 200);
    r.hum_pct   = 30 + (int)(rng_next() % 50);
    r.press_hpa = 990 + (int)(rng_next() % 40);
    return r;
}

static void append_reading(const reading_t *r)
{
    FILE *f = fopen(READINGS_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%ld,%d,%d,%d\n", r->ts, r->temp_c10, r->hum_pct, r->press_hpa);
    fclose(f);
}

/* Read the readings file back, parse it, checksum it and compute stats. */
static uint32_t process_readings(stats_t *st)
{
    static unsigned char buf[16384];
    size_t len = 0;
    uint32_t crc = 0;
    double sum = 0.0, sumsq = 0.0;

    memset(st, 0, sizeof *st);

    FILE *f = fopen(READINGS_PATH, "r");
    if (!f)
        return 0;

    len = fread(buf, 1, sizeof buf - 1, f);
    buf[len] = '\0';
    fclose(f);

    crc = crc32_buf(buf, len);

    char *save = NULL;
    char *line = strtok_r((char *)buf, "\n", &save);
    while (line) {
        long ts;
        int t, h, p;
        if (sscanf(line, "%ld,%d,%d,%d", &ts, &t, &h, &p) == 4) {
            double v = t / 10.0;
            sum   += v;
            sumsq += v * v;
            st->count++;
        }
        line = strtok_r(NULL, "\n", &save);
    }

    if (st->count > 0) {
        st->mean = sum / st->count;
        double var = sumsq / st->count - st->mean * st->mean;
        st->stddev = var > 0.0 ? sqrt(var) : 0.0;
    }

    if (st->count >= READINGS_MAX_LINES)
        unlink(READINGS_PATH);

    return crc;
}

static void rotate_if_needed(uint32_t iter)
{
    struct stat sb;
    if (stat(LOG_PATH, &sb) == 0 && sb.st_size > LOG_MAX_BYTES)
        rename(LOG_PATH, LOG_ROTATED);
    if (iter % 20 == 0)
        unlink(LOG_ROTATED);
}

static void save_state(uint32_t iter, uint32_t crc)
{
    FILE *f = fopen(STATE_TMP, "w");
    if (!f)
        return;
    fprintf(f, "iter=%u\ncrc=%08x\n", iter, crc);
    fclose(f);
    rename(STATE_TMP, STATE_PATH);
}

static uint32_t load_state(void)
{
    uint32_t iter = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return 0;
    if (fscanf(f, "iter=%u", &iter) != 1)
        iter = 0;
    fclose(f);
    return iter;
}

static void set_io_timeout(int fd)
{
    struct timeval tv;
    tv.tv_sec  = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Non-blocking connect bounded by CONNECT_TIMEOUT_SEC. Returns 0 on success. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0)
        return -1;
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t el = sizeof err;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec  = CONNECT_TIMEOUT_SEC;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1 && getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && err == 0)
            rc = 0;
        else
            rc = -1;
    }

    fcntl(fd, F_SETFL, flags);
    return rc == 0 ? 0 : -1;
}

static int udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port   = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    set_io_timeout(fd);
    ssize_t n = sendto(fd, payload, strlen(payload), 0,
                       (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return n < 0 ? -1 : 0;
}

static int tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int rc;

    if (fd < 0)
        return -1;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port   = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    set_io_timeout(fd);
    rc = connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return rc;
}

/*
 * Simple HTTP/1.0 GET. The host may be an IP literal (no DNS) or a name
 * (resolved with getaddrinfo, which uses the system resolver).
 * Returns the HTTP status code, or -1 on failure.
 */
static int http_get(const char *host, const char *path, uint32_t *crc_out)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;
    int status = -1;
    char req[256];
    char resp[1024];
    size_t total = 0;

    memset(&hints, 0, sizeof hints);
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags    = AI_NUMERICSERV;

    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        if (connect_timeout(fd, ai->ai_addr, ai->ai_addrlen) == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0)
        return -1;

    set_io_timeout(fd);

    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                     path, host);
    if (n <= 0 || (size_t)n >= sizeof req) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    while (total < sizeof resp - 1) {
        ssize_t r = recv(fd, resp + total, sizeof resp - 1 - total, 0);
        if (r <= 0)
            break;
        total += (size_t)r;
    }
    resp[total] = '\0';
    close(fd);

    if (sscanf(resp, "HTTP/%*d.%*d %d", &status) != 1)
        status = -1;
    if (crc_out)
        *crc_out = crc32_buf((const unsigned char *)resp, total);

    return status;
}

static void network_round(uint32_t iter, uint32_t crc)
{
    static const char *ext_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
    static const char *int_udp[]   = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
    static const char *int_tcp[]   = { "172.50.0.1", "172.50.0.2" };
    char payload[192];
    char msg[256];
    uint32_t hcrc = 0;
    int slot = (int)(iter / NET_EVERY);

    snprintf(payload, sizeof payload,
             "{\"dev\":\"gw-01\",\"seq\":%u,\"crc\":\"%08x\"}", iter, crc);

    for (size_t i = 0; i < sizeof int_udp / sizeof int_udp[0]; i++) {
        int rc = udp_telemetry(int_udp[i], payload);
        snprintf(msg, sizeof msg, "net: udp %s:%d rc=%d",
                 int_udp[i], TELEMETRY_PORT, rc);
        append_log(msg);
    }

    for (size_t i = 0; i < sizeof int_tcp / sizeof int_tcp[0]; i++) {
        int rc = tcp_probe(int_tcp[i], PROBE_PORT);
        snprintf(msg, sizeof msg, "net: tcp %s:%d rc=%d",
                 int_tcp[i], PROBE_PORT, rc);
        append_log(msg);
    }

    int st = http_get("192.168.1.1", "/", &hcrc);
    snprintf(msg, sizeof msg, "net: http 192.168.1.1 status=%d crc=%08x", st, hcrc);
    append_log(msg);

    st = http_get("172.50.0.1", "/status", &hcrc);
    snprintf(msg, sizeof msg, "net: http 172.50.0.1 status=%d crc=%08x", st, hcrc);
    append_log(msg);

    /* One external host per round keeps each round's resolver time bounded. */
    const char *host = ext_hosts[slot % 3];
    st = http_get(host, "/", &hcrc);
    snprintf(msg, sizeof msg, "net: http %s status=%d crc=%08x", host, st, hcrc);
    append_log(msg);
}

int main(void)
{
    uint32_t iter;
    time_t start;

    crc_init();
    iter = load_state();
    rng_state ^= (uint32_t)time(NULL);
    start = time(NULL);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        reading_t r;
        stats_t st;
        char msg[256];
        uint32_t crc;

        iter++;

        r = sample_sensors();
        append_reading(&r);
        crc = process_readings(&st);

        snprintf(msg, sizeof msg,
                 "iter=%u ts=%ld temp=%.1f hum=%d press=%d n=%d mean=%.2f sd=%.2f crc=%08x",
                 iter, r.ts, r.temp_c10 / 10.0, r.hum_pct, r.press_hpa,
                 st.count, st.mean, st.stddev, crc);
        append_log(msg);

        rotate_if_needed(iter);

        if (iter % NET_EVERY == 0)
            network_round(iter, crc);

        save_state(iter, crc);
        sleep_ms(ITER_SLEEP_MS);
    }

    return 0;
}
