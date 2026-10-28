/*
 * telemetry_agent.c - batching telemetry agent for an OpenWrt IoT node.
 * Buffers MQTT-style "topic|value" messages, flushes them in batches to a
 * local log under /tmp, reports to gateway and cloud endpoints, and keeps
 * a small state file. Build: gcc -std=c99 -O2 -o telemetry_agent telemetry_agent.c
 */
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

#define RUN_SECONDS      120
#define VARIATION_SEED   0x01bbee838d59ULL
#define BATCH_MAX        16
#define MSG_MAX          128
#define LOG_PATH         "/tmp/telemetry_batch.log"
#define LOG_ROT_PATH     "/tmp/telemetry_batch.log.1"
#define STATE_PATH       "/tmp/telemetry_state.dat"
#define LOG_ROTATE_BYTES 4096
#define NET_TIMEOUT_MS   1500
#define READ_CAP         512
#define HTTP_READ_LIMIT  4096

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static uint64_t rng_state = VARIATION_SEED;

typedef struct {
    char msgs[BATCH_MAX][MSG_MAX];
    unsigned count;
} batch_t;

typedef struct {
    unsigned long n;
    double mean;
    double m2;
} running_t;

typedef struct {
    unsigned iteration;
    unsigned messages_sent;
    unsigned rotations;
    uint32_t last_checksum;
    double mean_value;
} state_t;

/* ---------- small helpers ---------- */

static uint64_t rng_next(void) {
    uint64_t x = rng_state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng_state = x;
    return x * 2685821657736338717ULL;
}

static unsigned rng_range(unsigned lo, unsigned hi) {
    return lo + (unsigned)(rng_next() % (uint64_t)(hi - lo + 1));
}

static double mono_seconds(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void sleep_ms(unsigned ms) {
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static void running_add(running_t *r, double x) {
    double d;
    r->n++;
    d = x - r->mean;
    r->mean += d / (double)r->n;
    r->m2 += d * (x - r->mean);
}

/* ---------- state file ---------- */

static void state_load(state_t *st) {
    FILE *f;
    memset(st, 0, sizeof *st);
    f = fopen(STATE_PATH, "r");
    if (!f) return;
    if (fscanf(f, "iteration=%u sent=%u rotations=%u checksum=%x mean=%lf",
               &st->iteration, &st->messages_sent, &st->rotations,
               &st->last_checksum, &st->mean_value) != 5)
        memset(st, 0, sizeof *st);
    fclose(f);
}

static void state_save(const state_t *st) {
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) return;
    fprintf(f, "iteration=%u sent=%u rotations=%u checksum=%08x mean=%.3f\n",
            st->iteration, st->messages_sent, st->rotations,
            st->last_checksum, st->mean_value);
    fclose(f);
}

/* ---------- batching, logging, CPU work ---------- */

static void batch_fill(batch_t *b) {
    static const char *topics[] = {
        "sensor/temp", "sensor/humidity", "sensor/pressure", "device/heartbeat"
    };
    unsigned n = rng_range(4, BATCH_MAX);
    unsigned i, t, raw;

    b->count = 0;
    for (i = 0; i < n; i++) {
        t = rng_range(0, 3);
        raw = rng_range(1500, 3500);
        snprintf(b->msgs[b->count], MSG_MAX, "%s|%u.%02u",
                 topics[t], raw / 100, raw % 100);
        b->count++;
    }
}

/* Append the batch to the log, then read the file back and checksum it (FNV-1a). */
static uint32_t batch_flush(const batch_t *b) {
    FILE *f;
    char line[MSG_MAX];
    uint32_t csum = 2166136261u;
    unsigned i;
    char *p;

    f = fopen(LOG_PATH, "a");
    if (!f) return 0;
    for (i = 0; i < b->count; i++)
        fprintf(f, "%s\n", b->msgs[i]);
    fclose(f);

    f = fopen(LOG_PATH, "r");
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        for (p = line; *p; p++)
            csum = (csum ^ (unsigned char)*p) * 16777619u;
    }
    fclose(f);
    return csum;
}

/* Parse the values of the batch just built and fold them into running stats. */
static void batch_parse(const batch_t *b, running_t *stats) {
    unsigned i;
    const char *bar;

    for (i = 0; i < b->count; i++) {
        bar = strchr(b->msgs[i], '|');
        if (bar)
            running_add(stats, strtod(bar + 1, NULL));
    }
}

