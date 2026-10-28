/* sensor_telemetry.c - seed feadd3f4daaf */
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
#define ITER_SLEEP_SEC      5
#define CONNECT_TIMEOUT_MS  800
#define IO_TIMEOUT_MS       800
#define TELEMETRY_PORT      5140
#define LOG_PATH            "/tmp/sensor_latency.log"
#define LOG_PATH_ROTATED    "/tmp/sensor_latency.log.1"
#define STATE_PATH          "/tmp/sensor_state.dat"
#define LOG_ROTATE_BYTES    4096
#define MAX_SAMPLES         64
#define BUF_SIZE            512

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    long count;
    double sum;
    double sumsq;
    double min;
    double max;
} stats_t;

/* ---------- time helpers ---------- */

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

/* ---------- statistics ---------- */

static void stats_add(stats_t *s, double v)
{
    if (s->count == 0 || v < s->min)
        s->min = v;
    if (s->count == 0 || v > s->max)
        s->max = v;
    s->count++;
    s->sum += v;
    s->sumsq += v * v;
}

static double stats_mean(const stats_t *s)
{
    return s->count ? s->sum / s->count : 0.0;
}

static double stats_variance(const stats_t *s)
{
    double m, var;
    if (s->count < 2)
        return 0.0;
    m = stats_mean(s);
    var = s->sumsq / s->count - m * m;
    return var < 0.0 ? 0.0 : var;
}

static void insertion_sort(double *v, int n)
{
    int i, j;
    for (i = 1; i < n; i++) {
        double key = v[i];
        j = i - 1;
        while (j >= 0 && v[j] > key) {
            v[j + 1] = v[j];
            j--;
        }
        v[j + 1] = key;
    }
}

static double median(double *v, int n)
{
    if (n == 0)
        return 0.0;
    insertion_sort(v, n);
    return (n % 2) ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2.0;
}

/* ---------- CPU work ---------- */

static uint32_t adler32(const unsigned char *d, size_t n)
{
    uint32_t a = 1, b = 0;
    size_t i;
    for (i = 0; i < n; i++) {
        a = (a + d[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

/* ---------- networking ---------- */

/* Non-blocking connect bounded by CONNECT_TIMEOUT_MS; returns a blocking
 * socket with SO_RCVTIMEO/SO_SNDTIMEO set, or -1 on failure. */
static int open_tcp(struct in_addr ip, unsigned short port, double *elapsed_ms)
{
    struct sockaddr_in addr;
    struct timeval tv;
    fd_set wfds;
    int fd, flags, rc, err = 0;
    socklen_t len = sizeof(err);
    double t0;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr = ip;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    t0 = now_ms();
    rc = connect(fd, (struct sockaddr *)&addr, sizeof addr);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = CONNECT_TIMEOUT_MS / 1000;
        tv.tv_usec = (CONNECT_TIMEOUT_MS % 1000) * 1000;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0 || err != 0) {
            close(fd);
            return -1;
        }
    }
    if (elapsed_ms)
        *elapsed_ms = now_ms() - t0;

    fcntl(fd, F_SETFL, flags);
    tv.tv_sec = IO_TIMEOUT_MS / 1000;
    tv.tv_usec = (IO_TIMEOUT_MS % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

/* Resolve an IPv4 address. getaddrinfo uses the resolver timeout from
 * /etc/resolv.conf, so this never blocks indefinitely. */
static int resolve_ipv4(const char *host, struct in_addr *out)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;

    *out = ((struct sockaddr_in *)res->ai_addr)->sin_addr;
    freeaddrinfo(res);
    return 0;
}

/* Simple HTTP/1.0 GET. Returns total latency in ms through lat_ms and the
 * status code through status. Returns -1 on any failure. */
static int http_fetch(const char *host, struct in_addr ip, const char *path,
                      double *lat_ms, int *status)
{
    char req[BUF_SIZE], resp[BUF_SIZE];
    int fd, n, len, total = 0;
    double t0, deadline;

    fd = open_tcp(ip, 80, NULL);
    if (fd < 0)
        return -1;

    len = snprintf(req, sizeof req,
                   "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: sensor-agent/1.0\r\n"
                   "Connection: close\r\n\r\n",
                   path, host);

    t0 = now_ms();
    deadline = t0 + 2.0 * IO_TIMEOUT_MS;

    if (send(fd, req, (size_t)len, 0) != len) {
        close(fd);
        return -1;
    }

    while (total < (int)sizeof(resp) - 1 && now_ms() < deadline) {
        n = (int)recv(fd, resp + total, sizeof(resp) - 1 - total, 0);
        if (n <= 0)
            break;
        total += n;
    }
    resp[total] = '\0';
    close(fd);

    if (total == 0)
        return -1;

    if (lat_ms)
        *lat_ms = now_ms() - t0;
    if (status && sscanf(resp, "HTTP/%*s %d", status) != 1)
        *status = 0;
    return 0;
}

/* Fire-and-forget UDP telemetry datagram. */
static void udp_telemetry(struct in_addr ip, int seq, double load)
{
    struct sockaddr_in addr;
    char msg[128];
    int fd, len;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(TELEMETRY_PORT);
    addr.sin_addr = ip;

    len = snprintf(msg, sizeof msg, "seq=%d ts=%ld load=%.2f\n",
                   seq, (long)time(NULL), load);
    sendto(fd, msg, (size_t)len, 0, (struct sockaddr *)&addr, sizeof addr);
    close(fd);
}

/* ---------- file helpers (all paths under /tmp) ---------- */

static void append_log(const char *line)
{
    FILE *fp = fopen(LOG_PATH, "a");
    if (!fp)
        return;
    fputs(line, fp);
    fclose(fp);
}

static void rotate_log_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_PATH_ROTATED);
        rename(LOG_PATH, LOG_PATH_ROTATED);
    }
}

