/* sensor_monitor.c - periodic network latency and telemetry logger (OpenWrt, musl) */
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

#define RUN_SECONDS         120
#define LOOP_SLEEP_SEC      5
#define IO_TIMEOUT_MS       1500
#define CONNECT_TIMEOUT_MS  1500
#define HTTP_PORT           80
#define TELEMETRY_PORT      5005
#define MAX_SAMPLES         16
#define LOG_ROTATE_BYTES    4096
#define LOG_PATH            "/tmp/latency.log"
#define READINGS_PATH       "/tmp/readings.csv"
#define STATE_PATH          "/tmp/latency_state.txt"
#define SEED                0x833a50f70de3ULL

static const char *internal_hosts[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

struct stats {
    long n;
    double sum;
    double sumsq;
    double min;
    double max;
};

static void stats_add(struct stats *s, double v)
{
    if (s->n == 0 || v < s->min) s->min = v;
    if (s->n == 0 || v > s->max) s->max = v;
    s->n++;
    s->sum += v;
    s->sumsq += v * v;
}

static double stats_mean(const struct stats *s)
{
    return s->n ? s->sum / (double)s->n : 0.0;
}

static double stats_var(const struct stats *s)
{
    if (s->n < 2) return 0.0;
    double m = stats_mean(s);
    return s->sumsq / (double)s->n - m * m;
}

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1000000.0;
}

static void set_io_timeout(int fd, int ms)
{
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Connect with a bounded wait. Returns 0 on success, -1 on failure. */
static int connect_bounded(int fd, const struct sockaddr *sa, socklen_t len, int ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) return -1;

    int rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        fcntl(fd, F_SETFL, flags);
        return -1;
    }
    if (rc < 0) {
        fd_set wfds;
        struct timeval tv;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
        int err = 0;
        socklen_t el = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return 0;
}

