/*
 * cgw_poll.c - CoAP-style gateway that polls child device status,
 * sends UDP telemetry, checks HTTP reachability and keeps simple
 * readings/state files under /tmp.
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
#define LOOP_SLEEP_SEC     5
#define COAP_PORT          5683
#define TELEMETRY_PORT     8888
#define HTTP_PORT          80
#define CONNECT_TIMEOUT_MS 1500
#define IO_TIMEOUT_SEC     2
#define LOG_PATH           "/tmp/cgw_readings.log"
#define LOG_ROTATED_PATH   "/tmp/cgw_readings.log.1"
#define STATE_PATH         "/tmp/cgw_state.dat"
#define STATE_TMP_PATH     "/tmp/cgw_state.tmp"
#define LOG_ROTATE_BYTES   4096L
#define SAMPLES_PER_CYCLE  64
#define SEED_HEX           "90111931eb93"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL ((int)(sizeof internal_hosts / sizeof internal_hosts[0]))
#define N_EXTERNAL ((int)(sizeof external_hosts / sizeof external_hosts[0]))

static uint32_t crc_table[256];
static uint32_t rng_state;

/* ---------- CPU helpers ---------- */

static void crc_init(void)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        crc_table[i] = c;
    }
}

static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++)
        crc = crc_table[(crc ^ buf[i]) & 0xFFu] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

static uint32_t rng_next(void)
{
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state;
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 8) / 16777216.0;
}

typedef struct {
    double mean;
    double variance;
    double min;
    double max;
} stats_t;

static void compute_stats(const double *v, int n, stats_t *out)
{
    double sum = 0.0, sq = 0.0;
    out->min = v[0];
    out->max = v[0];
    for (int i = 0; i < n; i++) {
        sum += v[i];
        sq += v[i] * v[i];
        if (v[i] < out->min) out->min = v[i];
        if (v[i] > out->max) out->max = v[i];
    }
    out->mean = sum / n;
    out->variance = sq / n - out->mean * out->mean;
}

/* ---------- Network helpers ---------- */

static void set_io_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Connect with a bounded wait. Returns 0 on success, -1 on failure. */
static int connect_bounded(int fd, const struct sockaddr *sa, socklen_t len)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int result = -1;

    if (flags < 0) return -1;
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) return -1;

    if (connect(fd, sa, len) == 0) {
        result = 0;
    } else if (errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = CONNECT_TIMEOUT_MS / 1000;
        tv.tv_usec = (CONNECT_TIMEOUT_MS % 1000) * 1000;

        if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0) {
            int err = 0;
            socklen_t elen = sizeof err;
            if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) == 0 && err == 0)
                result = 0;
        }
    }

    fcntl(fd, F_SETFL, flags); /* restore blocking mode */
    return result;
}

