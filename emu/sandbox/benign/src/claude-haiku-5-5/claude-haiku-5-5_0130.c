/*
 * iot_telemetry.c
 * Simulated environmental sensor node for OpenWrt (musl libc).
 * Samples temperature/humidity, computes simple statistics and a CRC,
 * keeps local logs and state under /tmp, and reports telemetry to fixed
 * internal and external endpoints. Runs for about RUN_SECONDS, then exits 0.
 */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS      120
#define SLEEP_SECONDS    5
#define WINDOW           16
#define IO_TIMEOUT_SEC   3
#define CONNECT_TIMEOUT  2
#define ROTATE_BYTES     4096
#define TELEMETRY_PORT   9000
#define HTTP_PORT        80

#define LOG_PATH         "/tmp/iot_readings.log"
#define LOG_BACKUP       "/tmp/iot_readings.log.1"
#define STATE_PATH       "/tmp/iot_state.dat"

static const char *const internal_hosts[] = {
    "172.50.0.1", "172.50.0.2", "192.168.1.1"
};
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))

static const char *const external_hosts[] = {
    "www.google.com", "www.bing.com", "example.com"
};
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

/* ---------- simulated sensor and PRNG ---------- */

static unsigned long long rng_state = 0xff888dcfc706ULL;

static unsigned int rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (unsigned int)(rng_state >> 16);
}

static double rng_range(double lo, double hi)
{
    double u = (rng_next() & 0xFFFF) / 65535.0;
    return lo + (hi - lo) * u;
}

static double clampd(double v, double lo, double hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/* ---------- checksum and statistics ---------- */

static unsigned short crc16(const unsigned char *data, size_t len)
{
    unsigned short crc = 0xFFFF;
    size_t i;
    int b;

    for (i = 0; i < len; i++) {
        crc ^= (unsigned short)((unsigned short)data[i] << 8);
        for (b = 0; b < 8; b++) {
            if (crc & 0x8000)
                crc = (unsigned short)((crc << 1) ^ 0x1021);
            else
                crc = (unsigned short)(crc << 1);
        }
    }
    return crc;
}

struct stats {
    double mean;
    double min;
    double max;
    double var;
};

static struct stats compute_stats(const double *v, size_t n)
{
    struct stats s;
    double sum = 0.0, sq = 0.0;
    size_t i;

    s.min = v[0];
    s.max = v[0];
    for (i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < s.min) s.min = v[i];
        if (v[i] > s.max) s.max = v[i];
    }
    s.mean = sum / (double)n;

    for (i = 0; i < n; i++) {
        double d = v[i] - s.mean;
        sq += d * d;
    }
    s.var = sq / (double)n;
    return s;
}

/* ---------- local files under /tmp ---------- */

static void append_reading(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

static void rotate_if_large(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > ROTATE_BYTES) {
        remove(LOG_BACKUP);
        rename(LOG_PATH, LOG_BACKUP);
    }
}

static long count_log_lines(char *last, size_t last_sz)
{
    FILE *f = fopen(LOG_PATH, "r");
    char buf[256];
    long n = 0;

    last[0] = '\0';
    if (!f)
        return 0;
    while (fgets(buf, sizeof(buf), f)) {
        n++;
        snprintf(last, last_sz, "%s", buf);
    }
    fclose(f);
    return n;
}

static void load_state(unsigned long *iteration, unsigned long *sent)
{
    FILE *f = fopen(STATE_PATH, "r");

    *iteration = 0;
    *sent = 0;
    if (!f)
        return;
    if (fscanf(f, "%lu %lu", iteration, sent) != 2) {
        *iteration = 0;
        *sent = 0;
    }
    fclose(f);
}

static void save_state(unsigned long iteration, unsigned long sent)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "%lu %lu\n", iteration, sent);
    fclose(f);
}

/* ---------- networking helpers (IPv4, short timeouts) ---------- */

static int make_addr(const char *ip, unsigned short port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof(*sa));
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static void set_socket_timeouts(int fd, int sec)
{
    struct timeval tv;

    tv.tv_sec = sec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static int tcp_connect(const struct sockaddr_in *dst, int timeout_sec)
{
    int fd, flags, rc, err = 0;
    socklen_t elen = sizeof(err);
    fd_set wfds;
    struct timeval tv;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)dst, sizeof(*dst));
    if (rc < 0 && errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err != 0) {
            close(fd);
            return -1;
        }
    } else if (rc < 0) {
        close(fd);
        return -1;
    }

    fcntl(fd, F_SETFL, flags);
    set_socket_timeouts(fd, timeout_sec);
    return fd;
}

static int send_udp(const char *ip, const char *msg)
{
    struct sockaddr_in dst;
    ssize_t n;
    int fd, ok = 0;

    if (make_addr(ip, TELEMETRY_PORT, &dst) != 0)
        return 0;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return 0;
    set_socket_timeouts(fd, IO_TIMEOUT_SEC);
    n = sendto(fd, msg, strlen(msg), 0,
               (const struct sockaddr *)&dst, sizeof(dst));
    if (n > 0)
        ok = 1;
    close(fd);
    return ok;
}

