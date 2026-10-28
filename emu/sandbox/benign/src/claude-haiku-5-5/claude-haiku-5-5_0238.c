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
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS         120
#define LOOP_SLEEP_MAX     5
#define DEVICE_ID          "owrt-node-cb6836"

#define CONTROLLER_IP      "172.50.0.1"
#define CONTROLLER_PORT    9000
#define TELEMETRY_PORT     9001
#define NET_TIMEOUT_SEC    2
#define HB_REPLY_TIMEOUT   1
#define HB_MISS_LIMIT      3

#define LOG_PATH           "/tmp/iot_telemetry.log"
#define LOG_ROTATE_BYTES   4096
#define LOG_ROTATE_KEEP    5
#define STATE_PATH         "/tmp/iot_state.dat"
#define STATE_TMP          "/tmp/iot_state.tmp"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])

static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    unsigned long n;
    double mean;
    double m2;
    double min;
    double max;
} stats_t;

static time_t start_time;
static uint32_t lcg_state = 1;
static unsigned long rotate_count = 0;

static long elapsed_sec(void)
{
    return (long)(time(NULL) - start_time);
}

static uint32_t lcg_next(void)
{
    lcg_state = lcg_state * 1103515245u + 12345u;
    return (lcg_state >> 16) & 0x7fffu;
}

static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= buf[i];
        for (k = 0; k < 8; k++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

static void stats_add(stats_t *s, double x)
{
    double delta;

    s->n++;
    delta = x - s->mean;
    s->mean += delta / (double)s->n;
    s->m2 += delta * (x - s->mean);
    if (s->n == 1 || x < s->min) s->min = x;
    if (s->n == 1 || x > s->max) s->max = x;
}

static double stats_variance(const stats_t *s)
{
    return s->n > 1 ? s->m2 / (double)(s->n - 1) : 0.0;
}

static int make_addr(const char *ip, uint16_t port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static void set_io_timeout(int fd, int secs)
{
    struct timeval tv;

    tv.tv_sec = secs;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Connect with a bounded wait. Returns 0 on success, -1 on failure. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags;
    int rc;
    int err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        return -1;
    }

    rc = connect(fd, sa, len);
    if (rc < 0) {
        if (errno != EINPROGRESS) {
            return -1;
        }
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            return -1;
        }
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0) {
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return 0;
}

/* Heartbeat to the controller over UDP. Tracks consecutive missed replies. */
static int heartbeat(unsigned long seq, int *missed)
{
    char body[128];
    char pkt[192];
    char rbuf[128];
    int blen, plen;
    uint32_t crc;
    struct sockaddr_in sa;
    int fd;
    ssize_t r;
    int ok = 0;

    blen = snprintf(body, sizeof body, "HB|dev=%s|seq=%lu|up=%ld",
                    DEVICE_ID, seq, elapsed_sec());
    crc = crc32_buf((const unsigned char *)body, (size_t)blen);
    plen = snprintf(pkt, sizeof pkt, "%s|crc=%08lx\n", body, (unsigned long)crc);

    if (make_addr(CONTROLLER_IP, CONTROLLER_PORT, &sa) < 0) {
        (*missed)++;
        return -1;
    }

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        (*missed)++;
        return -1;
    }
    set_io_timeout(fd, HB_REPLY_TIMEOUT);

    if (sendto(fd, pkt, (size_t)plen, 0, (struct sockaddr *)&sa, sizeof sa) == plen) {
        r = recvfrom(fd, rbuf, sizeof rbuf - 1, 0, NULL, NULL);
        if (r > 0) {
            ok = 1;
        }
    }
    close(fd);

    if (ok) {
        *missed = 0;
        return 0;
    }
    (*missed)++;
    return -1;
}

/* Small UDP telemetry datagram to an internal address. No reply expected. */
static void telemetry_send(int fd, const char *ip, unsigned long seq, double value)
{
    char msg[96];
    struct sockaddr_in sa;
    int n;

    n = snprintf(msg, sizeof msg, "TLM|dev=%s|seq=%lu|v=%.2f\n",
                 DEVICE_ID, seq, value);
    if (make_addr(ip, TELEMETRY_PORT, &sa) < 0) {
        return;
    }
    sendto(fd, msg, (size_t)n, 0, (struct sockaddr *)&sa, sizeof sa);
}

