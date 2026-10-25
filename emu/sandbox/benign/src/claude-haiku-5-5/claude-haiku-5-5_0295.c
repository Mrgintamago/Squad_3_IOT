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
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS       120
#define ITER_SLEEP_SEC    5
#define IO_TIMEOUT_SEC    2
#define TELEMETRY_PORT    9999
#define SAMPLE_CAP        256
#define LOG_ROTATE_BYTES  4096
#define LOG_PATH          "/tmp/latency_monitor.log"
#define STATE_PATH        "/tmp/latency_monitor.state"
#define SEED_TAG          "465948be7e1a"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

typedef struct {
    unsigned long count;
    unsigned long ok;
    unsigned long failed;
    double min_ms;
    double max_ms;
    double sum_ms;
} stats_t;

static void stats_reset(stats_t *s)
{
    memset(s, 0, sizeof *s);
    s->min_ms = 1e9;
    s->max_ms = 0.0;
}

static void stats_add(stats_t *s, int ok, double ms)
{
    s->count++;
    if (!ok) {
        s->failed++;
        return;
    }
    s->ok++;
    s->sum_ms += ms;
    if (ms < s->min_ms) s->min_ms = ms;
    if (ms > s->max_ms) s->max_ms = ms;
}

static double stats_mean(const stats_t *s)
{
    return s->ok ? s->sum_ms / (double)s->ok : 0.0;
}

static uint32_t fnv1a(const void *data, size_t len, uint32_t h)
{
    const unsigned char *p = data;
    for (size_t i = 0; i < len; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static double now_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec * 1000.0 + tv.tv_usec / 1000.0;
}

/* Non-blocking connect with a bounded wait; returns a blocking socket with
 * send/receive timeouts applied, or -1 on failure. */
static int connect_with_timeout(const struct addrinfo *ai, int timeout_sec)
{
    int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval wait = { timeout_sec, 0 };
        rc = select(fd + 1, NULL, &wfds, NULL, &wait);
        if (rc <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t len = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);

    struct timeval io = { timeout_sec, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
    return fd;
}

/* Plain TCP connection attempt; latency is the time to establish the socket. */
static int tcp_attempt(const char *host, const char *port, double *latency_ms)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0 || !res)
        return 0;

    double t0 = now_ms();
    int fd = connect_with_timeout(res, IO_TIMEOUT_SEC);
    freeaddrinfo(res);
    if (fd < 0)
        return 0;

    *latency_ms = now_ms() - t0;
    close(fd);
    return 1;
}

/* Simple HTTP GET; latency covers resolve, connect, request and first reply. */
static int http_probe(const char *host, double *latency_ms, int *status)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    double t0 = now_ms();
    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res)
        return 0;

    int fd = connect_with_timeout(res, IO_TIMEOUT_SEC);
    freeaddrinfo(res);
    if (fd < 0)
        return 0;

    char req[256];
    snprintf(req, sizeof req,
             "GET / HTTP/1.0\r\n"
             "Host: %s\r\n"
             "User-Agent: latency-monitor/1.0\r\n"
             "Connection: close\r\n\r\n",
             host);

    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return 0;
    }

    char buf[512];
    ssize_t n = recv(fd, buf, sizeof buf - 1, 0);
    close(fd);
    if (n <= 0)
        return 0;

    buf[n] = '\0';
    *latency_ms = now_ms() - t0;
    *status = 0;
    if (sscanf(buf, "HTTP/%*d.%*d %d", status) != 1)
        *status = 0;
    return 1;
}

/* Fire-and-forget UDP telemetry datagram to an internal address. */
static void udp_telemetry(const char *ip, const char *payload)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TELEMETRY_PORT);

    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);

    close(fd);
}

static void append_line(const char *path, const char *line)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

static size_t count_lines(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;

    size_t lines = 0;
    char buf[256];
    while (fgets(buf, sizeof buf, f))
        lines++;
    fclose(f);
    return lines;
}

/* Keep a single previous generation under /tmp only. */
static void rotate_if_needed(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size <= LOG_ROTATE_BYTES)
        return;

    char old[256];
    snprintf(old, sizeof old, "%s.1", path);
    remove(old);
    rename(path, old);
}

