/*
 * sensor_telemetry.c
 *
 * Periodic sensor sampling, checksumming and telemetry reporting for an
 * OpenWrt-based gateway. Each iteration samples simulated sensor readings,
 * computes CRC-32 and Fletcher-16 checksums and simple statistics, appends a
 * summary to a rotating log under /tmp, and reports over UDP, TCP and HTTP.
 * All network I/O uses short timeouts and failures are ignored, so the
 * program keeps running without connectivity.
 *
 * Build: $(CC) -std=c99 -O2 -Wall -o sensor_telemetry sensor_telemetry.c
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS         120
#define SAMPLES_PER_ITER    64
#define IO_TIMEOUT_SEC      3
#define CONNECT_TIMEOUT_SEC 3
#define LOG_DIR             "/tmp/sensor_telemetry"
#define LOG_FILE            LOG_DIR "/readings.log"
#define LOG_ROTATED         LOG_DIR "/readings.log.1"
#define STATE_FILE          LOG_DIR "/state.dat"
#define ROTATE_BYTES        4096L
#define TELEMETRY_PORT      9000
#define TCP_PROBE_PORT      8080
#define HTTP_PORT           80

static const uint64_t VARIATION_SEED = 0x7e7977d7a3f8ULL;
static uint64_t rng_state;

static const char *const UDP_TELEMETRY_HOST = "172.50.0.1";
static const char *const TCP_PROBE_HOST     = "172.50.0.2";
static const char *const LAN_HTTP_HOST      = "192.168.1.1";
static const char *const external_hosts[] = {
    "www.google.com", "www.bing.com", "example.com"
};
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

/* ---------- small deterministic PRNG (xorshift64) ---------- */

static uint64_t rng_next(void) {
    uint64_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    rng_state = x;
    return x;
}

static uint32_t rng_range(uint32_t n) {
    return (uint32_t)(rng_next() % n);
}

static long now_monotonic(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec;
}

/* ---------- checksums ---------- */

static uint32_t crc32_buf(const unsigned char *p, size_t n) {
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
    }
    return ~crc;
}

static uint16_t fletcher16_buf(const unsigned char *p, size_t n) {
    uint32_t s1 = 0, s2 = 0;
    size_t i;

    for (i = 0; i < n; i++) {
        s1 = (s1 + p[i]) % 255u;
        s2 = (s2 + s1) % 255u;
    }
    return (uint16_t)((s2 << 8) | s1);
}

/* ---------- sensor simulation and statistics ---------- */

typedef struct {
    int16_t temp_c10;   /* temperature in tenths of a degree C */
    int16_t hum_pct10;  /* relative humidity in tenths of a percent */
} sample_t;

typedef struct {
    double mean_t;
    double var_t;
    int16_t min_t;
    int16_t max_t;
} stats_t;

static void sample_sensors(sample_t *out, size_t n) {
    int16_t t = 215 + (int16_t)rng_range(40);
    int16_t h = 450 + (int16_t)rng_range(100);
    size_t i;

    for (i = 0; i < n; i++) {
        t += (int16_t)rng_range(5) - 2;
        h += (int16_t)rng_range(7) - 3;
        out[i].temp_c10 = t;
        out[i].hum_pct10 = h;
    }
}

static void compute_stats(const sample_t *s, size_t n, stats_t *st) {
    double sum = 0.0, sq = 0.0;
    size_t i;

    st->min_t = s[0].temp_c10;
    st->max_t = s[0].temp_c10;
    for (i = 0; i < n; i++) {
        double v = s[i].temp_c10 / 10.0;
        sum += v;
        sq += v * v;
        if (s[i].temp_c10 < st->min_t) st->min_t = s[i].temp_c10;
        if (s[i].temp_c10 > st->max_t) st->max_t = s[i].temp_c10;
    }
    st->mean_t = sum / (double)n;
    st->var_t = sq / (double)n - st->mean_t * st->mean_t;
    if (st->var_t < 0.0) st->var_t = 0.0;
}

/* ---------- local log, state and rotation (under /tmp only) ---------- */

