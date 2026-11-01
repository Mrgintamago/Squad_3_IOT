#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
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

#define RUN_SECONDS       120
#define ITER_SLEEP_SEC    5
#define IO_TIMEOUT_SEC    2
#define COAP_PORT         5683
#define READ_BUF          512
#define LOG_ROTATE_BYTES  4096
#define LOG_PATH          "/tmp/cgw_readings.log"
#define LOG_ROTATED_PATH  "/tmp/cgw_readings.log.1"
#define STATE_PATH        "/tmp/cgw_state.dat"

static const char *child_devices[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *cloud_hosts[]   = { "www.google.com", "www.bing.com", "example.com" };
#define N_CHILDREN (sizeof child_devices / sizeof child_devices[0])
#define N_CLOUD    (sizeof cloud_hosts / sizeof cloud_hosts[0])

struct cgw_state {
    unsigned long iterations;
    unsigned long polls_ok, polls_fail;
    unsigned long tcp_ok, tcp_fail;
    unsigned long dns_ok, dns_fail;
    unsigned long http_ok, http_fail;
    uint32_t seed;
    uint16_t last_crc;
};

/* ---------- helpers ---------- */

static uint32_t next_rand(struct cgw_state *st) {
    st->seed = st->seed * 1103515245u + 12345u;
    return (st->seed >> 16) & 0x7fffu;
}

static uint16_t crc16_update(uint16_t crc, const unsigned char *data, size_t len) {
    size_t i;
    int bit;
    for (i = 0; i < len; i++) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (bit = 0; bit < 8; bit++)
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1);
    }
    return crc;
}

static int set_nonblocking(int fd, int enable) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) return -1;
    flags = enable ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK);
    return fcntl(fd, F_SETFL, flags);
}

static int wait_fd(int fd, int for_write, int seconds) {
    fd_set set;
    struct timeval tv;
    FD_ZERO(&set);
    FD_SET(fd, &set);
    tv.tv_sec = seconds;
    tv.tv_usec = 0;
    return for_write ? select(fd + 1, NULL, &set, NULL, &tv)
                     : select(fd + 1, &set, NULL, NULL, &tv);
}

static void set_io_timeout(int fd, int seconds) {
    struct timeval tv;
    tv.tv_sec = seconds;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static struct addrinfo *resolve_host(const char *host, const char *port, int socktype) {
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = socktype;
    if (getaddrinfo(host, port, &hints, &res) != 0) return NULL;
    return res;
}

/* Non-blocking connect with a bounded wait. Returns a connected fd or -1. */
static int connect_with_timeout(const struct addrinfo *ai, int seconds) {
    int err = 0;
    socklen_t len = sizeof err;
    int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (fd < 0) return -1;
    if (set_nonblocking(fd, 1) < 0) goto fail;
    if (connect(fd, ai->ai_addr, ai->ai_addrlen) < 0 && errno != EINPROGRESS) goto fail;
    if (wait_fd(fd, 1, seconds) <= 0) goto fail;
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0 || err != 0) goto fail;
    set_nonblocking(fd, 0);
    set_io_timeout(fd, seconds);
    return fd;
fail:
    close(fd);
    return -1;
}

/* ---------- CoAP-like messages over UDP ---------- */

/* Minimal CoAP header + one Uri-Path option + optional payload. */
static size_t build_coap(unsigned char *out, unsigned char code, uint16_t msgid,
                         const char *path, const char *payload, size_t plen) {
    size_t i = 0;
    size_t path_len = strlen(path);

    out[i++] = 0x40;                                  /* version 1, CON, no token */
    out[i++] = code;
    out[i++] = (unsigned char)(msgid >> 8);
    out[i++] = (unsigned char)(msgid & 0xFF);
    out[i++] = (unsigned char)((11 << 4) | path_len); /* Uri-Path option, short length */
    memcpy(out + i, path, path_len);
    i += path_len;
    if (payload && plen > 0) {
        out[i++] = 0xFF;                              /* payload marker */
        memcpy(out + i, payload, plen);
        i += plen;
    }
    return i;
}

