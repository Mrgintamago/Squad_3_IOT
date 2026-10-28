/*
 * coap_gateway_poll.c
 *
 * CoAP-style gateway for an OpenWrt device. Polls the status of child
 * devices over UDP, sends telemetry, checks TCP and HTTP reachability,
 * keeps readings in /tmp logs and checks external reachability.
 * Runs for about RUN_SECONDS and exits with status 0.
 */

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

#define RUN_SECONDS          120
#define COAP_PORT            5683
#define TCP_MGMT_PORT        8080
#define HTTP_PORT            80
#define IO_TIMEOUT_SEC       2
#define CONNECT_TIMEOUT_SEC  2
#define SAMPLE_COUNT         32
#define LINE_MAX_LEN         256
#define LOG_ROTATE_BYTES     4096
#define STATE_FILE           "/tmp/gw_state.dat"
#define LOG_FILE             "/tmp/gw_readings.log"
#define LOG_ROTATED_FILE     "/tmp/gw_readings.log.1"
#define SEED_HEX             "dda44270c7ca"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

static uint64_t rng_state = 1;

static uint32_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state >> 11);
}

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (k = 0; k < 8; k++) {
            if (crc & 1u)
                crc = (crc >> 1) ^ 0xEDB88320u;
            else
                crc >>= 1;
        }
    }
    return ~crc;
}

static long elapsed_since(time_t start)
{
    return (long)(time(NULL) - start);
}

/* ---------- disk: state file and readings log ---------- */

struct gw_state {
    unsigned long iterations;
    unsigned long failures;
};

static void load_state(struct gw_state *st)
{
    FILE *f = fopen(STATE_FILE, "r");

    st->iterations = 0;
    st->failures = 0;
    if (!f)
        return;
    if (fscanf(f, "iterations=%lu failures=%lu", &st->iterations, &st->failures) != 2) {
        st->iterations = 0;
        st->failures = 0;
    }
    fclose(f);
}

static void save_state(const struct gw_state *st)
{
    FILE *f = fopen(STATE_FILE, "w");

    if (!f)
        return;
    fprintf(f, "iterations=%lu failures=%lu\n", st->iterations, st->failures);
    fclose(f);
}

static void append_log(const char *line)
{
    FILE *f = fopen(LOG_FILE, "a");

    if (!f)
        return;
    fputs(line, f);
    fputc('\n', f);
    fclose(f);
}

static long file_size(const char *path)
{
    struct stat sb;

    if (stat(path, &sb) != 0)
        return 0;
    return (long)sb.st_size;
}

static void rotate_log_if_needed(void)
{
    if (file_size(LOG_FILE) >= LOG_ROTATE_BYTES)
        rename(LOG_FILE, LOG_ROTATED_FILE);
}

/* Reads the log back: counts lines and the mean temperature (milli-C) of parsed entries */
static void readback_log(unsigned long *lines, double *mean_mc)
{
    FILE *f = fopen(LOG_FILE, "r");
    char line[LINE_MAX_LEN];
    char dev[16];
    int state, whole, frac;
    double sum = 0.0;
    unsigned long n = 0, cnt = 0;

    *lines = 0;
    *mean_mc = 0.0;
    if (!f)
        return;
    while (fgets(line, sizeof line, f)) {
        n++;
        if (sscanf(line, "%15s state=%d temp=%d.%d", dev, &state, &whole, &frac) == 4) {
            sum += whole * 1000.0 + frac;
            cnt++;
        }
    }
    fclose(f);
    *lines = n;
    if (cnt)
        *mean_mc = sum / (double)cnt;
}

static void make_status_line(char *out, size_t cap, unsigned idx, int state,
                             int32_t temp_mc, uint32_t crc)
{
    snprintf(out, cap, "dev%u state=%d temp=%d.%03d crc=%08lx",
             idx, state, (int)(temp_mc / 1000), (int)(temp_mc % 1000),
             (unsigned long)crc);
}

/* ---------- network helpers (all bounded by short timeouts) ---------- */

static void set_socket_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int ipv4_sockaddr(const char *ip, int port, struct sockaddr_in *sin)
{
    memset(sin, 0, sizeof *sin);
    sin->sin_family = AF_INET;
    sin->sin_port = htons((uint16_t)port);
    return inet_pton(AF_INET, ip, &sin->sin_addr) == 1 ? 0 : -1;
}

