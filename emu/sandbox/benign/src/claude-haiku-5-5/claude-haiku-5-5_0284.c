#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS         120
#define IO_TIMEOUT_MS      1500
#define CONNECT_TIMEOUT_MS 2000
#define COAP_PORT          5683
#define TELEMETRY_PORT     9999
#define HTTP_PORT          80
#define LOG_PATH           "/tmp/gw_telemetry.log"
#define LOG_PATH_OLD       "/tmp/gw_telemetry.log.1"
#define STATE_PATH         "/tmp/gw_state.dat"
#define LOG_ROTATE_BYTES   (16 * 1024)
#define VARIATION_SEED     0xb61e57aad6e7ULL

static const char *child_devices[] = { "172.50.0.1", "172.50.0.2" };
static const char *gateway_addr    = "192.168.1.1";
static const char *internal_addrs[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static uint64_t rng_state = VARIATION_SEED;

/* ---------- small utilities ---------- */

static double now_seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static uint64_t next_rand(void)
{
    /* xorshift64 */
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static void sleep_seconds(unsigned int s)
{
    struct timespec ts;
    ts.tv_sec = s;
    ts.tv_nsec = 0;
    nanosleep(&ts, NULL);
}

static void log_line(const char *fmt, ...)
{
    struct stat st;
    va_list ap;
    FILE *f;

    /* Rotate the log when it grows too large (stays inside /tmp). */
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        rename(LOG_PATH, LOG_PATH_OLD);
    }

    f = fopen(LOG_PATH, "a");
    if (!f) {
        return;
    }
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static uint16_t fletcher16(const uint8_t *data, size_t len)
{
    uint16_t s1 = 0, s2 = 0;
    size_t i;
    for (i = 0; i < len; i++) {
        s1 = (uint16_t)((s1 + data[i]) % 255);
        s2 = (uint16_t)((s2 + s1) % 255);
    }
    return (uint16_t)((s2 << 8) | s1);
}

/* ---------- networking helpers ---------- */

static void set_io_timeout(int fd, int ms)
{
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Connect with a bounded wait; returns 0 on success, -1 on failure. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0) {
        return -1;
    }
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t elen = sizeof err;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc > 0) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
            rc = (err == 0) ? 0 : -1;
        } else {
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

static int resolve_ipv4(const char *host, struct in_addr *out)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, NULL, &hints, &res);
    if (rc != 0 || res == NULL) {
        return -1;
    }
    *out = ((struct sockaddr_in *)res->ai_addr)->sin_addr;
    freeaddrinfo(res);
    return 0;
}

static int open_tcp(struct in_addr addr, uint16_t port)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0) {
        return -1;
    }
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    sa.sin_addr = addr;

    if (connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT_MS) < 0) {
        close(fd);
        return -1;
    }
    set_io_timeout(fd, IO_TIMEOUT_MS);
    return fd;
}

/* Build a minimal CoAP-style confirmable GET with one Uri-Path option. */
static size_t build_coap_get(uint8_t *buf, uint16_t mid, const char *path)
{
    size_t n = 0;
    size_t plen = strlen(path);

    if (plen >= 13) {
        plen = 12; /* keep the option length in the 4-bit nibble */
    }
    buf[n++] = 0x40;                 /* version 1, CON, token length 0 */
    buf[n++] = 0x01;                 /* code: GET */
    buf[n++] = (uint8_t)(mid >> 8);
    buf[n++] = (uint8_t)(mid & 0xff);
    buf[n++] = (uint8_t)((11 << 4) | plen); /* option 11: Uri-Path */
    memcpy(buf + n, path, plen);
    n += plen;
    return n;
}

/* ---------- workload stages ---------- */