static unsigned load_state(void)
{
    unsigned iter = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return 0;
    if (fscanf(f, "iter=%u", &iter) != 1)
        iter = 0;
    fclose(f);
    return iter;
}

static void save_state(unsigned iter, uint32_t checksum)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iter=%u checksum=%08x\n", iter, checksum);
    fclose(f);
}

static void sort_samples(double *a, size_t n)
{
    for (size_t i = 1; i < n; i++) {
        double key = a[i];
        size_t j = i;
        while (j > 0 && a[j - 1] > key) {
            a[j] = a[j - 1];
            j--;
        }
        a[j] = key;
    }
}

static double median_of(const double *src, size_t n)
{
    if (n == 0)
        return 0.0;

    double tmp[SAMPLE_CAP];
    memcpy(tmp, src, n * sizeof(double));
    sort_samples(tmp, n);
    return (n % 2) ? tmp[n / 2] : (tmp[n / 2 - 1] + tmp[n / 2]) / 2.0;
}

int main(void)
{
    uint32_t seed = fnv1a(SEED_TAG, strlen(SEED_TAG), 2166136261u);
    srand(seed);

    time_t start = time(NULL);
    unsigned iter = load_state();
    uint32_t checksum = seed;

    stats_t st;
    stats_reset(&st);

    double samples[SAMPLE_CAP];
    size_t nsamples = 0;

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        iter++;
        char line[256];
        char payload[128];

        /* Internal targets: UDP telemetry, TCP attempt, HTTP request. */
        for (size_t i = 0; i < N_INTERNAL; i++) {
            snprintf(payload, sizeof payload,
                     "telemetry iter=%u host=%s\n", iter, internal_hosts[i]);
            udp_telemetry(internal_hosts[i], payload);

            double ms = 0.0;
            int ok = tcp_attempt(internal_hosts[i], "80", &ms);
            stats_add(&st, ok, ms);
            if (ok) {
                samples[nsamples % SAMPLE_CAP] = ms;
                nsamples++;
            }

            int status = 0;
            ok = http_probe(internal_hosts[i], &ms, &status);
            stats_add(&st, ok && status > 0, ms);
            if (ok) {
                samples[nsamples % SAMPLE_CAP] = ms;
                nsamples++;
            }
        }

        /* External targets: DNS lookup followed by HTTP GET on port 80. */
        for (size_t j = 0; j < N_EXTERNAL; j++) {
            double ms = 0.0;
            int status = 0;
            int ok = http_probe(external_hosts[j], &ms, &status);
            stats_add(&st, ok && status > 0, ms);
            if (ok) {
                samples[nsamples % SAMPLE_CAP] = ms;
                nsamples++;
            }
        }

        /* Lightweight CPU work: summarise and checksum this iteration. */
        size_t window = nsamples < SAMPLE_CAP ? nsamples : SAMPLE_CAP;
        double med = median_of(samples, window);
        double jitter = (double)(rand() % 100) / 1000.0;

        snprintf(line, sizeof line,
                 "iter=%u ok=%lu fail=%lu mean=%.2f min=%.2f max=%.2f median=%.2f\n",
                 iter, st.ok, st.failed, stats_mean(&st),
                 st.ok ? st.min_ms : 0.0, st.max_ms, med + jitter);

        checksum = fnv1a(line, strlen(line), checksum);

        /* Disk activity: append readings, rotate when large, persist state. */
        append_line(LOG_PATH, line);
        rotate_if_needed(LOG_PATH);
        save_state(iter, checksum);

        size_t lines = count_lines(LOG_PATH);
        (void)lines;

        double remaining = RUN_SECONDS - difftime(time(NULL), start);
        if (remaining <= 0)
            break;

        unsigned pause = ITER_SLEEP_SEC;
        if (remaining < pause)
            pause = (unsigned)remaining;
        if (pause > 0)
            sleep(pause);
    }

    printf("latency monitor finished: iterations=%u ok=%lu failed=%lu mean=%.2f ms\n",
           iter, st.ok, st.failed, stats_mean(&st));

    return 0;
}
