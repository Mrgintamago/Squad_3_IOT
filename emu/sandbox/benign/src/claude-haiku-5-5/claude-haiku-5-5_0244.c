/*
 * gw_poll.c - CoAP-style status poller for child devices (OpenWrt, musl libc).
 *
 * Polls child devices for status, sends periodic telemetry, reads sensor
 * values into a small rolling window, keeps logs and state under /tmp, and
 * checks reachability of a few hosts. Network and file errors are ignored
 * quietly so the gateway keeps running without connectivity. Runs for about
 * RUN_SECONDS and exits with status 0.
 */

#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdarg.h>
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

#define RUN_SECONDS      120
#define SEED             0xe9c5026fe51aULL
#define IO_TIMEOUT_MS   800
#define CONN_TIMEOUT_MS 1000
#define COAP_PORT       5683
#define TELEMETRY_PORT  5684
#define HTTP_READ_MAX   512
#define LOG_MAX_BYTES   4096
#define READINGS_EVERY  10
#define WINDOW          32
#define SCRATCH_PATH    "/tmp/gw_scratch.tmp"
#define LOG_PATH        "/tmp/gw_status.log"
#define LOG_OLD_PATH    "/tmp/gw_status.log.1"
#define READINGS_PATH   "/tmp/gw_readings.csv"
#define STATE_PATH      "/tmp/gw_state.txt"

static const char *child_devices[]  = { "172.50.0.1", "172.50.0.2" };
static const char *telemetry_sink[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *ext_hosts[]      = { "www.google.com", "www.bing.com", "example.com" };

static uint64_t rng_state;

static uint32_t rng_next(void) {
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

/* CRC-16/CCITT over a buffer. */
static uint16_t crc16(const unsigned char *data, size_t len) {
    uint16_t crc = 0xFFFF;
    size_t i;
    int b;

    for (i = 0; i < len; i++) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (b = 0; b < 8; b++) {
            if (crc & 0x8000)
                crc = (uint16_t)((crc << 1) ^ 0x1021);
            else
                crc = (uint16_t)(crc << 1);
        }
    }
    return crc;
}

/* Simple mixing loop used as CPU work per iteration. */
static uint32_t churn(uint32_t seed, unsigned rounds) {
    uint32_t h = seed;
    unsigned i;

    for (i = 0; i < rounds; i++) {
        h ^= h << 13;
        h ^= h >> 17;
        h ^= h << 5;
        h += i * 0x9E3779B9u;
    }
    return h;
}

/* Mean and variance of the rolling sensor window. */
static void window_stats(const double *w, size_t n, double *mean, double *var) {
    double sum = 0.0, acc = 0.0;
    size_t i;

    if (n == 0) {
        *mean = 0.0;
        *var = 0.0;
        return;
    }
    for (i = 0; i < n; i++)
        sum += w[i];
    *mean = sum / (double)n;
    for (i = 0; i < n; i++)
        acc += (w[i] - *mean) * (w[i] - *mean);
    *var = acc / (double)n;
}

static void timestamp(char *buf, size_t n) {
    time_t t = time(NULL);
    struct tm tm;

    gmtime_r(&t, &tm);
    strftime(buf, n, "%Y-%m-%dT%H:%M:%SZ", &tm);
}

static void append_text(const char *path, const char *text) {
    FILE *fp = fopen(path, "a");

    if (!fp)
        return;
    fputs(text, fp);
    fclose(fp);
}

static void logf_status(const char *fmt, ...) {
    char ts[32], msg[256], line[320];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);

    timestamp(ts, sizeof ts);
    snprintf(line, sizeof line, "%s %s\n", ts, msg);
    append_text(LOG_PATH, line);
}

static void rotate_log_if_needed(void) {
    struct stat st;

    if (stat(LOG_PATH, &st) != 0 || st.st_size < LOG_MAX_BYTES)
        return;
    remove(LOG_OLD_PATH);
    rename(LOG_PATH, LOG_OLD_PATH);
}

static long count_lines(const char *path) {
    FILE *fp = fopen(path, "r");
    char buf[256];
    long n = 0;

    if (!fp)
        return 0;
    while (fgets(buf, sizeof buf, fp))
        n++;
    fclose(fp);
    return n;
}