typedef struct {
    unsigned long iteration;
    unsigned long last_crc;
} state_t;

static void ensure_log_dir(void) {
    if (mkdir(LOG_DIR, 0755) != 0 && errno != EEXIST) {
        /* ignored: logging is best effort */
    }
}

static long file_size(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return 0;
    return (long)st.st_size;
}

static void rotate_log_if_needed(void) {
    if (file_size(LOG_FILE) < ROTATE_BYTES) return;
    rename(LOG_FILE, LOG_ROTATED);  /* keep one previous generation */
}

static void prune_rotated(void) {
    /* occasionally drop the previous generation to keep /tmp small */
    if (rng_range(4) == 0)
        remove(LOG_ROTATED);
}

static void append_line(const char *line) {
    FILE *f = fopen(LOG_FILE, "a");
    if (!f) return;
    fputs(line, f);
    fclose(f);
}

/* Reads the log back and returns the number of parsed lines and their mean. */
static int read_back_summary(double *avg_mean_out) {
    FILE *f = fopen(LOG_FILE, "r");
    char buf[200];
    double total = 0.0;
    int count = 0;

    *avg_mean_out = 0.0;
    if (!f) return 0;

    while (fgets(buf, sizeof buf, f)) {
        long ts;
        double mean, var;
        unsigned long crc;
        unsigned int f16;

        if (sscanf(buf, "%ld mean=%lf var=%lf crc=%lx f16=%x",
                   &ts, &mean, &var, &crc, &f16) == 5) {
            total += mean;
            count++;
        }
    }
    fclose(f);

    if (count > 0)
        *avg_mean_out = total / (double)count;
    return count;
}

static void save_state(const state_t *st) {
    FILE *f = fopen(STATE_FILE, "w");
    if (!f) return;
    fprintf(f, "%lu %08lx\n", st->iteration, st->last_crc);
    fclose(f);
}

static int load_state(state_t *st) {
    FILE *f = fopen(STATE_FILE, "r");
    int ok;

    if (!f) return 0;
    ok = fscanf(f, "%lu %lx", &st->iteration, &st->last_crc) == 2;
    fclose(f);
    return ok;
}

/* ---------- networking (short timeouts, failures ignored) ---------- */

static int make_nonblocking_connect(int fd, const struct sockaddr *sa,
                                    socklen_t len, int secs) {
    int flags = fcntl(fd, F_GETFL, 0);
    int rc = -1, err = 0;
    socklen_t el = sizeof err;
    fd_set wfds;
    struct timeval tv;

    if (flags < 0) return -1;
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc != 0 && errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = (err == 0) ? 0 : -1;
        } else {
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);  /* restore blocking mode */
    return (rc == 0) ? 0 : -1;
}

static void set_io_timeouts(int fd, int secs) {
    struct timeval tv;
    tv.tv_sec = secs;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int tcp_connect_ipv4(const char *ip, unsigned short port) {
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0) return -1;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1 ||
        make_nonblocking_connect(fd, (const struct sockaddr *)&sa, sizeof sa,
                                 CONNECT_TIMEOUT_SEC) != 0) {
        close(fd);
        return -1;
    }
    set_io_timeouts(fd, IO_TIMEOUT_SEC);
    return fd;
}

static int http_get(int fd, const char *host, const char *path) {
    char req[256];
    char resp[512];
    long total = 0;
    int len, n, sent = 0;

    len = snprintf(req, sizeof req,
                   "GET %s HTTP/1.0\r\nHost: %s\r\n"
                   "User-Agent: sensor-telemetry/1.0\r\n"
                   "Connection: close\r\n\r\n",
                   path, host);
    if (len < 0 || (size_t)len >= sizeof req) return -1;

    while (sent < len) {
        n = (int)send(fd, req + sent, (size_t)(len - sent), 0);
        if (n <= 0) return -1;
        sent += n;
    }

    while ((n = (int)recv(fd, resp, sizeof resp, 0)) > 0) {
        total += n;
        if (total > 8192) break;  /* a status line and headers are enough */
    }
    return total > 0 ? 0 : -1;
}