/* TCP connection attempt plus a simple HTTP request to an internal address. */
static int tcp_probe_http(const char *ip)
{
    struct sockaddr_in sa;
    char req[256];
    char resp[256];
    int fd;
    int n;
    ssize_t r;

    if (make_addr(ip, 80, &sa) < 0) {
        return -1;
    }

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }

    if (connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_SEC) < 0) {
        close(fd);
        return -1;
    }

    set_io_timeout(fd, NET_TIMEOUT_SEC);
    n = snprintf(req, sizeof req,
                 "GET /status HTTP/1.0\r\nHost: %s\r\nUser-Agent: %s\r\nConnection: close\r\n\r\n",
                 ip, DEVICE_ID);
    send(fd, req, (size_t)n, 0);

    r = recv(fd, resp, sizeof resp, 0);
    close(fd);
    return r > 0 ? (int)r : -1;
}

/* Resolve an external host, then issue an HTTP GET on port 80. Returns status code or -1. */
static int http_get_host(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    char req[256];
    char buf[1024];
    char head[64];
    size_t hl = 0;
    size_t total = 0;
    size_t c;
    ssize_t r;
    int status = -1;
    int fd;
    int n;
    int ok;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    /* Resolver timeouts are governed by the system resolver configuration. */
    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL) {
        return -1;
    }

    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        freeaddrinfo(res);
        return -1;
    }

    ok = connect_timeout(fd, res->ai_addr, res->ai_addrlen, NET_TIMEOUT_SEC);
    freeaddrinfo(res);
    if (ok < 0) {
        close(fd);
        return -1;
    }

    set_io_timeout(fd, NET_TIMEOUT_SEC);
    n = snprintf(req, sizeof req,
                 "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: %s\r\nConnection: close\r\n\r\n",
                 host, DEVICE_ID);
    if (send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    head[0] = '\0';
    while ((r = recv(fd, buf, sizeof buf, 0)) > 0) {
        if (hl < sizeof head - 1) {
            c = (size_t)r;
            if (c > sizeof head - 1 - hl) {
                c = sizeof head - 1 - hl;
            }
            memcpy(head + hl, buf, c);
            hl += c;
            head[hl] = '\0';
        }
        total += (size_t)r;
        if (total > 65536) {
            break;
        }
    }
    close(fd);

    if (sscanf(head, "HTTP/%*s %d", &status) != 1) {
        status = -1;
    }
    return status;
}

static void append_log(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");

    if (f != NULL) {
        fputs(line, f);
        fclose(f);
    }
}

static long file_size(const char *path)
{
    struct stat st;

    if (stat(path, &st) != 0) {
        return -1;
    }
    return (long)st.st_size;
}

/* Rotate the telemetry log when it grows past the limit; prune old backup occasionally. */
static void rotate_log_if_needed(void)
{
    char backup[64];

    if (file_size(LOG_PATH) <= LOG_ROTATE_BYTES) {
        return;
    }

    snprintf(backup, sizeof backup, "%s.1", LOG_PATH);
    rename(LOG_PATH, backup);
    rotate_count++;

    if (rotate_count % LOG_ROTATE_KEEP == 0) {
        unlink(backup);
    }
}

/* Read the log back and return the most recent reading value. */
static double readback_last_reading(int *count)
{
    FILE *f;
    char line[256];
    double last = 0.0;
    double v;

    *count = 0;
    f = fopen(LOG_PATH, "r");
    if (f == NULL) {
        return last;
    }

    while (fgets(line, sizeof line, f) != NULL) {
        if (sscanf(line, "reading=%lf", &v) == 1) {
            last = v;
            (*count)++;
        }
    }
    fclose(f);
    return last;
}

