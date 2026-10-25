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
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS        120
#define ITER_SLEEP_SEC     5
#define NET_TIMEOUT_MS     1500
#define HTTP_BUF           512
#define MAX_SAMPLES        64
#define ROTATE_BYTES       4096
#define UDP_TELEMETRY_PORT 9999

#define DATA_DIR           "/tmp/iot_telemetry"
#define READINGS_PATH      DATA_DIR "/readings.log"
#define READINGS_ROT_PATH  DATA_DIR "/readings.log.1"
#define STATE_PATH         DATA_DIR "/state.dat"
#define STATE_TMP_PATH     DATA_DIR "/state.tmp"
#define SUMMARY_PATH       DATA_DIR "/summary.txt"

static const char *internal_hosts[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};

struct stats {
    int n;
    double mean;
    double m2;
    double min;
    double max;
};

static long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    if (ms <= 0)
        return;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static void set_io_timeout(int fd, int ms)
{
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Returns a connected blocking socket with I/O timeouts, or -1. */
static int tcp_connect_timeout(const char *host, const char *port, int timeout_ms)
{
    struct addrinfo hints, *res = NULL, *ai;
    int result_fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai != NULL && result_fd < 0; ai = ai->ai_next) {
        int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        int flags, rc, err = 0;
        socklen_t elen = sizeof err;
        fd_set wfds;
        struct timeval tv;

        if (fd < 0)
            continue;

        flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);

        rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
        if (rc != 0 && errno == EINPROGRESS) {
            FD_ZERO(&wfds);
            FD_SET(fd, &wfds);
            tv.tv_sec = timeout_ms / 1000;
            tv.tv_usec = (timeout_ms % 1000) * 1000;
            if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0) {
                getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
            } else {
                err = ETIMEDOUT;
            }
            rc = (err == 0) ? 0 : -1;
        }

        if (rc == 0) {
            fcntl(fd, F_SETFL, flags);
            set_io_timeout(fd, timeout_ms);
            result_fd = fd;
        } else {
            close(fd);
        }
    }

    freeaddrinfo(res);
    return result_fd;
}

/* Resolves an IPv4 name. Returns elapsed ms, or -1 on failure. */
static long dns_lookup(const char *name, char *ip_out, size_t len)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;
    long t0 = now_ms();
    long elapsed;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(name, NULL, &hints, &res) != 0 || res == NULL)
        return -1;

    sin = (struct sockaddr_in *)res->ai_addr;
    if (inet_ntop(AF_INET, &sin->sin_addr, ip_out, len) == NULL) {
        freeaddrinfo(res);
        return -1;
    }

    elapsed = now_ms() - t0;
    freeaddrinfo(res);
    return elapsed;
}

/* Sends a single HTTP/1.0 GET. Returns elapsed ms until first response bytes, or -1. */
static long http_probe(const char *connect_host, const char *host_hdr,
                       const char *path, int *status_out)
{
    char req[256];
    char buf[HTTP_BUF];
    long t0 = now_ms();
    long elapsed;
    ssize_t got;
    int n, fd, code = 0;

    fd = tcp_connect_timeout(connect_host, "80", NET_TIMEOUT_MS);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: telemetry-probe/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host_hdr);
    if (n <= 0 || (size_t)n >= sizeof req || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    got = recv(fd, buf, sizeof buf - 1, 0);
    elapsed = now_ms() - t0;
    close(fd);

    if (got <= 0)
        return -1;

    buf[got] = '\0';
    if (sscanf(buf, "HTTP/%*s %d", &code) == 1)
        *status_out = code;
    else
        *status_out = 0;

    return elapsed;
}

/* Fire-and-forget UDP telemetry datagram. */
static int udp_send(const char *ip, unsigned short port, const char *msg, size_t len)
{
    struct sockaddr_in sin;
    ssize_t n;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return -1;

    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sin.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    set_io_timeout(fd, NET_TIMEOUT_MS);
    n = sendto(fd, msg, len, 0, (struct sockaddr *)&sin, sizeof sin);
    close(fd);
    return (n == (ssize_t)len) ? 0 : -1;
}

/* Welford running mean and variance. */
static void stats_add(struct stats *s, double x)
{
    double d = x - s->mean;

    s->n++;
    s->mean += d / s->n;
    s->m2 += d * (x - s->mean);
    if (s->n == 1 || x < s->min)
        s->min = x;
    if (s->n == 1 || x > s->max)
        s->max = x;
}

static void ensure_dir(void)
{
    if (mkdir(DATA_DIR, 0700) != 0 && errno != EEXIST) {
        /* Not fatal: later file operations will simply fail quietly. */
    }
}

static void append_line(const char *path, const char *line)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

static long file_size(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0)
        return 0;
    return (long)st.st_size;
}

static void rotate_if_large(void)
{
    if (file_size(READINGS_PATH) > ROTATE_BYTES)
        rename(READINGS_PATH, READINGS_ROT_PATH);
}

static uint32_t fnv_update(uint32_t h, const unsigned char *d, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) {
        h ^= d[i];
        h *= 16777619u;
    }
    return h;
}

static uint32_t checksum_file(const char *path)
{
    unsigned char buf[512];
    uint32_t h = 2166136261u;
    size_t n;
    FILE *f = fopen(path, "rb");

    if (!f)
        return 0;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        h = fnv_update(h, buf, n);
    fclose(f);
    return h;
}