static void save_state(int iter, const stats_t *s)
{
    FILE *fp = fopen(STATE_PATH, "w");
    if (!fp)
        return;
    fprintf(fp, "iter %d\ncount %ld\nmean %.3f\n", iter, s->count, stats_mean(s));
    fclose(fp);
}

static int load_state(void)
{
    FILE *fp = fopen(STATE_PATH, "r");
    int iter = 0;
    if (!fp)
        return 0;
    if (fscanf(fp, "iter %d", &iter) != 1)
        iter = 0;
    fclose(fp);
    return iter;
}

/* ---------- main loop ---------- */

int main(void)
{
    stats_t lat;
    double samples[MAX_SAMPLES];
    double start = now_ms();
    int iter, i, nsamples;
    uint32_t digest = 1;
    char line[256];

    memset(&lat, 0, sizeof lat);
    iter = load_state();

    while ((now_ms() - start) / 1000.0 < RUN_SECONDS) {
        double elapsed, rem;
        unsigned int nap;

        iter++;
        nsamples = 0;

        /* Internal targets: UDP telemetry, TCP probe, HTTP GET */
        for (i = 0; i < 3; i++) {
            struct in_addr ip;
            double conn = -1.0, ms = -1.0;
            int status = 0;

            if (inet_pton(AF_INET, internal_hosts[i], &ip) != 1)
                continue;

            udp_telemetry(ip, iter, stats_mean(&lat));

            {
                int fd = open_tcp(ip, 80, &conn);
                if (fd >= 0)
                    close(fd);
                else
                    conn = -1.0;
            }

            if (http_fetch(internal_hosts[i], ip, "/", &ms, &status) == 0 && ms >= 0.0) {
                stats_add(&lat, ms);
                if (nsamples < MAX_SAMPLES)
                    samples[nsamples++] = ms;
            }

            snprintf(line, sizeof line,
                     "iter=%d target=%s conn=%.2f http=%.2f status=%d\n",
                     iter, internal_hosts[i], conn, ms, status);
            append_log(line);
            digest = adler32((const unsigned char *)line, strlen(line)) ^ digest;
        }

        /* External hosts: DNS lookup, then HTTP GET on port 80 */
        for (i = 0; i < 3; i++) {
            struct in_addr ip;
            double ms = -1.0;
            int status = 0;

            if (resolve_ipv4(external_hosts[i], &ip) != 0) {
                snprintf(line, sizeof line, "iter=%d target=%s dns=fail\n",
                         iter, external_hosts[i]);
                append_log(line);
                continue;
            }

            if (http_fetch(external_hosts[i], ip, "/", &ms, &status) == 0 && ms >= 0.0) {
                stats_add(&lat, ms);
                if (nsamples < MAX_SAMPLES)
                    samples[nsamples++] = ms;
            }

            snprintf(line, sizeof line,
                     "iter=%d target=%s http=%.2f status=%d\n",
                     iter, external_hosts[i], ms, status);
            append_log(line);
            digest = adler32((const unsigned char *)line, strlen(line)) ^ digest;
        }

        /* CPU work: summary statistics and checksum */
        {
            double med = median(samples, nsamples);
            snprintf(line, sizeof line,
                     "iter=%d summary n=%d median=%.2f mean=%.2f var=%.2f digest=%08lx\n",
                     iter, nsamples, med, stats_mean(&lat), stats_variance(&lat),
                     (unsigned long)digest);
            append_log(line);
        }

        rotate_log_if_needed();
        save_state(iter, &lat);

        /* Sleep between iterations without exceeding the total run time */
        elapsed = (now_ms() - start) / 1000.0;
        rem = RUN_SECONDS - elapsed;
        if (rem <= 0.0)
            break;
        nap = rem > ITER_SLEEP_SEC ? ITER_SLEEP_SEC : (unsigned int)rem;
        if (nap == 0)
            nap = 1;
        sleep(nap);
    }

    return 0;
}
