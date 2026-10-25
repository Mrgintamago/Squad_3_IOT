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

#define RUN_SECONDS       120
#define LOOP_SLEEP_MAX_S  5
#define IO_TIMEOUT_MS     2000
#define TELEMETRY_PORT    9999
#define LOG_ROTATE_BYTES  4096
#define READBACK_BYTES    8192
#define SEED              0xfe61ecb4de23ULL

#define DATA_DIR      "/tmp/iot_telemetry"
#define LOG_PATH      DATA_DIR "/readings.log"
#define LOG_OLD_PATH  DATA_DIR "/readings.log.1"
#define STATE_PATH    DATA_DIR "/state.dat"
#define STATE_TMP     DATA_DIR "/state.tmp"

static const char *internal_hosts[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    double min, max, sum;
    long n;
} stats_t;

static void stats_init(stats_t *s) {
    s->min = 1e18;
    s->max = 0.0;
    s->sum = 0.0;
    s->n = 0;
}

static void stats_add(stats_t *s, double v) {
    if (v < s->min) s->min = v;
    if (v > s->max) s->max = v;
    s->sum += v;
    s->n++;
}

static double stats_mean(const stats_t *s) {
    return s->n ? s->sum / (double)s->n : 0.0;
}

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void sleep_ms(long ms) {
    struct timespec ts;
    if (ms <= 0) return;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static uint64_t fnv1a(const void *data, size_t len) {
    const unsigned char *p = (const unsigned char *)data;
    uint64_t h = 0xcbf29ce484222325ULL;
    size_t i;
    for (i = 0; i < len; i++) {
        h ^= p[i];
        h *= 0x100000001b3ULL;
    }
    return h;
}

/* CPU work: mix a digest of the readback data with a small xorshift loop. */
static uint64_t cpu_work(uint64_t seed, const char *text, size_t len) {
    uint64_t h = fnv1a(text, len) ^ seed;
    int k;
    for (k = 0; k < 20000; k++) {
        h ^= h << 13;
        h ^= h >> 7;
        h ^= h << 17;
    }
    return h;
}

static int ensure_dir(void) {
    if (mkdir(DATA_DIR, 0700) < 0 && errno != EEXIST) return -1;
    return 0;
}

static int append_line(const char *path, const char *line) {
    FILE *f = fopen(path, "a");
    if (!f) return -1;
    fputs(line, f);
    fclose(f);
    return 0;
}

static long file_size(const char *path) {
    struct stat st;
    if (stat(path, &st) < 0) return -1;
    return (long)st.st_size;
}

static size_t read_file(const char *path, char *buf, size_t cap) {
    size_t n;
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    n = fread(buf, 1, cap - 1, f);
    buf[n] = '\0';
    fclose(f);
    return n;
}

static void rotate_log(int iter) {
    if (file_size(LOG_PATH) >= LOG_ROTATE_BYTES) {
        remove(LOG_OLD_PATH);
        rename(LOG_PATH, LOG_OLD_PATH);
    }
    if (iter % 5 == 4) {
        remove(LOG_OLD_PATH);
    }
}

static void save_state(int iter, uint64_t digest) {
    FILE *f = fopen(STATE_TMP, "w");
    if (!f) return;
    fprintf(f, "iter=%d\ndigest=%016llx\n", iter, (unsigned long long)digest);
    fclose(f);
    rename(STATE_TMP, STATE_PATH);
}

static int load_state_iter(void) {
    char buf[128];
    int iter = 0;
    if (read_file(STATE_PATH, buf, sizeof buf) > 0) {
        sscanf(buf, "iter=%d", &iter);
    }
    return iter;
}

static int send_udp_telemetry(const char *ip, const char *payload) {
    struct sockaddr_in sa;
    ssize_t r;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return -1;
    }
    r = sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return r < 0 ? -1 : 0;
}

/* Non-blocking connect with a bounded wait. Returns a connected fd or -1. */
static int tcp_connect_timeout(const struct sockaddr_in *sa, int timeout_ms) {
    int fd, flags, rc;
    fd_set wfds;
    struct timeval tv;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)sa, sizeof *sa);
    if (rc < 0 && errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc > 0) {
            int err = 0;
            socklen_t el = sizeof err;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }

    if (rc < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static int tcp_probe_port80(const char *ip) {
    struct sockaddr_in sa;
    int fd;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(80);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) return -1;
    fd = tcp_connect_timeout(&sa, IO_TIMEOUT_MS);
    if (fd < 0) return -1;
    close(fd);
    return 0;
}

/*
 * Resolve host, connect on port 80, send a simple GET and drain a bounded
 * amount of the reply. Returns bytes read (>= 0) or -1 on any failure.
 * Latency (resolve + connect + exchange) is stored in *latency_ms.
 */