/* Non-blocking connect with a bounded wait; returns a blocking socket or -1 */
static int tcp_connect(const struct sockaddr *sa, socklen_t salen)
{
    int fd, flags, rc, err;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, salen);
    if (rc != 0 && errno != EINPROGRESS)
        goto fail;

    if (rc != 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = CONNECT_TIMEOUT_SEC;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0)
            goto fail;
        err = 0;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) != 0 || err != 0)
            goto fail;
    }

    fcntl(fd, F_SETFL, flags);
    set_socket_timeouts(fd);
    return fd;

fail:
    close(fd);
    return -1;
}

/* Minimal confirmable CoAP GET /status over UDP */
static int coap_poll_device(const char *ip, uint16_t msg_id)
{
    unsigned char pkt[32];
    unsigned char reply[128];
    const char *path = "status";
    size_t n = 0, plen = strlen(path);
    struct sockaddr_in sin;
    ssize_t got;
    int fd;

    if (ipv4_sockaddr(ip, COAP_PORT, &sin) != 0)
        return -1;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    set_socket_timeouts(fd);

    pkt[n++] = 0x40;                              /* ver=1, CON, TKL=0 */
    pkt[n++] = 0x01;                              /* code GET */
    pkt[n++] = (unsigned char)(msg_id >> 8);
    pkt[n++] = (unsigned char)(msg_id & 0xFF);
    pkt[n++] = (unsigned char)(0xB0 | plen);      /* Uri-Path option */
    memcpy(&pkt[n], path, plen);
    n += plen;

    if (sendto(fd, pkt, n, 0, (struct sockaddr *)&sin, sizeof sin) < 0) {
        close(fd);
        return -1;
    }
    got = recvfrom(fd, reply, sizeof reply, 0, NULL, NULL);
    close(fd);
    return got > 0 ? 0 : -1;
}

/* Non-confirmable CoAP POST carrying a small telemetry payload */
static int udp_telemetry(const char *ip, uint16_t msg_id, const char *payload)
{
    unsigned char pkt[LINE_MAX_LEN];
    size_t len = strlen(payload);
    struct sockaddr_in sin;
    int fd, rc;

    if (len > sizeof pkt - 5)
        return -1;
    if (ipv4_sockaddr(ip, COAP_PORT, &sin) != 0)
        return -1;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    set_socket_timeouts(fd);

    pkt[0] = 0x50;                                /* ver=1, NON, TKL=0 */
    pkt[1] = 0x02;                                /* code POST */
    pkt[2] = (unsigned char)(msg_id >> 8);
    pkt[3] = (unsigned char)(msg_id & 0xFF);
    pkt[4] = 0xFF;                                /* payload marker */
    memcpy(&pkt[5], payload, len);

    rc = sendto(fd, pkt, len + 5, 0, (struct sockaddr *)&sin, sizeof sin) < 0 ? -1 : 0;
    close(fd);
    return rc;
}

static int tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sin;
    int fd;

    if (ipv4_sockaddr(ip, port, &sin) != 0)
        return -1;
    fd = tcp_connect((struct sockaddr *)&sin, sizeof sin);
    if (fd < 0)
        return -1;
    close(fd);
    return 0;
}

/* Simple HTTP/1.1 GET; reads at most a small response and parses the status code */
static int http_get(const struct sockaddr *sa, socklen_t salen, const char *host,
                    const char *path, int *status_code)
{
    char req[LINE_MAX_LEN];
    char resp[512];
    size_t total = 0;
    ssize_t n;
    int nw, fd, code = 0;

    fd = tcp_connect(sa, salen);
    if (fd < 0)
        return -1;

    nw = snprintf(req, sizeof req,
                  "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: coap-gw/1.0\r\n"
                  "Connection: close\r\n\r\n", path, host);
    if (nw <= 0 || (size_t)nw >= sizeof req || send(fd, req, (size_t)nw, 0) != nw) {
        close(fd);
        return -1;
    }

    while (total < sizeof resp - 1) {
        n = recv(fd, resp + total, sizeof resp - 1 - total, 0);
        if (n <= 0)
            break;
        total += (size_t)n;
    }
    resp[total] = '\0';
    close(fd);

    if (total > 0 && sscanf(resp, "HTTP/%*d.%*d %d", &code) == 1) {
        if (status_code)
            *status_code = code;
        return 0;
    }
    return -1;
}

