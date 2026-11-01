/* iot_latency_monitor.c
 * Periodic network latency sampler with local telemetry logging.
 * Build: gcc -std=c99 -O2 -Wall -Wextra -o iot_latency_monitor iot_latency_monitor.c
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

#define RUN_SECONDS        120
#define CONNECT_TIMEOUT_S  2
#define IO_TIMEOUT_S       2
#define LOOP_PAUSE_S       5
#define RING_SIZE          64
#define RESP_BUF           1024
#define CPU_BUF            16384
#define UDP_TELEMETRY_PORT 9999
#define ROTATE_BYTES       4096
#define LOG_DIR            "/tmp/iot_probe"
#define LOG_FILE           LOG_DIR "/readings.log"
#define LOG_ROTATED        LOG_DIR "/readings.log.1"
#define STATE_FILE         LOG_DIR "/state.dat"
#define STATE_TMP          LOG_DIR "/state.tmp"
#define DEVICE_SEED        "2dd3a08caa4d"

static const char *const internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *const external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    double dns_ms;
    double http_ms;
    int status;
    uint32_t sum;
} http_result_t;

typedef struct {
    double ring[RING_SIZE];
    unsigned long total;
} stats_t;

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1000000.0;
}

/* ---------- statistics ---------- */

static void stats_add(stats_t *s, double v) {
    s->ring[s->total % RING_SIZE] = v;
    s->total++;
}

static void stats_summary(const stats_t *s, double *min, double *max,
                          double *mean, double *mad) {
    unsigned long n = s->total < RING_SIZE ? s->total : RING_SIZE;
    double sum = 0.0, dev = 0.0;
    unsigned long i;

    *min = *max = *mean = *mad = 0.0;
    if (n == 0) return;

    *min = *max = s->ring[0];
    for (i = 0; i < n; i++) {
        double v = s->ring[i];
        if (v < *min) *min = v;
        if (v > *max) *max = v;
        sum += v;
    }
    *mean = sum / (double)n;
    for (i = 0; i < n; i++) {
        double d = s->ring[i] - *mean;
        dev += d < 0 ? -d : d;
    }
    *mad = dev / (double)n;
}

/* ---------- checksums ---------- */

static void adler_feed(uint32_t *a, uint32_t *b, const unsigned char *d, size_t n) {
    size_t i;
    for (i = 0; i < n; i++) {
        *a = (*a + d[i]) % 65521u;
        *b = (*b + *a) % 65521u;
    }
}

static uint32_t adler32(const unsigned char *d, size_t n) {
    uint32_t a = 1, b = 0;
    adler_feed(&a, &b, d, n);
    return (b << 16) | a;
}

/* ---------- sockets ---------- */

static void set_io_timeouts(int fd) {
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_S;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs) {
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1) {
            int err = 0;
            socklen_t elen = sizeof err;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
            if (err) {
                errno = err;
                rc = -1;
            } else {
                rc = 0;
            }
        } else {
            if (rc == 0)
                errno = ETIMEDOUT;
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    if (rc == 0)
        set_io_timeouts(fd);
    return rc;
}

static int fill_sockaddr(struct sockaddr_in *sa, const char *ip, uint16_t port) {
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

/* TCP connect round-trip to an internal device; returns ms or -1 on failure. */
static double tcp_probe(const char *ip, uint16_t port) {
    struct sockaddr_in sa;
    double t0, dt;
    int fd, rc;

    if (fill_sockaddr(&sa, ip, port) != 0)
        return -1.0;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1.0;

    t0 = now_ms();
    rc = connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT_S);
    dt = now_ms() - t0;
    close(fd);
    return rc == 0 ? dt : -1.0;
}