static long http_get(const char *host, long *latency_ms) {
    struct addrinfo hints, *res = NULL, *ai;
    struct timeval tv;
    char req[512];
    char buf[512];
    long total = 0;
    ssize_t n;
    int fd = -1;
    double t0 = now_s();

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0) return -1;
    for (ai = res; ai && fd < 0; ai = ai->ai_next) {
        fd = tcp_connect_timeout((const struct sockaddr_in *)ai->ai_addr, IO_TIMEOUT_MS);
    }
    freeaddrinfo(res);
    if (fd < 0) return -1;

    tv.tv_sec = IO_TIMEOUT_MS / 1000;
    tv.tv_usec = (IO_TIMEOUT_MS % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    snprintf(req, sizeof req,
             "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: telemetry-probe/1.0\r\n"
             "Connection: close\r\n\r\n", host);
    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    while ((n = recv(fd, buf, sizeof buf, 0)) > 0 && total < 4096) {
        total += (long)n;
    }
    close(fd);

    *latency_ms = (long)((now_s() - t0) * 1000.0);
    return total;
}

/* Read back the readings log, compute a digest and average latency. */
static uint64_t readback_and_digest(void) {
    static char buf[READBACK_BYTES];
    size_t n = read_file(LOG_PATH, buf, sizeof buf);
    char *p;
    long lines = 0, lat_sum = 0;

    if (n == 0) return 0;

    p = buf;
    while (*p) {
        char *nl = strchr(p, '\n');
        long v = 0;
        if (sscanf(p, "%*ld,%*d,%*[^,],%ld,%*ld", &v) == 1) {
            lat_sum += v;
            lines++;
        }
        if (!nl) break;
        p = nl + 1;
    }

    (void)lines;
    (void)lat_sum;
    return cpu_work(SEED, buf, n);
}

int main(void) {
    double start = now_s();
    int iter = load_state_iter();
    int i, j;
    uint64_t digest = SEED;
    stats_t lat;

    stats_init(&lat);
    ensure_dir();

    for (;;) {
        double elapsed = now_s() - start;
        long ts = (long)time(NULL);
        char line[256];
        char payload[128];
        long ms = 0;
        long bytes;

        if (elapsed >= RUN_SECONDS) break;

        /* Internal endpoints: UDP telemetry, TCP attempt, simple HTTP request. */
        for (i = 0; i < (int)N_INTERNAL; i++) {
            snprintf(payload, sizeof payload, "ts=%ld iter=%d seq=%d\n", ts, iter, i);
            send_udp_telemetry(internal_hosts[i], payload);

            if (tcp_probe_port80(internal_hosts[i]) < 0) {
                snprintf(line, sizeof line, "%ld,%d,%s,-1,-1\n", ts, iter, internal_hosts[i]);
                append_line(LOG_PATH, line);
                continue;
            }

            bytes = http_get(internal_hosts[i], &ms);
            snprintf(line, sizeof line, "%ld,%d,%s,%ld,%ld\n",
                     ts, iter, internal_hosts[i], ms, bytes);
            append_line(LOG_PATH, line);
            if (bytes >= 0) stats_add(&lat, (double)ms);
        }

        /* External endpoints: DNS resolve, then HTTP GET on port 80. */
        for (j = 0; j < (int)N_EXTERNAL; j++) {
            bytes = http_get(external_hosts[j], &ms);
            snprintf(line, sizeof line, "%ld,%d,%s,%ld,%ld\n",
                     ts, iter, external_hosts[j], bytes >= 0 ? ms : -1L, bytes);
            append_line(LOG_PATH, line);
            if (bytes >= 0) stats_add(&lat, (double)ms);
        }

        /* Disk work: read back, digest, rotate, persist state. */
        digest = readback_and_digest() ^ (uint64_t)iter;
        rotate_log(iter);
        save_state(iter, digest);

        iter++;

        /* Sleep between iterations without overshooting the run window. */
        elapsed = now_s() - start;
        if (elapsed < RUN_SECONDS) {
            double remaining = RUN_SECONDS - elapsed;
            long sleep_for = (long)(LOOP_SLEEP_MAX_S * 1000);
            if ((long)(remaining * 1000.0) < sleep_for) {
                sleep_for = (long)(remaining * 1000.0);
            }
            sleep_ms(sleep_for);
        }
    }

    printf("iterations=%d samples=%ld mean_ms=%.1f min_ms=%.1f max_ms=%.1f\n",
           iter, lat.n, stats_mean(&lat),
           lat.n ? lat.min : 0.0, lat.n ? lat.max : 0.0);

    return 0;
}