/* Write a scratch file, read it back, then delete it. Returns bytes read. */
static long scratch_roundtrip(const char *data) {
    FILE *fp = fopen(SCRATCH_PATH, "w");
    char buf[256];
    long n = 0;

    if (!fp)
        return -1;
    fputs(data, fp);
    fclose(fp);

    fp = fopen(SCRATCH_PATH, "r");
    if (fp) {
        while (fgets(buf, sizeof buf, fp))
            n += (long)strlen(buf);
        fclose(fp);
    }
    remove(SCRATCH_PATH);
    return n;
}

static void load_state(unsigned long *iter, uint16_t *msg_id) {
    FILE *fp = fopen(STATE_PATH, "r");
    unsigned int mid = 0;

    if (!fp)
        return;
    if (fscanf(fp, "%lu %u", iter, &mid) != 2) {
        *iter = 0;
        mid = 0;
    }
    *msg_id = (uint16_t)mid;
    fclose(fp);
}

static void save_state(unsigned long iter, uint16_t msg_id) {
    FILE *fp = fopen(STATE_PATH, "w");

    if (!fp)
        return;
    fprintf(fp, "%lu %u\n", iter, (unsigned int)msg_id);
    fclose(fp);
}

static int make_addr(const char *ip, int port, struct sockaddr_in *sa) {
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons((uint16_t)port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static void set_io_timeouts(int fd, int ms) {
    struct timeval tv;

    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Non-blocking TCP connect bounded by ms. Returns connected fd or -1. */
static int connect_timeout(const struct sockaddr *sa, socklen_t salen, int ms) {
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    int flags, err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, sa, salen) != 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0 ||
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) != 0 ||
            err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    set_io_timeouts(fd, IO_TIMEOUT_MS);
    return fd;
}

/* CoAP-like confirmable GET /status. Returns response code byte or -1. */
static int coap_status_poll(const char *ip, uint16_t msg_id) {
    unsigned char pkt[16], resp[64];
    struct sockaddr_in sa;
    size_t len = 0;
    int fd, n, code = -1;

    pkt[len++] = 0x42;                          /* ver 1, CON, token length 2 */
    pkt[len++] = 0x01;                          /* GET */
    pkt[len++] = (unsigned char)(msg_id >> 8);
    pkt[len++] = (unsigned char)(msg_id & 0xFF);
    pkt[len++] = 0xA5;                          /* token */
    pkt[len++] = 0x5A;
    pkt[len++] = 0xB6;                          /* Uri-Path option, length 6 */
    memcpy(pkt + len, "status", 6);
    len += 6;

    if (make_addr(ip, COAP_PORT, &sa) != 0)
        return -1;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    set_io_timeouts(fd, IO_TIMEOUT_MS);

    if (sendto(fd, pkt, len, 0, (struct sockaddr *)&sa, sizeof sa) >= 0) {
        n = (int)recv(fd, resp, sizeof resp, 0);
        if (n >= 4 && resp[2] == pkt[2] && resp[3] == pkt[3])
            code = resp[1];
    }
    close(fd);
    return code;
}

/* Fire-and-forget UDP telemetry datagram. */
static void send_telemetry(const char *ip, const char *payload) {
    struct sockaddr_in sa;
    int fd;

    if (make_addr(ip, TELEMETRY_PORT, &sa) != 0)
        return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    set_io_timeouts(fd, IO_TIMEOUT_MS);
    sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/* TCP connection attempt. Returns 0 if the port accepted the connection. */
static int tcp_probe(const char *ip, int port) {
    struct sockaddr_in sa;
    int fd;

    if (make_addr(ip, port, &sa) != 0)
        return -1;
    fd = connect_timeout((struct sockaddr *)&sa, sizeof sa, CONN_TIMEOUT_MS);
    if (fd < 0)
        return -1;
    close(fd);
    return 0;
}

/* Minimal HTTP/1.0 GET on port 80. Resolves host by name or dotted IPv4.
 * Returns the HTTP status code, or -1 on any failure. */
static int http_get(const char *host, const char *path) {
    struct addrinfo hints, *res = NULL, *ai;
    char req[256], buf[HTTP_READ_MAX];
    int status = -1, fd = -1;
    ssize_t n;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;

    for (ai = res; ai && fd < 0; ai = ai->ai_next)
        fd = connect_timeout(ai->ai_addr, ai->ai_addrlen, CONN_TIMEOUT_MS);
    freeaddrinfo(res);
    if (fd < 0)
        return -1;

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: gw-poll/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);

    if (send(fd, req, strlen(req), 0) >= 0) {
        n = recv(fd, buf, sizeof buf - 1, 0);
        if (n > 12) {
            buf[n] = '\0';
            if (strncmp(buf, "HTTP/", 5) == 0)
                status = atoi(buf + 9);
        }
    }
    close(fd);
    return status;
}

int main(void) {
    time_t start = time(NULL);
    unsigned long iter = 0;
    uint16_t msg_id = 0;
    double window[WINDOW];
    size_t wcount = 0, wpos = 0;

    rng_state = SEED ^ (uint64_t)start;
    load_state(&iter, &msg_id);

    while (time(NULL) - start < RUN_SECONDS) {
        time_t elapsed, remaining;
        unsigned int interval;
        double vals[2], mean, var;
        uint32_t digest;
        char ts_line[256], payload[256], scratch[128];
        size_t i;
        int c;

        iter++;
        rotate_log_if_needed();

        /* Sensor readings from the two child devices. */
        for (c = 0; c < 2; c++) {
            vals[c] = 20.0 + (double)(rng_next() % 1000) / 100.0;
            window[wpos] = vals[c];
            wpos = (wpos + 1) % WINDOW;
            if (wcount < WINDOW)
                wcount++;
        }
        window_stats(window, wcount, &mean, &var);

        /* CPU work: mixing digest and CRC over the summary payload. */
        digest = churn((uint32_t)iter, 150000u);
        snprintf(payload, sizeof payload,
                 "dev=gw;seq=%lu;mean=%.2f;var=%.4f;h=%08lx",
                 iter, mean, var, (unsigned long)digest);
        snprintf(ts_line, sizeof ts_line, "%s;crc=%04x\n", payload,
                 (unsigned int)crc16((const unsigned char *)payload, strlen(payload)));

        /* Telemetry to internal sinks. */
        for (i = 0; i < sizeof telemetry_sink / sizeof telemetry_sink[0]; i++)
            send_telemetry(telemetry_sink[i], ts_line);

        /* Append readings and periodically read back and rotate them. */
        {
            char csv[160];
            snprintf(csv, sizeof csv, "%lu,%.2f,%.2f,%.2f,%.4f\n",
                     iter, vals[0], vals[1], mean, var);
            append_text(READINGS_PATH, csv);
        }
        if (iter % READINGS_EVERY == 0) {
            long rows = count_lines(READINGS_PATH);
            logf_status("readings rows=%ld rotated", rows);
            remove(READINGS_PATH);
        }

        /* CoAP-style status polling of child devices. */
        for (c = 0; c < 2; c++) {
            int code = coap_status_poll(child_devices[c], msg_id++);
            if (code < 0)
                logf_status("coap %s no-response", child_devices[c]);
            else
                logf_status("coap %s code=%d.%02d", child_devices[c],
                            (code >> 5), (code & 0x1F));
        }

        /* TCP connection attempt and a simple HTTP request, internal side. */
        if (tcp_probe("192.168.1.1", 80) == 0)
            logf_status("tcp 192.168.1.1:80 open");
        else
            logf_status("tcp 192.168.1.1:80 unreachable");

        logf_status("http 172.50.0.1 status=%d", http_get("172.50.0.1", "/status"));

        /* External DNS lookup plus HTTP GET for each host. */
        for (i = 0; i < sizeof ext_hosts / sizeof ext_hosts[0]; i++) {
            int st = http_get(ext_hosts[i], "/");
            if (st < 0)
                logf_status("ext %s unreachable", ext_hosts[i]);
            else
                logf_status("ext %s status=%d", ext_hosts[i], st);
        }

        /* Scratch file write, read back, and delete. */
        snprintf(scratch, sizeof scratch, "iter=%lu window=%lu\n",
                 iter, (unsigned long)wcount);
        if (scratch_roundtrip(scratch) < 0)
            logf_status("scratch write failed");

        save_state(iter, msg_id);

        /* Sleep between iterations, never past the run budget. */
        elapsed = time(NULL) - start;
        remaining = (time_t)RUN_SECONDS - elapsed;
        if (remaining <= 0)
            break;
        interval = 5u + rng_next() % 4u;
        if ((time_t)interval > remaining)
            interval = (unsigned int)remaining;
        sleep(interval);
    }

    save_state(iter, msg_id);
    return 0;
}
