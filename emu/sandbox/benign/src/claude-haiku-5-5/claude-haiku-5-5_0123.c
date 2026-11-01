#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>

#define RUN_SECONDS     120
#define SEED_TEXT       "77cd12917f3b"
#define STATE_PATH      "/tmp/iot_state.dat"
#define LOG_PATH        "/tmp/iot_readings.log"
#define LOG_BACKUP      "/tmp/iot_readings.log.1"
#define BATCH_PATH      "/tmp/iot_batch.txt"
#define ROTATE_BYTES    4096
#define IO_TIMEOUT_SEC  2
#define BATCH_MAX       16
#define MSG_MAX         128
#define RING_N          32
#define HTTP_BUF        512

static const char *INTERNAL_HOSTS[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };

static char batch[BATCH_MAX][MSG_MAX];
static int batch_len = 0;
static uint32_t rng_state = 1;

struct log_stats {
    unsigned count;
    double mean;
    double min;
    double max;
    uint32_t cksum;
};

/* ---------- small helpers ---------- */

static uint32_t fnv_update(uint32_t h, const void *data, size_t len)
{
    const unsigned char *p = data;
    for (size_t i = 0; i < len; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static uint32_t next_rand(void)
{
    rng_state = rng_state * 1103515245u + 12345u;
    return (rng_state >> 16) & 0x7fff;
}

static double now_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void sleep_ms(long ms)
{
    struct timespec req;
    if (ms <= 0)
        return;
    req.tv_sec = ms / 1000;
    req.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&req, NULL);
}

static double median_of(const double *v, int n)
{
    double tmp[RING_N];
    if (n <= 0)
        return 0.0;
    memcpy(tmp, v, (size_t)n * sizeof *v);
    for (int i = 1; i < n; i++) {
        double k = tmp[i];
        int j = i - 1;
        while (j >= 0 && tmp[j] > k) {
            tmp[j + 1] = tmp[j];
            j--;
        }
        tmp[j + 1] = k;
    }
    return tmp[n / 2];
}

/* ---------- networking ---------- */

static void set_blocking(int fd, int blocking)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return;
    if (blocking)
        fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
    else
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static void set_io_timeout(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Non-blocking connect bounded by timeout_sec. Returns fd or -1. */
static int connect_timeout(const char *host, const char *port, int timeout_sec)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        int s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        int connected = 0;

        if (s < 0)
            continue;

        set_blocking(s, 0);
        if (connect(s, ai->ai_addr, ai->ai_addrlen) == 0) {
            connected = 1;
        } else if (errno == EINPROGRESS) {
            fd_set wfds;
            struct timeval tv;
            int err = 0;
            socklen_t el = sizeof err;

            tv.tv_sec = timeout_sec;
            tv.tv_usec = 0;
            FD_ZERO(&wfds);
            FD_SET(s, &wfds);

            if (select(s + 1, NULL, &wfds, NULL, &tv) > 0 &&
                getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &el) == 0 &&
                err == 0) {
                connected = 1;
            }
        }

        if (connected) {
            set_blocking(s, 1);
            fd = s;
            break;
        }
        close(s);
    }

    freeaddrinfo(res);
    return fd;
}

/* Resolve an IPv4 address for host. Returns 1 on success. */
static int resolve_host(const char *host, char *ip_out, size_t len)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;
    int ok = 0;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, NULL, &hints, &res) != 0 || res == NULL)
        return 0;

    sin = (struct sockaddr_in *)res->ai_addr;
    if (inet_ntop(AF_INET, &sin->sin_addr, ip_out, (socklen_t)len) != NULL)
        ok = 1;

    freeaddrinfo(res);
    return ok;
}

/* Simple HTTP/1.0 GET. Returns status code or -1. */
static int http_get(const char *ip, const char *host_hdr, const char *path)
{
    char req[256], resp[HTTP_BUF];
    int status = -1;
    int n, fd;
    ssize_t got;

    fd = connect_timeout(ip, "80", IO_TIMEOUT_SEC);
    if (fd < 0)
        return -1;

    set_io_timeout(fd);

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\n"
                 "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                 path, host_hdr);

    if (n > 0 && (size_t)n < sizeof req && send(fd, req, (size_t)n, 0) == n) {
        got = recv(fd, resp, sizeof resp - 1, 0);
        if (got > 0) {
            resp[got] = '\0';
            if (sscanf(resp, "HTTP/%*s %d", &status) != 1)
                status = -1;
        }
    }

    close(fd);
    return status;
}

static void udp_send(const char *ip, uint16_t port, const char *payload, size_t len)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, payload, len, 0, (struct sockaddr *)&sa, sizeof sa);

    close(fd);
}

static void tcp_probe(const char *ip, const char *port)
{
    int fd = connect_timeout(ip, port, IO_TIMEOUT_SEC);
    if (fd >= 0)
        close(fd);
}

/* ---------- files ---------- */

static void append_file(const char *path, const char *data, size_t len)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    fwrite(data, 1, len, f);
    fclose(f);
}