static int http_fetch_host(const char *host) {
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1, rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL) return -1;  /* no DNS: ignore quietly */

    for (ai = res; ai != NULL && fd < 0; ai = ai->ai_next) {
        int s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s < 0) continue;
        if (make_nonblocking_connect(s, ai->ai_addr, ai->ai_addrlen,
                                     CONNECT_TIMEOUT_SEC) == 0) {
            set_io_timeouts(s, IO_TIMEOUT_SEC);
            fd = s;
        } else {
            close(s);
        }
    }
    freeaddrinfo(res);

    if (fd < 0) return -1;
    rc = http_get(fd, host, "/");
    close(fd);
    return rc;
}

static void send_udp_report(const char *ip, unsigned short port,
                            const char *msg, size_t n) {
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0) return;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        set_io_timeouts(fd, IO_TIMEOUT_SEC);
        sendto(fd, msg, n, 0, (const struct sockaddr *)&sa, sizeof sa);
    }
    close(fd);
}

static void probe_tcp(const char *ip, unsigned short port) {
    int fd = tcp_connect_ipv4(ip, port);
    if (fd >= 0) close(fd);  /* connection attempt only, no payload */
}

static void http_internal(const char *ip, const char *path) {
    int fd = tcp_connect_ipv4(ip, HTTP_PORT);
    if (fd < 0) return;
    http_get(fd, ip, path);
    close(fd);
}

/* ---------- main loop ---------- */

int main(void) {
    state_t st;
    sample_t samples[SAMPLES_PER_ITER];
    stats_t stats;
    char line[200];
    char summary[160];
    unsigned long iter;
    unsigned long crc;
    uint16_t f16;
    double avg_mean = 0.0;
    long start, now, remaining;
    unsigned int sleep_for;

    signal(SIGPIPE, SIG_IGN);  /* a closed socket must not kill the process */
    rng_state = VARIATION_SEED;
    ensure_log_dir();

    memset(&st, 0, sizeof st);
    load_state(&st);  /* resume the iteration counter if a state file exists */
    start = now_monotonic();

    for (;;) {
        now = now_monotonic();
        if (now - start >= RUN_SECONDS) break;

        iter = ++st.iteration;

        /* sample, checksum and summarise */
        sample_sensors(samples, SAMPLES_PER_ITER);
        compute_stats(samples, SAMPLES_PER_ITER, &stats);
        crc = crc32_buf((const unsigned char *)samples, sizeof samples);
        f16 = fletcher16_buf((const unsigned char *)samples, sizeof samples);

        snprintf(line, sizeof line,
                 "%ld mean=%.2f var=%.3f crc=%08lx f16=%04x\n",
                 (long)time(NULL), stats.mean_t, stats.var_t,
                 crc, (unsigned int)f16);

        /* local storage: append, rotate, prune, read back */
        rotate_log_if_needed();
        append_line(line);
        prune_rotated();
        read_back_summary(&avg_mean);

        /* telemetry and connectivity checks */
        snprintf(summary, sizeof summary,
                 "iter=%lu mean=%.2f avg=%.2f crc=%08lx",
                 iter, stats.mean_t, avg_mean, crc);
        send_udp_report(UDP_TELEMETRY_HOST, TELEMETRY_PORT,
                        summary, strlen(summary));
        probe_tcp(TCP_PROBE_HOST, TCP_PROBE_PORT);
        if (iter % 3 == 0)
            http_internal(LAN_HTTP_HOST, "/status");
        http_fetch_host(external_hosts[rng_range((uint32_t)N_EXTERNAL)]);

        /* persist state */
        st.last_crc = crc;
        save_state(&st);

        /* sleep between iterations, never past the total run budget */
        remaining = RUN_SECONDS - (now_monotonic() - start);
        if (remaining <= 0) break;
        sleep_for = 2u + rng_range(3);  /* 2..4 seconds */
        if ((long)sleep_for > remaining)
            sleep_for = (unsigned int)remaining;
        sleep(sleep_for);
    }

    return 0;
}