static void write_state(unsigned long seq, int missed, const stats_t *st)
{
    FILE *f = fopen(STATE_TMP, "w");

    if (f == NULL) {
        return;
    }
    fprintf(f, "dev=%s\nseq=%lu\nmissed=%d\nn=%lu\nmean=%.4f\nvar=%.4f\nmin=%.2f\nmax=%.2f\n",
            DEVICE_ID, seq, missed, st->n, st->mean, stats_variance(st),
            st->min, st->max);
    fclose(f);

    rename(STATE_TMP, STATE_PATH);
}

/* Simulated sensor reading with a deterministic generator. */
static double read_sensor(void)
{
    return 20.0 + (double)(lcg_next() % 1000) / 100.0;
}

/* CPU-bound work: buffer checksum and a small insertion sort. */
static uint32_t cpu_work(void)
{
    unsigned char buf[4096];
    int vals[128];
    size_t i;
    int j;
    int key;
    uint32_t c;

    for (i = 0; i < sizeof buf; i++) {
        buf[i] = (unsigned char)lcg_next();
    }
    c = crc32_buf(buf, sizeof buf);

    for (i = 0; i < 128; i++) {
        vals[i] = (int)(lcg_next() % 1000);
    }
    for (i = 1; i < 128; i++) {
        key = vals[i];
        j = (int)i - 1;
        while (j >= 0 && vals[j] > key) {
            vals[j + 1] = vals[j];
            j--;
        }
        vals[j + 1] = key;
    }

    return c ^ (uint32_t)vals[64];
}

int main(void)
{
    unsigned long seq = 0;
    int missed = 0;
    int udp_fd;
    int count = 0;
    size_t i;
    int status;
    int tcp_result;
    double value;
    double last;
    uint32_t work;
    long remain;
    char line[192];
    stats_t st;
    struct timespec ts;

    signal(SIGPIPE, SIG_IGN);

    start_time = time(NULL);
    lcg_state = (uint32_t)start_time ^ 0x0cb6836fu;
    memset(&st, 0, sizeof st);

    udp_fd = socket(AF_INET, SOCK_DGRAM, 0);

    append_log("START|dev=" DEVICE_ID "\n");

    while (elapsed_sec() < RUN_SECONDS) {
        seq++;

        /* Heartbeat with missed-reply tracking. */
        heartbeat(seq, &missed);
        if (missed >= HB_MISS_LIMIT) {
            snprintf(line, sizeof line, "WARN|seq=%lu|missed=%d\n", seq, missed);
            append_log(line);
        }

        /* Telemetry and TCP/HTTP probes to internal addresses. */
        value = read_sensor();
        if (udp_fd >= 0) {
            for (i = 0; i < N_INTERNAL; i++) {
                telemetry_send(udp_fd, internal_hosts[i], seq, value);
            }
        }
        for (i = 0; i < N_INTERNAL; i++) {
            tcp_result = tcp_probe_http(internal_hosts[i]);
            snprintf(line, sizeof line, "PROBE|ip=%s|rc=%d\n", internal_hosts[i], tcp_result);
            append_log(line);
        }

        /* DNS lookup and HTTP GET to external hosts. */
        for (i = 0; i < N_EXTERNAL; i++) {
            status = http_get_host(external_hosts[i]);
            snprintf(line, sizeof line, "HTTP|host=%s|status=%d\n", external_hosts[i], status);
            append_log(line);
        }

        /* Sensor logging, rotation, and read-back. */
        stats_add(&st, value);
        snprintf(line, sizeof line, "reading=%.2f|seq=%lu|ts=%ld\n", value, seq, elapsed_sec());
        append_log(line);
        rotate_log_if_needed();

        last = readback_last_reading(&count);
        (void)last;

        write_state(seq, missed, &st);

        /* CPU work typical of the task. */
        work = cpu_work();
        (void)work;

        /* Sleep between iterations without overrunning the run window. */
        remain = RUN_SECONDS - elapsed_sec();
        if (remain > 0) {
            ts.tv_sec = remain < LOOP_SLEEP_MAX ? remain : LOOP_SLEEP_MAX;
            ts.tv_nsec = 0;
            nanosleep(&ts, NULL);
        }
    }

    if (udp_fd >= 0) {
        close(udp_fd);
    }

    append_log("STOP|dev=" DEVICE_ID "\n");
    write_state(seq, missed, &st);

    return 0;
}
