#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <math.h>
#include <time.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    5
#define IO_TIMEOUT_SEC    2
#define CONN_TIMEOUT_SEC  2
#define COAP_PORT         5683
#define HTTP_PORT         80
#define READINGS_PER_LOOP 32
#define LOG_PATH          "/tmp/cgw_telemetry.log"
#define LOG_ROTATED_PATH  "/tmp/cgw_telemetry.log.1"
#define STATE_PATH        "/tmp/cgw_state.txt"
#define LOG_ROTATE_BYTES  4096
#define ROTATED_CLEAN_EVERY 5
#define SEED_HI           0x2e073a3cULL
#define SEED_LO           0x7e3bULL

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

static uint64_t lcg_state = (SEED_HI << 16) ^ SEED_LO;

static uint32_t lcg_next(void)
{
    lcg_state = lcg_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(lcg_state >> 33);
}

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (k = 0; k < 8; k++) {
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
        }
    }
    return ~crc;
}

static void sleep_seconds(int secs)
{
    struct timespec ts;
    ts.tv_sec = secs;
    ts.tv_nsec = 0;
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {
        /* keep sleeping for the remainder */
    }
}

static void set_socket_timeouts(int fd, int secs)
{
    struct timeval tv;
    tv.tv_sec = secs;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

/* Connect with a bounded wait. Returns 0 on success, -1 otherwise. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags, err, rc;
    socklen_t errlen = sizeof(err);
    fd_set wfds;
    struct timeval tv;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags == -1 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) == -1) {
        return -1;
    }

    rc = connect(fd, sa, len);
    if (rc == -1 && errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1) {
            err = 0;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &errlen);
            rc = (err == 0) ? 0 : -1;
        } else {
            rc = -1;
        }
    } else if (rc == -1) {
        rc = -1;
    } else {
        rc = 0;
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

/* CoAP-like confirmable GET to /status on a child device. Fire and forget. */
static void coap_poll_child(const char *ip, uint16_t mid)
{
    unsigned char pkt[11];
    struct sockaddr_in sa;
    int fd;

    /* Header: ver=1, type=CON, TKL=0 | code GET | message id */
    pkt[0] = 0x40;
    pkt[1] = 0x01;
    pkt[2] = (unsigned char)(mid >> 8);
    pkt[3] = (unsigned char)(mid & 0xFF);
    /* Option: Uri-Path (delta 11, length 6) "status" */
    pkt[4] = 0xB6;
    memcpy(&pkt[5], "status", 6);

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd == -1) {
        return;
    }
    set_socket_timeouts(fd, IO_TIMEOUT_SEC);

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(COAP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        sendto(fd, pkt, sizeof(pkt), 0, (struct sockaddr *)&sa, sizeof(sa));
    }
    close(fd);
}

static void tcp_probe(const char *ip)
{
    struct sockaddr_in sa;
    int fd;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd == -1) {
        return;
    }

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(HTTP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        connect_timeout(fd, (struct sockaddr *)&sa, sizeof(sa), CONN_TIMEOUT_SEC);
    }
    close(fd);
}

/*
 * Minimal HTTP/1.0 GET. The host may be a dotted IPv4 literal or a name.
 * Returns the HTTP status code, or -1 on any failure.
 */
static int http_get(const char *host, const char *path)
{
    struct addrinfo hints, *res = NULL, *rp;
    char req[512];
    char buf[512];
    size_t total = 0;
    ssize_t n;
    int fd = -1, code = -1, rc;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL) {
        return -1;
    }

    for (rp = res; rp != NULL; rp = rp->ai_next) {
        fd = socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
        if (fd == -1) {
            continue;
        }
        if (connect_timeout(fd, rp->ai_addr, rp->ai_addrlen, CONN_TIMEOUT_SEC) == 0) {
            break;
        }
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);

    if (fd == -1) {
        return -1;
    }

    set_socket_timeouts(fd, IO_TIMEOUT_SEC);

    snprintf(req, sizeof(req),
             "GET %s HTTP/1.0\r\n"
             "Host: %s\r\n"
             "User-Agent: cgw-poller/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);

    if (send(fd, req, strlen(req), 0) != (ssize_t)strlen(req)) {
        close(fd);
        return -1;
    }

    while (total < sizeof(buf) - 1) {
        n = recv(fd, buf + total, sizeof(buf) - 1 - total, 0);
        if (n <= 0) {
            break;
        }
        total += (size_t)n;
    }
    buf[total] = '\0';
    close(fd);

    if (strncmp(buf, "HTTP/", 5) == 0) {
        sscanf(buf, "HTTP/%*d.%*d %d", &code);
    }
    return code;
}