/* Fire-and-forget UDP telemetry datagram to an internal device. */
static int udp_telemetry(const char *ip, const char *msg, size_t len) {
    struct sockaddr_in sa;
    ssize_t n;
    int fd;

    if (fill_sockaddr(&sa, ip, UDP_TELEMETRY_PORT) != 0)
        return -1;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;

    n = sendto(fd, msg, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return n == (ssize_t)len ? 0 : -1;
}

/* DNS lookup followed by a plain HTTP/1.0 GET on port 80. */
static int http_get(const char *host, http_result_t *r) {
    struct addrinfo hints, *res = NULL, *ai;
    char req[256];
    unsigned char buf[RESP_BUF];
    size_t total = 0;
    ssize_t n;
    double t0;
    int fd = -1, ok = 0;

    memset(r, 0, sizeof *r);
    r->status = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    t0 = now_ms();
    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;
    r->dns_ms = now_ms() - t0;

    snprintf(req, sizeof req,
             "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-probe/1.0\r\n"
             "Connection: close\r\n\r\n", host);

    t0 = now_ms();
    for (ai = res; ai && !ok; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        if (connect_timeout(fd, ai->ai_addr, ai->ai_addrlen, CONNECT_TIMEOUT_S) == 0) {
            ok = 1;
        } else {
            close(fd);
            fd = -1;
        }
    }
    freeaddrinfo(res);
    if (!ok)
        return -1;

    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    while (total < sizeof buf) {
        n = recv(fd, buf + total, sizeof buf - total, 0);
        if (n <= 0)
            break;
        total += (size_t)n;
    }
    r->http_ms = now_ms() - t0;
    close(fd);

    r->sum = adler32(buf, total);
    if (total >= 12 && memcmp(buf, "HTTP/", 5) == 0) {
        int v = 0;
        size_t i;
        for (i = 9; i < 12 && i < total && buf[i] >= '0' && buf[i] <= '9'; i++)
            v = v * 10 + (buf[i] - '0');
        r->status = v;
    }
    return 0;
}

/* ---------- files ---------- */

static void rotate_if_big(void) {
    struct stat st;
    if (stat(LOG_FILE, &st) == 0 && st.st_size > ROTATE_BYTES)
        rename(LOG_FILE, LOG_ROTATED);
}

static int append_log(const char *line) {
    FILE *f = fopen(LOG_FILE, "a");
    if (!f)
        return -1;
    fputs(line, f);
    fclose(f);
    return 0;
}

/* Read the log back and compute a checksum and line count. */
static int read_back(uint32_t *sum, unsigned long *lines) {
    FILE *f = fopen(LOG_FILE, "r");
    unsigned char buf[512];
    uint32_t a = 1, b = 0;
    unsigned long cnt = 0;
    size_t n, i;

    if (!f)
        return -1;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        for (i = 0; i < n; i++)
            if (buf[i] == '\n')
                cnt++;
        adler_feed(&a, &b, buf, n);
    }
    fclose(f);
    *sum = (b << 16) | a;
    *lines = cnt;
    return 0;
}

static unsigned long load_state(void) {
    FILE *f = fopen(STATE_FILE, "r");
    unsigned long it = 0;
    if (!f)
        return 0;
    if (fscanf(f, "iter=%lu", &it) != 1)
        it = 0;
    fclose(f);
    return it;
}

static int save_state(unsigned long iter, unsigned long elapsed_s) {
    FILE *f = fopen(STATE_TMP, "w");
    if (!f)
        return -1;
    fprintf(f, "iter=%lu\nelapsed_s=%lu\nseed=%s\n", iter, elapsed_s, DEVICE_SEED);
    fclose(f);
    return rename(STATE_TMP, STATE_FILE);
}

/* ---------- CPU work ---------- */

static uint32_t cpu_work(uint32_t mix) {
    static unsigned char buf[CPU_BUF];
    uint32_t h = 2166136261u ^ mix;
    size_t i;

    for (i = 0; i < CPU_BUF; i++)
        buf[i] = (unsigned char)(rand() & 0xff);
    for (i = 0; i < CPU_BUF; i++) {
        h ^= buf[i];
        h *= 16777619u;
    }
    return h;
}