static int make_inet_addr(const char *ip, int port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons((uint16_t)port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

/* Build a minimal CoAP GET request (CON, 2-byte token, Uri-Path option). */
static size_t build_coap_get(unsigned char *out, uint16_t msg_id, const char *path)
{
    size_t n = 0;
    size_t plen = strlen(path);

    out[n++] = 0x42;                 /* ver=1, type=CON, TKL=2 */
    out[n++] = 0x01;                 /* code: GET */
    out[n++] = (unsigned char)(msg_id >> 8);
    out[n++] = (unsigned char)(msg_id & 0xFF);
    out[n++] = 0xAB;                 /* token */
    out[n++] = 0xCD;
    out[n++] = (unsigned char)((11 << 4) | plen); /* option 11 (Uri-Path) */
    memcpy(out + n, path, plen);
    n += plen;
    return n;
}

/* Poll one child device over CoAP-like UDP. Returns 0 if a reply arrived. */
static int coap_poll_child(const char *ip, uint16_t msg_id, int *code_out)
{
    unsigned char pkt[32];
    unsigned char resp[64];
    struct sockaddr_in sa;
    size_t len;
    ssize_t r;
    int fd;

    if (make_inet_addr(ip, COAP_PORT, &sa) != 0) return -1;

    len = build_coap_get(pkt, msg_id, "status");
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    set_io_timeouts(fd);

    if (sendto(fd, pkt, len, 0, (struct sockaddr *)&sa, sizeof sa) < 0) {
        close(fd);
        return -1;
    }

    r = recvfrom(fd, resp, sizeof resp, 0, NULL, NULL);
    close(fd);

    if (r < 4 || (resp[0] >> 6) != 1) return -1;
    *code_out = resp[1];
    return 0;
}

static void send_telemetry(const char *ip, const char *payload, size_t len)
{
    struct sockaddr_in sa;
    int fd;

    if (make_inet_addr(ip, TELEMETRY_PORT, &sa) != 0) return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;
    set_io_timeouts(fd);
    sendto(fd, payload, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/* Open a TCP connection, send a simple HTTP GET and read the reply. */
static int http_get(const struct sockaddr *sa, socklen_t len, const char *host,
                    const char *path, unsigned char *resp, size_t cap, size_t *got)
{
    char req[256];
    size_t total = 0;
    int fd;
    int n;

    *got = 0;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    set_io_timeouts(fd);

    if (connect_bounded(fd, sa, len) != 0) {
        close(fd);
        return -1;
    }

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: cgw-poll/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n <= 0 || (size_t)n >= sizeof req) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    while (total < cap) {
        ssize_t r = recv(fd, resp + total, cap - total, 0);
        if (r <= 0) break;
        total += (size_t)r;
    }

    close(fd);
    *got = total;
    return total > 0 ? 0 : -1;
}

/* ---------- Disk helpers ---------- */

static void append_log(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f) return;
    fputs(line, f);
    fclose(f);
}

static void rotate_log(int cycle)
{
    struct stat st;

    if (cycle % 5 == 0)
        remove(LOG_ROTATED_PATH);

    if (stat(LOG_PATH, &st) == 0 && (long)st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_ROTATED_PATH);
}

/* Write the state file via a temp file, then read it back and verify it. */
static int write_state(int cycle, const char *summary, uint32_t *crc_out)
{
    char buf[512];
    unsigned char back[512];
    size_t got;
    FILE *f;
    int n;

    n = snprintf(buf, sizeof buf, "cycle=%d\n%s", cycle, summary);
    if (n <= 0 || (size_t)n >= sizeof buf) return -1;

    f = fopen(STATE_TMP_PATH, "w");
    if (!f) return -1;
    fwrite(buf, 1, (size_t)n, f);
    fclose(f);

    if (rename(STATE_TMP_PATH, STATE_PATH) != 0) return -1;

    f = fopen(STATE_PATH, "r");
    if (!f) return -1;
    got = fread(back, 1, sizeof back, f);
    fclose(f);

    if (got != (size_t)n || memcmp(back, buf, got) != 0) return -1;

    *crc_out = crc32_buf(back, got);
    return 0;
}

/* ---------- Main ---------- */

int main(void)
{
    static unsigned char resp[512];
    double samples[SAMPLES_PER_CYCLE];
    char summary[384];
    char telem[160];
    char line[256];
    time_t start;
    int cycle = 0;

    signal(SIGPIPE, SIG_IGN);
    crc_init();
    rng_state = (uint32_t)strtoull(SEED_HEX, NULL, 16);
    start = time(NULL);

    for (;;) {
        int child_resp = 0;
        int http_ok = 0;
        int ext_ok = 0;
        uint32_t resp_crc = 0;
        uint32_t state_crc = 0;
        stats_t st;
        size_t got;
        long elapsed;
        long remaining;
        int n;
        int i;

        cycle++;

        /* 1. Poll child devices over CoAP-like UDP. */
        for (i = 0; i < N_INTERNAL; i++) {
            int code = -1;
            uint16_t mid = (uint16_t)(cycle * 16 + i);
            if (coap_poll_child(internal_hosts[i], mid, &code) == 0)
                child_resp++;
        }

        /* 2. UDP telemetry to the internal gateway addresses. */
        n = snprintf(telem, sizeof telem, "gw=cgw01 seq=%d uptime=%ld\n",
                     cycle, (long)difftime(time(NULL), start));
        if (n > 0 && (size_t)n < sizeof telem) {
            for (i = 0; i < N_INTERNAL; i++)
                send_telemetry(internal_hosts[i], telem, (size_t)n);
        }

        /* 3. TCP connection attempts and simple HTTP status requests (internal). */
        for (i = 0; i < N_INTERNAL; i++) {
            struct sockaddr_in sa;
            if (make_inet_addr(internal_hosts[i], HTTP_PORT, &sa) != 0) continue;
            if (http_get((struct sockaddr *)&sa, sizeof sa, internal_hosts[i],
                         "/status", resp, sizeof resp, &got) == 0) {
                http_ok++;
                resp_crc ^= crc32_buf(resp, got);
            }
        }

        /* 4. DNS lookup then HTTP GET for external hosts. */
        for (i = 0; i < N_EXTERNAL; i++) {
            struct addrinfo hints;
            struct addrinfo *res = NULL;

            memset(&hints, 0, sizeof hints);
            hints.ai_family = AF_INET;
            hints.ai_socktype = SOCK_STREAM;

            if (getaddrinfo(external_hosts[i], "80", &hints, &res) != 0 || res == NULL)
                continue;

            if (http_get(res->ai_addr, res->ai_addrlen, external_hosts[i], "/",
                         resp, sizeof resp, &got) == 0) {
                ext_ok++;
                resp_crc ^= crc32_buf(resp, got);
            }

            freeaddrinfo(res);
        }

        /* 5. CPU work: sample readings, compute statistics and checksums. */
        for (i = 0; i < SAMPLES_PER_CYCLE; i++)
            samples[i] = 20.0 + 5.0 * rng_unit();

        compute_stats(samples, SAMPLES_PER_CYCLE, &st);

        /* 6. Disk activity: append readings, rotate, write and verify state. */
        n = snprintf(line, sizeof line,
                     "%ld cycle=%d mean=%.4f var=%.4f min=%.4f max=%.4f crc=%08lx\n",
                     (long)time(NULL), cycle, st.mean, st.variance, st.min, st.max,
                     (unsigned long)crc32_buf((const unsigned char *)samples,
                                              sizeof samples));
        if (n > 0 && (size_t)n < sizeof line)
            append_log(line);

        rotate_log(cycle);

        snprintf(summary, sizeof summary,
                 "children=%d/%d\nhttp=%d\next=%d\nresp_crc=%08lx\n",
                 child_resp, N_INTERNAL, http_ok, ext_ok, (unsigned long)resp_crc);
        write_state(cycle, summary, &state_crc);

        /* 7. Sleep until the 120 s budget is used up. */
        elapsed = (long)difftime(time(NULL), start);
        remaining = RUN_SECONDS - elapsed;
        if (remaining <= 0)
            break;

        sleep(remaining < LOOP_SLEEP_SEC ? (unsigned)remaining : LOOP_SLEEP_SEC);
    }

    return 0;
}