static int external_fetch(const char *host, int *status_code)
{
    struct addrinfo hints, *res = NULL, *ai;
    int rc, result = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0)
        return -1;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        if (http_get(ai->ai_addr, ai->ai_addrlen, host, "/", status_code) == 0) {
            result = 0;
            break;
        }
    }
    freeaddrinfo(res);
    return result;
}

/* ---------- one gateway polling cycle ---------- */

static void run_iteration(struct gw_state *st)
{
    int32_t temps[SAMPLE_COUNT];
    unsigned char raw[SAMPLE_COUNT * 4];
    int64_t sum = 0;
    double mean, var = 0.0, log_mean = 0.0;
    unsigned long lines = 0;
    uint32_t crc, v;
    char line[LINE_MAX_LEN];
    struct sockaddr_in sin;
    unsigned i, j;
    int code = 0;

    /* sample readings, pack them, checksum and compute statistics */
    for (i = 0; i < SAMPLE_COUNT; i++) {
        temps[i] = 20000 + (int32_t)(rng_next() % 5000);   /* 20.000 .. 24.999 C */
        sum += temps[i];
        v = (uint32_t)temps[i];
        raw[4 * i + 0] = (unsigned char)(v >> 24);
        raw[4 * i + 1] = (unsigned char)(v >> 16);
        raw[4 * i + 2] = (unsigned char)(v >> 8);
        raw[4 * i + 3] = (unsigned char)v;
    }
    mean = (double)sum / SAMPLE_COUNT;
    for (i = 0; i < SAMPLE_COUNT; i++) {
        double d = temps[i] - mean;
        var += d * d;
    }
    var /= SAMPLE_COUNT;
    crc = crc32_buf(raw, sizeof raw);

    snprintf(line, sizeof line, "iter=%lu mean=%.1f var=%.2f crc=%08lx",
             st->iterations + 1, mean, var, (unsigned long)crc);
    append_log(line);

    /* poll child devices: CoAP status, telemetry, TCP probe and HTTP GET */
    for (i = 0; i < N_INTERNAL; i++) {
        char status[LINE_MAX_LEN];
        uint16_t mid = (uint16_t)rng_next();
        int state = (int)(rng_next() % 3);

        make_status_line(status, sizeof status, i, state, temps[i], crc);
        append_log(status);

        if (coap_poll_device(internal_hosts[i], mid) != 0)
            st->failures++;
        if (udp_telemetry(internal_hosts[i], mid, status) != 0)
            st->failures++;
        if (tcp_probe(internal_hosts[i], TCP_MGMT_PORT) != 0)
            st->failures++;
        if (ipv4_sockaddr(internal_hosts[i], HTTP_PORT, &sin) != 0 ||
            http_get((struct sockaddr *)&sin, sizeof sin, internal_hosts[i],
                     "/status", &code) != 0)
            st->failures++;
    }

    /* rotate and read back the log to compute statistics over stored readings */
    rotate_log_if_needed();
    if (rng_next() % 4 == 0)
        remove(LOG_ROTATED_FILE);
    readback_log(&lines, &log_mean);
    snprintf(line, sizeof line, "readback lines=%lu mean_mc=%.1f", lines, log_mean);
    append_log(line);

    /* check external reachability */
    for (j = 0; j < N_EXTERNAL; j++) {
        code = 0;
        if (external_fetch(external_hosts[j], &code) != 0) {
            st->failures++;
        } else {
            snprintf(line, sizeof line, "fetch host=%s code=%d", external_hosts[j], code);
            append_log(line);
        }
    }

    st->iterations++;
    save_state(st);
}

int main(void)
{
    struct gw_state st;
    time_t start;

    rng_state = strtoull(SEED_HEX, NULL, 16);
    if (rng_state == 0)
        rng_state = 1;

    load_state(&st);
    start = time(NULL);

    while (elapsed_since(start) < RUN_SECONDS) {
        unsigned sleep_for;
        long remaining;

        run_iteration(&st);

        remaining = RUN_SECONDS - elapsed_since(start);
        if (remaining <= 0)
            break;

        sleep_for = 5 + rng_next() % 6;               /* 5..10 s between cycles */
        if ((long)sleep_for > remaining)
            sleep_for = (unsigned)remaining;
        sleep(sleep_for);
    }

    return 0;
}