static int tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in dst;
    int fd;

    if (make_addr(ip, port, &dst) != 0)
        return 0;
    fd = tcp_connect(&dst, CONNECT_TIMEOUT);
    if (fd < 0)
        return 0;
    close(fd);
    return 1;
}

/* Sends a minimal HTTP/1.0 GET; returns the status code or -1. */
static int http_get(const struct sockaddr_in *dst, const char *host, const char *path)
{
    char req[320], resp[256];
    int len, fd, code = -1;
    ssize_t n;

    len = snprintf(req, sizeof(req),
                   "GET %s HTTP/1.0\r\nHost: %s\r\n"
                   "User-Agent: owrt-telemetry/1.0\r\nConnection: close\r\n\r\n",
                   path, host);
    if (len <= 0 || (size_t)len >= sizeof(req))
        return -1;

    fd = tcp_connect(dst, CONNECT_TIMEOUT);
    if (fd < 0)
        return -1;

    if (send(fd, req, (size_t)len, 0) == len) {
        n = recv(fd, resp, sizeof(resp) - 1, 0);
        if (n > 0) {
            resp[n] = '\0';
            if (sscanf(resp, "HTTP/%*d.%*d %d", &code) != 1)
                code = -1;
        }
    }
    close(fd);
    return code;
}

static int resolve_ipv4(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, NULL, &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;
    if (res->ai_addrlen < sizeof(*out)) {
        freeaddrinfo(res);
        return -1;
    }
    memcpy(out, res->ai_addr, sizeof(*out));
    freeaddrinfo(res);

    out->sin_port = htons(HTTP_PORT);
    return 0;
}

/* Telemetry to one internal node: UDP datagram plus a TCP connection attempt. */
static int report_internal(const char *ip, const char *msg)
{
    int ok = 0;

    ok += send_udp(ip, msg);
    ok += tcp_probe(ip, HTTP_PORT);
    return ok;
}

/* DNS lookup followed by an HTTP GET on port 80. */
static int report_external(const char *host)
{
    struct sockaddr_in dst;

    if (resolve_ipv4(host, &dst) != 0)
        return 0;
    return http_get(&dst, host, "/") > 0 ? 1 : 0;
}

/* ---------- main loop ---------- */

int main(void)
{
    unsigned long iteration = 0, sent = 0;
    time_t start = time(NULL);
    double temp = 22.0, hum = 45.0;
    double wt[WINDOW], wh[WINDOW];
    size_t wcount = 0, idx;
    char host[64] = "owrt-node";
    char body[256], line[320], last[256];
    struct stats st_t, st_h;
    unsigned short crc;
    long lines, left;
    size_t i;

    (void)gethostname(host, sizeof(host) - 1);
    host[sizeof(host) - 1] = '\0';

    load_state(&iteration, &sent);

    for (;;) {
        if ((long)(time(NULL) - start) >= RUN_SECONDS)
            break;

        iteration++;

        /* Simulated sensor readings with bounded random walk. */
        temp = clampd(temp + rng_range(-0.4, 0.4), 5.0, 45.0);
        hum = clampd(hum + rng_range(-1.0, 1.0), 20.0, 90.0);

        idx = (size_t)(iteration % WINDOW);
        wt[idx] = temp;
        wh[idx] = hum;
        if (wcount < WINDOW)
            wcount++;

        st_t = compute_stats(wt, wcount);
        st_h = compute_stats(wh, wcount);

        snprintf(body, sizeof(body),
                 "IOT,dev=%s,seq=%lu,temp=%.2f,hum=%.2f,"
                 "tavg=%.2f,tvar=%.3f,havg=%.2f",
                 host, iteration, temp, hum,
                 st_t.mean, st_t.var, st_h.mean);
        crc = crc16((const unsigned char *)body, strlen(body));
        snprintf(line, sizeof(line), "%s,crc=%04X\n", body, crc);

        /* Local logging under /tmp. */
        append_reading(line);
        rotate_if_large();
        lines = count_log_lines(last, sizeof(last));

        /* Internal endpoints. */
        for (i = 0; i < N_INTERNAL; i++)
            sent += (unsigned long)report_internal(internal_hosts[i], line);

        {
            struct sockaddr_in gw;

            if (make_addr("192.168.1.1", HTTP_PORT, &gw) == 0 &&
                http_get(&gw, "192.168.1.1", "/status") > 0)
                sent++;
        }

        /* External endpoints, every third iteration to limit resolver load. */
        if (iteration % 3 == 1) {
            for (i = 0; i < N_EXTERNAL; i++)
                sent += (unsigned long)report_external(external_hosts[i]);
        }

        save_state(iteration, sent);

        printf("seq=%lu lines=%ld sent=%lu last=%s",
               iteration, lines, sent, last[0] ? last : "(none)\n");

        left = (long)RUN_SECONDS - (long)(time(NULL) - start);
        if (left <= 0)
            break;
        sleep((unsigned int)(left < SLEEP_SECONDS ? left : SLEEP_SECONDS));
    }

    return 0;
}