static long file_size(const char *path) {
    struct stat sb;
    if (stat(path, &sb) != 0) return -1;
    return (long)sb.st_size;
}

static void log_rotate_if_needed(state_t *st) {
    if (file_size(LOG_PATH) < LOG_ROTATE_BYTES) return;
    remove(LOG_ROT_PATH);
    if (rename(LOG_PATH, LOG_ROT_PATH) == 0)
        st->rotations++;
    if (rng_range(0, 4) == 0)
        remove(LOG_ROT_PATH);
}

/* ---------- networking (all operations time out) ---------- */

static int resolve_ipv4(const char *host, struct sockaddr_in *out) {
    struct addrinfo hints;
    struct addrinfo *res = NULL;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || res == NULL)
        return -1;
    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

static void set_sock_timeouts(int fd, int ms) {
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Non-blocking connect bounded by select(); returns a blocking fd or -1. */
static int tcp_connect_timeout(const struct sockaddr_in *dst, int ms) {
    int fd, flags, rc, err;
    fd_set wfds;
    struct timeval tv;
    socklen_t el;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)dst, sizeof *dst);
    if (rc < 0 && errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc > 0) {
            err = 0;
            el = sizeof err;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    } else if (rc < 0) {
        rc = -1;
    }

    if (rc != 0) {
        close(fd);
        return -1;
    }

    fcntl(fd, F_SETFL, flags);
    set_sock_timeouts(fd, ms);
    return fd;
}

static void udp_telemetry(const struct sockaddr_in *dst, const char *payload) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;
    set_sock_timeouts(fd, NET_TIMEOUT_MS);
    sendto(fd, payload, strlen(payload), 0,
           (const struct sockaddr *)dst, sizeof *dst);
    close(fd);
}

static void tcp_probe(const struct sockaddr_in *addr, unsigned short port) {
    struct sockaddr_in dst = *addr;
    int fd;

    dst.sin_port = htons(port);
    fd = tcp_connect_timeout(&dst, NET_TIMEOUT_MS);
    if (fd >= 0)
        close(fd);
}

/* Simple HTTP/1.0 GET on port 80; reads a bounded amount of the response. */
static long http_get(const struct sockaddr_in *addr, const char *host, const char *path) {
    struct sockaddr_in dst = *addr;
    char req[256];
    char buf[READ_CAP];
    long total = 0;
    ssize_t n;
    int fd;

    dst.sin_port = htons(80);
    fd = tcp_connect_timeout(&dst, NET_TIMEOUT_MS);
    if (fd < 0) return -1;

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: telemetry-agent/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);
    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    for (;;) {
        n = recv(fd, buf, sizeof buf, 0);
        if (n <= 0) break;
        total += (long)n;
        if (total > HTTP_READ_LIMIT) break;
    }

    close(fd);
    return total;
}

static void network_round(unsigned iteration, uint32_t csum) {
    struct sockaddr_in addr;
    char payload[96];
    size_t i;

    for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
        memset(&addr, 0, sizeof addr);
        if (inet_pton(AF_INET, internal_hosts[i], &addr.sin_addr) != 1)
            continue;
        addr.sin_family = AF_INET;

        addr.sin_port = htons(5683);
        snprintf(payload, sizeof payload, "telemetry seq=%u csum=%08x host=%s",
                 iteration, csum, internal_hosts[i]);
        udp_telemetry(&addr, payload);

        tcp_probe(&addr, 1883);
        http_get(&addr, internal_hosts[i], "/status");
    }

    for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
        memset(&addr, 0, sizeof addr);
        if (resolve_ipv4(external_hosts[i], &addr) != 0)
            continue;
        http_get(&addr, external_hosts[i], "/");
    }
}

/* ---------- main loop ---------- */

int main(void) {
    state_t st;
    batch_t batch;
    running_t stats;
    uint32_t csum;
    double start;

    signal(SIGPIPE, SIG_IGN);

    state_load(&st);
    memset(&stats, 0, sizeof stats);
    stats.mean = st.mean_value;

    start = mono_seconds();
    while (mono_seconds() - start < RUN_SECONDS) {
        st.iteration++;

        batch_fill(&batch);
        csum = batch_flush(&batch);
        batch_parse(&batch, &stats);

        st.messages_sent += batch.count;
        st.last_checksum = csum;
        st.mean_value = stats.mean;

        log_rotate_if_needed(&st);
        network_round(st.iteration, csum);
        state_save(&st);

        sleep_ms(rng_range(800, 2500));
    }

    state_save(&st);
    return 0;
}