static long coap_exchange(const char *ip, const unsigned char *req, size_t req_len,
                          unsigned char *reply, size_t reply_cap) {
    struct sockaddr_in dst;
    long n = -1;
    int fd;

    memset(&dst, 0, sizeof dst);
    dst.sin_family = AF_INET;
    dst.sin_port = htons(COAP_PORT);
    if (inet_pton(AF_INET, ip, &dst.sin_addr) != 1) return -1;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    set_io_timeout(fd, IO_TIMEOUT_SEC);

    if (sendto(fd, req, req_len, 0, (struct sockaddr *)&dst, sizeof dst) == (ssize_t)req_len &&
        wait_fd(fd, 0, IO_TIMEOUT_SEC) > 0) {
        n = (long)recv(fd, reply, reply_cap, 0);
    }
    close(fd);
    return n;
}

/* ---------- TCP / HTTP ---------- */

static void tcp_probe(struct cgw_state *st, const char *ip) {
    struct addrinfo *res = resolve_host(ip, "80", SOCK_STREAM);
    int fd = -1;
    if (res) {
        fd = connect_with_timeout(res, IO_TIMEOUT_SEC);
        freeaddrinfo(res);
    }
    if (fd >= 0) {
        st->tcp_ok++;
        close(fd);
    } else {
        st->tcp_fail++;
    }
}

static int http_get(const struct addrinfo *res, const char *host, const char *path) {
    char req[256], resp[READ_BUF];
    int len, fd, code = -1;
    ssize_t got;

    len = snprintf(req, sizeof req,
                   "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: cgw-poller/1.0\r\n"
                   "Connection: close\r\n\r\n", path, host);
    fd = connect_with_timeout(res, IO_TIMEOUT_SEC);
    if (fd < 0) return -1;

    if (send(fd, req, (size_t)len, 0) == (ssize_t)len) {
        got = recv(fd, resp, sizeof resp - 1, 0);
        if (got > 0) {
            resp[got] = '\0';
            if (sscanf(resp, "HTTP/%*s %d", &code) != 1) code = -1;
        }
    }
    close(fd);
    return code;
}

static void http_probe(struct cgw_state *st, const char *host, const char *path) {
    struct addrinfo *res = resolve_host(host, "80", SOCK_STREAM);
    int code = -1;
    if (res) {
        code = http_get(res, host, path);
        freeaddrinfo(res);
    }
    if (code >= 200 && code < 400) st->http_ok++;
    else st->http_fail++;
}

/* ---------- readings, logs, state ---------- */

static void make_reading(struct cgw_state *st, size_t dev, char *out, size_t cap) {
    int whole = 18 + (int)(next_rand(st) % 12);
    int frac = (int)(next_rand(st) % 100);
    int hum = 30 + (int)(next_rand(st) % 50);
    snprintf(out, cap, "dev=%zu;t=%d.%02d;h=%d;seq=%lu", dev, whole, frac, hum, st->iterations);
}

static int parse_reading(const char *text, double *temp) {
    int whole, frac;
    if (sscanf(text, "dev=%*u;t=%d.%d;h=%*d;seq=%*u", &whole, &frac) != 2) return -1;
    *temp = whole + frac / 100.0;
    return 0;
}

static int log_append(const char *line) {
    struct stat sb;
    FILE *f;

    if (stat(LOG_PATH, &sb) == 0 && sb.st_size >= LOG_ROTATE_BYTES) {
        remove(LOG_ROTATED_PATH);
        rename(LOG_PATH, LOG_ROTATED_PATH);
    }
    f = fopen(LOG_PATH, "a");
    if (!f) return -1;
    fprintf(f, "%s\n", line);
    fclose(f);
    return 0;
}

/* Reads the log back and returns a checksum plus the number of lines. */
static uint16_t checksum_file(const char *path, unsigned long *lines) {
    unsigned char buf[256];
    uint16_t crc = 0xFFFF;
    size_t n, k;
    FILE *f = fopen(path, "r");

    *lines = 0;
    if (!f) return 0;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        for (k = 0; k < n; k++)
            if (buf[k] == '\n') (*lines)++;
        crc = crc16_update(crc, buf, n);
    }
    fclose(f);
    return crc;
}

static void load_state(struct cgw_state *st) {
    unsigned int seed = 0, crc = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (!f) return;
    if (fscanf(f, "iterations=%lu polls_ok=%lu polls_fail=%lu tcp_ok=%lu tcp_fail=%lu "
                  "dns_ok=%lu dns_fail=%lu http_ok=%lu http_fail=%lu seed=%u crc=%x",
               &st->iterations, &st->polls_ok, &st->polls_fail, &st->tcp_ok, &st->tcp_fail,
               &st->dns_ok, &st->dns_fail, &st->http_ok, &st->http_fail, &seed, &crc) == 11) {
        st->seed = (uint32_t)seed;
        st->last_crc = (uint16_t)crc;
    }
    fclose(f);
}