/* ---------- main ---------- */

int main(void) {
    stats_t tcp_st, dns_st, http_st;
    double start = now_ms();
    unsigned seed = (unsigned)strtoull(DEVICE_SEED, NULL, 16);
    unsigned long iter, elapsed_s = 0;
    char line[256];

    memset(&tcp_st, 0, sizeof tcp_st);
    memset(&dns_st, 0, sizeof dns_st);
    memset(&http_st, 0, sizeof http_st);

    srand(seed);
    (void)mkdir(LOG_DIR, 0755);
    iter = load_state();

    for (;;) {
        size_t i;
        uint32_t rb_sum = 0, work;
        unsigned long rb_lines = 0;
        double mn, mx, me, md;
        int pause;

        elapsed_s = (unsigned long)((now_ms() - start) / 1000.0);
        if (elapsed_s >= RUN_SECONDS)
            break;
        iter++;

        /* Internal devices: TCP connect RTT and UDP telemetry. */
        for (i = 0; i < N_INTERNAL; i++) {
            double rtt = tcp_probe(internal_hosts[i], 80);

            if (rtt >= 0)
                stats_add(&tcp_st, rtt);

            snprintf(line, sizeof line,
                     "{\"iter\":%lu,\"dev\":\"%s\",\"seed\":\"%s\",\"uptime_s\":%lu}",
                     iter, internal_hosts[i], DEVICE_SEED, elapsed_s);
            udp_telemetry(internal_hosts[i], line, strlen(line));

            snprintf(line, sizeof line, "iter=%lu tcp dev=%s rtt_ms=%.2f\n",
                     iter, internal_hosts[i], rtt);
            append_log(line);
        }

        /* External hosts: DNS lookup then HTTP GET. */
        for (i = 0; i < N_EXTERNAL; i++) {
            http_result_t r;

            if (http_get(external_hosts[i], &r) == 0) {
                stats_add(&dns_st, r.dns_ms);
                stats_add(&http_st, r.http_ms);
                snprintf(line, sizeof line,
                         "iter=%lu http host=%s dns_ms=%.2f http_ms=%.2f status=%d sum=%08lx\n",
                         iter, external_hosts[i], r.dns_ms, r.http_ms, r.status,
                         (unsigned long)r.sum);
            } else {
                snprintf(line, sizeof line, "iter=%lu http host=%s error\n",
                         iter, external_hosts[i]);
            }
            append_log(line);
        }

        /* Housekeeping inside /tmp/iot_probe only. */
        rotate_if_big();
        if (iter % 5 == 0)
            unlink(LOG_ROTATED);

        if (read_back(&rb_sum, &rb_lines) != 0)
            rb_lines = 0;

        work = cpu_work(rb_sum ^ (uint32_t)iter);

        stats_summary(&tcp_st, &mn, &mx, &me, &md);
        printf("iter=%lu t=%lus tcp[min=%.2f max=%.2f mean=%.2f mad=%.2f] "
               "lines=%lu work=%08lx\n",
               iter, elapsed_s, mn, mx, me, md, rb_lines, (unsigned long)work);

        stats_summary(&http_st, &mn, &mx, &me, &md);
        printf("  http[min=%.2f max=%.2f mean=%.2f mad=%.2f]\n", mn, mx, me, md);
        fflush(stdout);

        save_state(iter, elapsed_s);

        /* Sleep between iterations, never past the run window. */
        pause = LOOP_PAUSE_S + (int)(rand() % 2);
        elapsed_s = (unsigned long)((now_ms() - start) / 1000.0);
        if (elapsed_s < RUN_SECONDS) {
            unsigned long left = RUN_SECONDS - elapsed_s;
            sleep((unsigned)(pause < (int)left ? pause : (int)left));
        }
    }

    stats_summary(&dns_st, &i_dummy_min, &i_dummy_max, &i_dummy_mean, &i_dummy_mad);
    save_state(iter, RUN_SECONDS);
    return 0;
}