static void rotate_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > ROTATE_BYTES) {
        remove(LOG_BACKUP);
        rename(LOG_PATH, LOG_BACKUP);
    }
}

static void append_reading(double value, uint32_t seq)
{
    FILE *f;

    rotate_if_needed();
    f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "ts=%ld value=%.3f seq=%u\n", (long)time(NULL), value, seq);
    fclose(f);
}

/* Read the log back and compute simple statistics plus a checksum. */
static void summarize_log(struct log_stats *st)
{
    FILE *f = fopen(LOG_PATH, "r");
    char line[128];

    memset(st, 0, sizeof *st);
    st->cksum = 2166136261u;
    st->min = 1e9;
    st->max = -1e9;

    if (!f)
        return;

    {
        double sum = 0.0;
        while (fgets(line, sizeof line, f)) {
            double v;
            if (sscanf(line, "ts=%*f value=%lf", &v) == 1) {
                sum += v;
                st->count++;
                if (v < st->min)
                    st->min = v;
                if (v > st->max)
                    st->max = v;
            }
            st->cksum = fnv_update(st->cksum, line, strlen(line));
        }
        st->mean = st->count ? sum / st->count : 0.0;
    }

    fclose(f);
}

static void load_state(uint32_t *iter, uint32_t *cksum)
{
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return;
    if (fscanf(f, "%u %u", iter, cksum) != 2) {
        *iter = 0;
        *cksum = 0;
    }
    fclose(f);
}

static void save_state(uint32_t iter, uint32_t cksum)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "%u %u\n", iter, cksum);
    fclose(f);
}

/* ---------- batching ---------- */

static void flush_batch(void)
{
    char out[BATCH_MAX * MSG_MAX];
    size_t off = 0;

    if (batch_len == 0)
        return;

    for (int i = 0; i < batch_len; i++) {
        int n = snprintf(out + off, sizeof out - off, "%s\n", batch[i]);
        if (n > 0 && (size_t)n < sizeof out - off)
            off += (size_t)n;
    }

    append_file(BATCH_PATH, out, off);
    udp_send(INTERNAL_HOSTS[0], 5683, out, off);
    batch_len = 0;
}

static void enqueue(const char *msg)
{
    if (batch_len == BATCH_MAX)
        flush_batch();
    snprintf(batch[batch_len], MSG_MAX, "%s", msg);
    batch_len++;
}

/* ---------- main ---------- */

int main(void)
{
    double start = now_sec();
    uint32_t iter = 0, last_cksum = 0;
    double ring[RING_N];
    int ring_n = 0, ring_pos = 0;
    size_t ext_idx = 0;

    rng_state = fnv_update(2166136261u, SEED_TEXT, strlen(SEED_TEXT));
    load_state(&iter, &last_cksum);

    for (;;) {
        struct log_stats st;
        char msg[MSG_MAX];
        double value, median;
        long wait_ms;
        double remaining;

        if (now_sec() - start >= RUN_SECONDS)
            break;

        iter++;

        /* Simulated sensor reading and rolling median (CPU work). */
        value = 20.0 + (double)(next_rand() % 1000) / 100.0;
        ring[ring_pos] = value;
        ring_pos = (ring_pos + 1) % RING_N;
        if (ring_n < RING_N)
            ring_n++;
        median = median_of(ring, ring_n);

        append_reading(value, iter);

        snprintf(msg, sizeof msg, "device/telemetry/temp %.2f seq=%u", value, iter);
        enqueue(msg);

        /* Per-iteration UDP telemetry to an internal collector. */
        udp_send(INTERNAL_HOSTS[0], 5683, msg, strlen(msg));

        if (iter % 3 == 0)
            tcp_probe(INTERNAL_HOSTS[1], "1883");

        if (iter % 4 == 0)
            http_get(INTERNAL_HOSTS[2], INTERNAL_HOSTS[2], "/status");

        if (iter % 6 == 0) {
            char ip[INET_ADDRSTRLEN];
            const char *name = EXTERNAL_HOSTS[ext_idx];
            ext_idx = (ext_idx + 1) % (sizeof EXTERNAL_HOSTS / sizeof EXTERNAL_HOSTS[0]);
            if (resolve_host(name, ip, sizeof ip))
                http_get(ip, name, "/");
        }

        if (iter % 5 == 0) {
            summarize_log(&st);
            last_cksum = st.cksum;
            snprintf(msg, sizeof msg,
                     "device/stats n=%u mean=%.2f min=%.2f max=%.2f med=%.2f",
                     st.count, st.mean, st.min, st.max, median);
            enqueue(msg);
            flush_batch();
        }

        save_state(iter, last_cksum);

        /* Sleep with jitter, never past the total run budget. */
        wait_ms = 1500 + (long)(next_rand() % 1000);
        remaining = RUN_SECONDS - (now_sec() - start);
        if (remaining <= 0.0)
            break;
        if ((double)wait_ms / 1000.0 > remaining)
            wait_ms = (long)(remaining * 1000.0);
        sleep_ms(wait_ms);
    }

    flush_batch();
    save_state(iter, last_cksum);
    remove(LOG_BACKUP);

    return 0;
}