static void save_state(const struct cgw_state *st) {
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) return;
    fprintf(f, "iterations=%lu polls_ok=%lu polls_fail=%lu tcp_ok=%lu tcp_fail=%lu "
               "dns_ok=%lu dns_fail=%lu http_ok=%lu http_fail=%lu seed=%u crc=%x\n",
            st->iterations, st->polls_ok, st->polls_fail, st->tcp_ok, st->tcp_fail,
            st->dns_ok, st->dns_fail, st->http_ok, st->http_fail,
            (unsigned int)st->seed, (unsigned int)st->last_crc);
    fclose(f);
}

/* ---------- one polling cycle ---------- */

static void run_iteration(struct cgw_state *st) {
    unsigned char req[READ_BUF + 32];
    unsigned char reply[READ_BUF];
    char text[READ_BUF];
    char summary[READ_BUF];
    double temp = 0.0, sum = 0.0, sumsq = 0.0;
    int count = 0;
    unsigned long lines = 0;
    uint16_t file_crc;
    size_t i, rlen;
    long n;

    st->iterations++;

    for (i = 0; i < N_CHILDREN; i++) {
        uint16_t msgid = (uint16_t)(st->iterations * 16u + i);

        /* CoAP-style GET /status to the child device */
        rlen = build_coap(req, 0x01, msgid, "status", NULL, 0);
        n = coap_exchange(child_devices[i], req, rlen, reply, sizeof reply);
        if (n > 0 && n < READ_BUF) {
            st->polls_ok++;
            memcpy(text, reply, (size_t)n);
            text[n] = '\0';
        } else {
            st->polls_fail++;
            text[0] = '\0';
        }

        /* Fall back to a locally sampled reading if the reply was missing or unparsable */
        if (parse_reading(text, &temp) != 0) {
            make_reading(st, i, text, sizeof text);
            parse_reading(text, &temp);
        }

        /* Telemetry POST carrying the reading as payload */
        rlen = build_coap(req, 0x02, (uint16_t)(msgid + 1), "telemetry", text, strlen(text));
        coap_exchange(child_devices[i], req, rlen, reply, sizeof reply);

        tcp_probe(st, child_devices[i]);
        http_probe(st, child_devices[i], "/status");

        log_append(text);

        sum += temp;
        sumsq += temp * temp;
        count++;
    }

    /* External hosts: DNS lookup, then HTTP GET on port 80 */
    for (i = 0; i < N_CLOUD; i++) {
        struct addrinfo *res = resolve_host(cloud_hosts[i], "80", SOCK_STREAM);
        int code = -1;
        if (!res) {
            st->dns_fail++;
            continue;
        }
        st->dns_ok++;
        code = http_get(res, cloud_hosts[i], "/");
        freeaddrinfo(res);
        if (code >= 200 && code < 400) st->http_ok++;
        else st->http_fail++;
    }

    /* Read back the log, checksum it, and summarise this cycle's readings */
    file_crc = checksum_file(LOG_PATH, &lines);
    st->last_crc = file_crc;

    if (count > 0) {
        double mean = sum / count;
        double var = sumsq / count - mean * mean;
        snprintf(summary, sizeof summary,
                 "iter=%lu samples=%d mean=%.2f var=%.2f lines=%lu crc=%04x",
                 st->iterations, count, mean, var, lines, (unsigned int)file_crc);
        log_append(summary);
    }

    /* Periodically discard the rotated log */
    if (st->iterations % 4 == 0)
        remove(LOG_ROTATED_PATH);
}

int main(void) {
    struct cgw_state st;
    time_t start = time(NULL);
    long remaining;

    memset(&st, 0, sizeof st);
    st.seed = 0x44d4ed65u ^ (uint32_t)start;
    signal(SIGPIPE, SIG_IGN);
    load_state(&st);

    while ((long)(time(NULL) - start) < RUN_SECONDS) {
        run_iteration(&st);
        save_state(&st);

        remaining = RUN_SECONDS - (long)(time(NULL) - start);
        if (remaining > 0)
            sleep((unsigned int)(remaining < ITER_SLEEP_SEC ? remaining : ITER_SLEEP_SEC));
    }

    return 0;
}