/* Reads back the readings log and returns the mean of valid ext_ms values, or -1. */
static long parse_mean_ext(const char *path)
{
    FILE *f = fopen(path, "r");
    char line[192];
    long sum = 0, ts, ext;
    unsigned seq;
    int n = 0;

    if (!f)
        return -1;

    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "seq=%u ts=%ld ext_ms=%ld", &seq, &ts, &ext) == 3 && ext >= 0) {
            sum += ext;
            n++;
        }
    }

    fclose(f);
    return n ? sum / n : -1;
}

static unsigned load_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned seq = 0;

    if (!f)
        return 0;
    if (fscanf(f, "%u", &seq) != 1)
        seq = 0;
    fclose(f);
    return seq;
}

static void save_state(unsigned seq, uint32_t cks)
{
    FILE *f = fopen(STATE_TMP_PATH, "w");

    if (!f)
        return;
    fprintf(f, "%u %08lx\n", seq, (unsigned long)cks);
    fclose(f);
    rename(STATE_TMP_PATH, STATE_PATH);
}

static long ring_median(const long *ring, int n)
{
    long tmp[MAX_SAMPLES];
    int i, j;

    if (n == 0)
        return -1;

    for (i = 0; i < n; i++)
        tmp[i] = ring[i];

    for (i = 1; i < n; i++) {
        long key = tmp[i];
        j = i - 1;
        while (j >= 0 && tmp[j] > key) {
            tmp[j + 1] = tmp[j];
            j--;
        }
        tmp[j + 1] = key;
    }

    return tmp[n / 2];
}

static void write_summary(const struct stats *s, long median)
{
    char buf[160];
    FILE *f;
    double var = (s->n > 1) ? s->m2 / (s->n - 1) : 0.0;

    snprintf(buf, sizeof buf,
             "n=%d mean=%.2f var=%.2f min=%.0f max=%.0f median=%ld\n",
             s->n, s->mean, var, s->min, s->max, median);

    f = fopen(SUMMARY_PATH, "w");
    if (f) {
        fputs(buf, f);
        fclose(f);
    }
}

int main(void)
{
    unsigned seq;
    long start;
    struct stats ext_stats = {0, 0.0, 0.0, 0.0, 0.0};
    long ring[MAX_SAMPLES];
    int ring_n = 0, ring_pos = 0;
    uint32_t last_cks = 0;

    signal(SIGPIPE, SIG_IGN);
    ensure_dir();
    seq = load_state();
    start = now_ms();

    while (now_ms() - start < RUN_SECONDS * 1000L) {
        long iter_begin = now_ms();
        long ext_sum = 0, dns_sum = 0;
        int ext_ok = 0, dns_ok = 0, int_ok = 0;
        char line[192];
        int i;

        seq++;

        /* Internal targets: UDP telemetry, TCP attempt, HTTP request. */
        for (i = 0; i < 3; i++) {
            char msg[96];
            int code = 0;
            int fd;
            long ms;

            snprintf(msg, sizeof msg, "dev=ow-node-03 seq=%u dst=%s\n",
                     seq, internal_hosts[i]);
            if (udp_send(internal_hosts[i], UDP_TELEMETRY_PORT, msg, strlen(msg)) == 0)
                int_ok++;

            fd = tcp_connect_timeout(internal_hosts[i], "443", NET_TIMEOUT_MS);
            if (fd >= 0) {
                int_ok++;
                close(fd);
            }

            ms = http_probe(internal_hosts[i], internal_hosts[i], "/status", &code);
            if (ms >= 0)
                int_ok++;
        }

        /* External targets: DNS lookup, then HTTP GET on port 80. */
        for (i = 0; i < 3; i++) {
            char ip[INET_ADDRSTRLEN];
            int code = 0;
            long dms, ms;

            dms = dns_lookup(external_hosts[i], ip, sizeof ip);
            if (dms < 0)
                continue;
            dns_sum += dms;
            dns_ok++;

            ms = http_probe(ip, external_hosts[i], "/", &code);
            if (ms >= 0) {
                ext_sum += ms;
                ext_ok++;
                stats_add(&ext_stats, (double)ms);
                ring[ring_pos] = ms;
                ring_pos = (ring_pos + 1) % MAX_SAMPLES;
                if (ring_n < MAX_SAMPLES)
                    ring_n++;
            }
        }

        /* Disk: append a reading, rotate when large. */
        snprintf(line, sizeof line,
                 "seq=%u ts=%ld ext_ms=%ld dns_ms=%ld int_ok=%d\n",
                 seq, (long)time(NULL),
                 ext_ok ? ext_sum / ext_ok : -1L,
                 dns_ok ? dns_sum / dns_ok : -1L,
                 int_ok);
        append_line(READINGS_PATH, line);
        rotate_if_large();

        /* Periodically read back, checksum, and summarise. */
        if (seq % 3 == 0) {
            long mean_ext = parse_mean_ext(READINGS_PATH);
            uint32_t cks = checksum_file(READINGS_PATH);

            last_cks = cks ^ (uint32_t)(mean_ext < 0 ? 0 : mean_ext);
            write_summary(&ext_stats, ring_median(ring, ring_n));
        }

        /* Occasionally delete the rotated log. */
        if (seq % 7 == 0)
            remove(READINGS_ROT_PATH);

        save_state(seq, last_cks);

        /* Sleep for the remainder of the iteration interval, capped by the run deadline. */
        {
            long elapsed_iter = now_ms() - iter_begin;
            long remain = RUN_SECONDS * 1000L - (now_ms() - start);
            long pause = ITER_SLEEP_SEC * 1000L - elapsed_iter;

            if (pause > remain)
                pause = remain;
            sleep_ms(pause);
        }
    }

    save_state(seq, last_cks);
    return 0;
}