/* Poll child devices over a CoAP-like UDP exchange. */
static void poll_child_devices(unsigned long iter)
{
    size_t i;
    for (i = 0; i < sizeof child_devices / sizeof child_devices[0]; i++) {
        struct sockaddr_in dst;
        uint8_t pkt[64], rsp[128];
        size_t plen;
        int fd;
        ssize_t got;

        fd = socket(AF_INET, SOCK_DGRAM, 0);
        if (fd < 0) {
            continue;
        }
        set_io_timeout(fd, IO_TIMEOUT_MS);

        memset(&dst, 0, sizeof dst);
        dst.sin_family = AF_INET;
        dst.sin_port = htons(COAP_PORT);
        inet_pton(AF_INET, child_devices[i], &dst.sin_addr);

        plen = build_coap_get(pkt, (uint16_t)(iter * 7 + i), "status");
        if (sendto(fd, pkt, plen, 0, (struct sockaddr *)&dst, sizeof dst) >= 0) {
            got = recvfrom(fd, rsp, sizeof rsp, 0, NULL, NULL);
            if (got > 0) {
                log_line("poll dev=%s iter=%lu bytes=%ld csum=%04x",
                         child_devices[i], iter, (long)got,
                         (unsigned)fletcher16(rsp, (size_t)got));
            } else {
                log_line("poll dev=%s iter=%lu no-reply", child_devices[i], iter);
            }
        }
        close(fd);
    }
}

/* Send a UDP telemetry datagram to the gateway. */
static void send_telemetry(unsigned long iter)
{
    struct sockaddr_in dst;
    char payload[128];
    int fd, n;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return;
    }
    memset(&dst, 0, sizeof dst);
    dst.sin_family = AF_INET;
    dst.sin_port = htons(TELEMETRY_PORT);
    inet_pton(AF_INET, gateway_addr, &dst.sin_addr);

    n = snprintf(payload, sizeof payload,
                 "{\"gw\":\"b61e57\",\"iter\":%lu,\"uptime\":%.1f,\"load\":%u}",
                 iter, now_seconds(), (unsigned)(next_rand() % 100));
    if (n > 0) {
        sendto(fd, payload, (size_t)n, 0, (struct sockaddr *)&dst, sizeof dst);
    }
    close(fd);
}

/* TCP connection attempts and a simple HTTP status request to internal hosts. */
static void check_internal_hosts(unsigned long iter)
{
    size_t i;
    for (i = 0; i < sizeof internal_addrs / sizeof internal_addrs[0]; i++) {
        struct in_addr addr;
        int fd;

        if (inet_pton(AF_INET, internal_addrs[i], &addr) != 1) {
            continue;
        }

        fd = open_tcp(addr, 8080);
        if (fd >= 0) {
            log_line("tcp-connect %s:8080 ok iter=%lu", internal_addrs[i], iter);
            close(fd);
        }

        if (strcmp(internal_addrs[i], gateway_addr) == 0) {
            char req[160];
            char rsp[256];
            ssize_t got;
            int n = snprintf(req, sizeof req,
                             "GET /status HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n",
                             internal_addrs[i]);
            fd = open_tcp(addr, HTTP_PORT);
            if (fd >= 0) {
                if (n > 0) {
                    send(fd, req, (size_t)n, 0);
                }
                got = recv(fd, rsp, sizeof rsp - 1, 0);
                if (got > 0) {
                    rsp[got] = '\0';
                    log_line("http %s /status bytes=%ld csum=%04x",
                             internal_addrs[i], (long)got,
                             (unsigned)fletcher16((uint8_t *)rsp, (size_t)got));
                }
                close(fd);
            }
        }
    }
}

/* Resolve external hosts and fetch their root page over HTTP. */
static void fetch_external_hosts(unsigned long iter)
{
    size_t i;
    for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
        struct in_addr addr;
        char req[256];
        char rsp[512];
        ssize_t got;
        int fd, n;

        if (resolve_ipv4(external_hosts[i], &addr) != 0) {
            log_line("dns %s failed iter=%lu", external_hosts[i], iter);
            continue;
        }
        log_line("dns %s -> %s iter=%lu", external_hosts[i],
                 inet_ntoa(addr), iter);

        fd = open_tcp(addr, HTTP_PORT);
        if (fd < 0) {
            continue;
        }
        n = snprintf(req, sizeof req,
                     "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: gw-poller/1.0\r\n"
                     "Connection: close\r\n\r\n", external_hosts[i]);
        if (n > 0) {
            send(fd, req, (size_t)n, 0);
        }
        got = recv(fd, rsp, sizeof rsp - 1, 0);
        if (got > 0) {
            rsp[got] = '\0';
            log_line("http GET %s bytes=%ld csum=%04x", external_hosts[i],
                     (long)got, (unsigned)fletcher16((uint8_t *)rsp, (size_t)got));
        }
        close(fd);
    }
}