/* Simulated child-device readings, summarised with simple statistics. */
static void compute_stats(const double *vals, size_t n, double *mean, double *sd)
{
    double sum = 0.0, sq = 0.0;
    size_t i;

    for (i = 0; i < n; i++) {
        sum += vals[i];
    }
    *mean = sum / (double)n;

    for (i = 0; i < n; i++) {
        double d = vals[i] - *mean;
        sq += d * d;
    }
    *sd = sqrt(sq / (double)n);
}

static long file_size(const char *path)
{
    struct stat st;
    if (stat(path, &st) == -1) {
        return -1;
    }
    return (long)st.st_size;
}

static int append_line(const char *path, const char *line)
{
    FILE *fp = fopen(path, "a");
    if (fp == NULL) {
        return -1;
    }
    fputs(line, fp);
    fclose(fp);
    return 0;
}

/* Write the state file, read it back, and verify its checksum. */
static int write_and_verify_state(unsigned long iter, double mean, double sd, uint32_t *out_crc)
{
    char body[256];
    char back[256];
    size_t len, rd;
    uint32_t crc;
    FILE *fp;

    len = (size_t)snprintf(body, sizeof(body),
                           "iter=%lu\nmean=%.4f\nstddev=%.4f\n", iter, mean, sd);

    fp = fopen(STATE_PATH, "w");
    if (fp == NULL) {
        return -1;
    }
    fwrite(body, 1, len, fp);
    fclose(fp);

    fp = fopen(STATE_PATH, "r");
    if (fp == NULL) {
        return -1;
    }
    rd = fread(back, 1, sizeof(back) - 1, fp);
    fclose(fp);
    back[rd] = '\0';

    crc = crc32_buf((const unsigned char *)back, rd);
    if (out_crc != NULL) {
        *out_crc = crc;
    }
    return (rd == len && memcmp(body, back, len) == 0) ? 0 : -1;
}

/* Rotate the telemetry log when it grows too large; prune old rotations. */
static void rotate_logs(unsigned long iter)
{
    long sz = file_size(LOG_PATH);

    if (sz >= LOG_ROTATE_BYTES) {
        rename(LOG_PATH, LOG_ROTATED_PATH);
    }
    if (iter % ROTATED_CLEAN_EVERY == 0) {
        unlink(LOG_ROTATED_PATH);
    }
}

static void cpu_work(double *vals, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) {
        vals[i] = 20.0 + (double)(lcg_next() % 10000) / 500.0;
    }
}

int main(void)
{
    time_t start = time(NULL);
    unsigned long iter = 0;
    double readings[READINGS_PER_LOOP];
    double mean = 0.0, sd = 0.0;
    char line[320];
    uint32_t crc = 0;
    size_t i;

    while (1) {
        double elapsed = difftime(time(NULL), start);
        int remaining;
        int sleep_for;
        int code;
        uint16_t mid;

        if (elapsed >= RUN_SECONDS) {
            break;
        }
        iter++;
        mid = (uint16_t)(lcg_next() & 0xFFFF);

        /* 1. CoAP-like status polling of child devices (UDP) */
        for (i = 0; i < N_INTERNAL; i++) {
            coap_poll_child(internal_hosts[i], (uint16_t)(mid + i));
        }

        /* 2. TCP connection attempts to internal addresses */
        for (i = 0; i < N_INTERNAL; i++) {
            tcp_probe(internal_hosts[i]);
        }

        /* 3. Simple HTTP status request to the gateway's upstream */
        http_get("192.168.1.1", "/status");

        /* 4. DNS lookup + HTTP GET to external hosts; failures are silent */
        for (i = 0; i < N_EXTERNAL; i++) {
            code = http_get(external_hosts[i], "/");
            (void)code;
        }

        /* 5. Local sensor-style processing and statistics */
        cpu_work(readings, READINGS_PER_LOOP);
        compute_stats(readings, READINGS_PER_LOOP, &mean, &sd);

        /* 6. File activity: rotate, append, state file with readback */
        rotate_logs(iter);
        snprintf(line, sizeof(line),
                 "iter=%lu t=%ld mean=%.4f sd=%.4f mid=%u\n",
                 iter, (long)time(NULL), mean, sd, (unsigned)mid);
        append_line(LOG_PATH, line);
        write_and_verify_state(iter, mean, sd, &crc);

        /* Checksum of the telemetry line, for the log record */
        {
            char tail[64];
            snprintf(tail, sizeof(tail), "crc=%08lx\n", (unsigned long)crc);
            append_line(LOG_PATH, tail);
        }

        /* 7. Sleep between iterations, but never past the run budget */
        elapsed = difftime(time(NULL), start);
        remaining = RUN_SECONDS - (int)elapsed;
        if (remaining <= 0) {
            break;
        }
        sleep_for = (remaining < LOOP_SLEEP_SEC) ? remaining : LOOP_SLEEP_SEC;
        sleep_seconds(sleep_for);
    }

    return 0;
}