static int make_addr(const char *ip, int port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons((uint16_t)port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static int resolve_ipv4(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL) return -1;
    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

/* Fire a small UDP telemetry datagram. */
static int send_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    if (make_addr(ip, TELEMETRY_PORT, &sa) < 0) return -1;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    set_io_timeout(fd, IO_TIMEOUT_MS);

    ssize_t n = sendto(fd, payload, strlen(payload), 0,
                       (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return n < 0 ? -1 : 0;
}

/* TCP connect latency in ms, or -1 on failure. */
static double tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    if (make_addr(ip, port, &sa) < 0) return -1.0;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1.0;

    double t0 = now_ms();
    int rc = connect_bounded(fd, (struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT_MS);
    double dt = now_ms() - t0;
    close(fd);
    return rc == 0 ? dt : -1.0;
}

/* Simple HTTP GET. Returns time-to-first-byte in ms, or -1 on failure. */
static double http_get(const char *host, size_t *bytes_out)
{
    struct sockaddr_in sa;
    char req[256];
    char buf[512];
    long total = 0;
    double ttfb = -1.0;
    int first = 1;

    *bytes_out = 0;
    if (resolve_ipv4(host, &sa) < 0) return -1.0;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1.0;
    set_io_timeout(fd, IO_TIMEOUT_MS);

    double t0 = now_ms();
    if (connect_bounded(fd, (struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT_MS) < 0) {
        close(fd);
        return -1.0;
    }

    int len = snprintf(req, sizeof req,
                       "GET / HTTP/1.1\r\nHost: %s\r\n"
                       "User-Agent: sensor-monitor/1.0\r\n"
                       "Connection: close\r\n\r\n", host);
    if (len <= 0 || send(fd, req, (size_t)len, 0) < 0) {
        close(fd);
        return -1.0;
    }

    for (;;) {
        ssize_t n = recv(fd, buf, sizeof buf, 0);
        if (n <= 0) break;
        if (first) {
            ttfb = now_ms() - t0;
            first = 0;
        }
        total += n;
        if (total > 65536) break;
    }
    close(fd);

    *bytes_out = (size_t)total;
    return total > 0 ? ttfb : -1.0;
}

static void append_line(const char *path, const char *line)
{
    FILE *f = fopen(path, "a");
    if (!f) return;
    fputs(line, f);
    fputc('\n', f);
    fclose(f);
}

static void rotate_if_large(const char *path)
{
    struct stat st;
    if (stat(path, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        char old[128];
        snprintf(old, sizeof old, "%s.1", path);
        rename(path, old);
    }
}

/* Parse "ts,target,kind,latency" rows and accumulate latency statistics. */
static void summarize_readings(const char *path, struct stats *s)
{
    char line[256];
    FILE *f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        char *comma = strrchr(line, ',');
        if (!comma) continue;
        double v = strtod(comma + 1, NULL);
        if (v >= 0.0) stats_add(s, v);
    }
    fclose(f);
}

/* FNV-1a checksum over the readings file. */
static uint32_t file_checksum(const char *path)
{
    uint32_t h = 2166136261u;
    int c;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    while ((c = fgetc(f)) != EOF) {
        h ^= (uint32_t)(uint8_t)c;
        h *= 16777619u;
    }
    fclose(f);
    return h;
}

static double moving_average(const double *x, int n, int w)
{
    double acc = 0.0;
    if (n <= 0) return 0.0;
    for (int i = 0; i < n; i++) {
        double s = 0.0;
        int c = 0;
        for (int j = i - w + 1; j <= i; j++) {
            if (j >= 0) {
                s += x[j];
                c++;
            }
        }
        acc += s / (double)c;
    }
    return acc / (double)n;
}

static void write_state(int iter, const struct stats *s, uint32_t cs, double smooth)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) return;
    fprintf(f,
            "iter=%d\ncount=%ld\nmean_ms=%.3f\nvar=%.3f\n"
            "min_ms=%.3f\nmax_ms=%.3f\nsmooth_ms=%.3f\nchecksum=%08lx\n",
            iter, s->n, stats_mean(s), stats_var(s),
            s->min, s->max, smooth, (unsigned long)cs);
    fclose(f);
}

int main(void)
{
    struct stats summary;
    time_t start;
    int iter = 0;

    srand((unsigned)(SEED ^ (SEED >> 32)));
    start = time(NULL);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        time_t ts = time(NULL);
        char line[256];
        double samples[MAX_SAMPLES];
        int ns = 0;
        double smooth;
        uint32_t cs;

        iter++;

        /* Internal targets: UDP telemetry, TCP connect probe, simple HTTP request */
        for (size_t i = 0; i < N_INTERNAL; i++) {
            char payload[128];
            size_t bytes = 0;
            double lat;

            snprintf(payload, sizeof payload,
                     "{\"dev\":\"gw-%u\",\"iter\":%d,\"seq\":%d}",
                     (unsigned)i, iter, rand() % 10000);
            send_telemetry(internal_hosts[i], payload);

            lat = tcp_probe(internal_hosts[i], HTTP_PORT);
            snprintf(line, sizeof line, "%ld,%s,tcp,%.3f",
                     (long)ts, internal_hosts[i], lat);
            append_line(READINGS_PATH, line);
            if (lat >= 0.0 && ns < MAX_SAMPLES) samples[ns++] = lat;

            lat = http_get(internal_hosts[i], &bytes);
            snprintf(line, sizeof line, "%ld,%s,http,%.3f",
                     (long)ts, internal_hosts[i], lat);
            append_line(READINGS_PATH, line);
            if (lat >= 0.0 && ns < MAX_SAMPLES) samples[ns++] = lat;
        }

        /* External hosts: DNS resolution followed by HTTP GET on port 80 */
        for (size_t i = 0; i < N_EXTERNAL; i++) {
            size_t bytes = 0;
            double lat = http_get(external_hosts[i], &bytes);
            snprintf(line, sizeof line, "%ld,%s,http,%.3f",
                     (long)ts, external_hosts[i], lat);
            append_line(READINGS_PATH, line);
            if (lat >= 0.0 && ns < MAX_SAMPLES) samples[ns++] = lat;
        }

        /* CPU work: smoothing of this round's samples */
        smooth = moving_average(samples, ns, 3);

        /* Disk work: rotate, read back and parse, checksum, persist state */
        rotate_if_large(LOG_PATH);
        rotate_if_large(READINGS_PATH);

        memset(&summary, 0, sizeof summary);
        summarize_readings(READINGS_PATH, &summary);
        cs = file_checksum(READINGS_PATH);

        snprintf(line, sizeof line,
                 "%ld iter=%d samples=%d mean=%.3f smooth=%.3f crc=%08lx",
                 (long)ts, iter, ns, stats_mean(&summary), smooth,
                 (unsigned long)cs);
        append_line(LOG_PATH, line);
        write_state(iter, &summary, cs, smooth);

        if (iter % 6 == 0) {
            remove(READINGS_PATH ".1");
        }

        if (difftime(time(NULL), start) >= RUN_SECONDS) break;
        sleep(LOOP_SLEEP_SEC + (unsigned)(rand() % 2));
    }

    return 0;
}