/* Write a reading file, read it back, compute statistics, then delete it. */
static void file_and_stats_work(unsigned long iter)
{
    char path[64];
    char line[128];
    FILE *f;
    int k;
    unsigned long count = 0;
    double mean = 0.0, m2 = 0.0;

    snprintf(path, sizeof path, "/tmp/gw_reading_%lu.csv", iter);

    f = fopen(path, "w");
    if (!f) {
        return;
    }
    for (k = 0; k < 32; k++) {
        fprintf(f, "%d,%.2f\n", k, 20.0 + (double)(next_rand() % 1000) / 100.0);
    }
    fclose(f);

    f = fopen(path, "r");
    if (f) {
        while (fgets(line, sizeof line, f)) {
            int idx;
            double v;
            if (sscanf(line, "%d,%lf", &idx, &v) == 2) {
                /* Welford's online mean and variance. */
                double delta;
                count++;
                delta = v - mean;
                mean += delta / (double)count;
                m2 += delta * (v - mean);
            }
        }
        fclose(f);
    }

    log_line("stats iter=%lu n=%lu mean=%.3f stddev=%.3f",
             iter, count, mean,
             count > 1 ? (m2 / (double)(count - 1)) : 0.0);

    remove(path);
}

/* Some CPU work: checksums over generated frames and a tiny parser pass. */
static uint16_t cpu_work(unsigned long iter)
{
    uint8_t frame[256];
    uint16_t acc = 0;
    int r, i;

    for (r = 0; r < 200; r++) {
        for (i = 0; i < (int)sizeof frame; i++) {
            frame[i] = (uint8_t)(next_rand() & 0xff);
        }
        acc ^= fletcher16(frame, sizeof frame);
    }

    /* Parse "key=value;" pairs out of a fixed status string. */
    {
        char status[] = "temp=23;hum=41;batt=87;rssi=-61;iter=";
        char *p = status;
        int temp = 0, hum = 0;
        while (*p) {
            if (strncmp(p, "temp=", 5) == 0) {
                temp = atoi(p + 5);
            } else if (strncmp(p, "hum=", 4) == 0) {
                hum = atoi(p + 4);
            }
            p++;
        }
        acc ^= (uint16_t)((temp << 8) ^ hum ^ (int)(iter & 0xffff));
    }
    return acc;
}

/* ---------- persistent state ---------- */

static unsigned long load_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned long iter = 0;
    if (f) {
        if (fscanf(f, "%lu", &iter) != 1) {
            iter = 0;
        }
        fclose(f);
    }
    return iter;
}

static void save_state(unsigned long iter, uint16_t checksum)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (f) {
        fprintf(f, "%lu %04x\n", iter, (unsigned)checksum);
        fclose(f);
    }
}

/* ---------- main loop ---------- */

int main(void)
{
    double start = now_seconds();
    unsigned long iter = load_state();
    uint16_t last_csum = 0;

    rng_state ^= (uint64_t)getpid();
    if (rng_state == 0) {
        rng_state = VARIATION_SEED;
    }

    log_line("gateway start iter=%lu", iter);

    while (now_seconds() - start < RUN_SECONDS) {
        double elapsed, remaining;
        unsigned int nap;

        iter++;

        poll_child_devices(iter);
        send_telemetry(iter);
        check_internal_hosts(iter);
        fetch_external_hosts(iter);
        file_and_stats_work(iter);
        last_csum ^= cpu_work(iter);

        save_state(iter, last_csum);

        elapsed = now_seconds() - start;
        remaining = RUN_SECONDS - elapsed;
        if (remaining <= 0.0) {
            break;
        }
        nap = (remaining > 3.0) ? 3u : (unsigned int)remaining;
        if (nap == 0) {
            nap = 1;
        }
        sleep_seconds(nap);
    }

    log_line("gateway stop iter=%lu", iter);
    save_state(iter, last_csum);
    return 0;
}
