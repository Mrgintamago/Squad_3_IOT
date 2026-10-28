/*
 * iot_telemetry.c - sensor telemetry agent for an OpenWrt gateway.
 *
 * Samples simulated sensor readings, computes statistics and CRC32
 * checksums, keeps a rotating log and a small state file under /tmp,
 * and reports summaries to local collectors and cloud endpoints.
 * Network failures are tolerated: every operation uses a short timeout.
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

#define RUN_SECONDS       120
#define SLEEP_STEP_SEC    5
#define SAMPLES_PER_ITER  16
#define DEVICE_ID         "fad56aef4c6b"
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_PATH_OLD      "/tmp/iot_telemetry.log.1"
#define STATE_PATH        "/tmp/iot_state.txt"
#define SCRATCH_FMT       "/tmp/iot_scratch_%u.dat"
#define LOG_ROTATE_BYTES  8192
#define CONNECT_TIMEOUT   2
#define IO_TIMEOUT        3
#define UDP_PORT          9999
#define HTTP_PORT         80
#define PROBE_PORT        8080

static const char *INTERNAL_HOSTS[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *EXTERNAL_HOSTS[] = {"www.google.com", "www.bing.com", "example.com"};
#define N_INTERNAL (sizeof(INTERNAL_HOSTS) / sizeof(INTERNAL_HOSTS[0]))
#define N_EXTERNAL (sizeof(EXTERNAL_HOSTS) / sizeof(EXTERNAL_HOSTS[0]))

typedef struct {
    double mean;
    double min;
    double max;
    double variance;
} stats_t;

typedef struct {
    unsigned seq;
    uint32_t last_crc;
} state_t;

static uint32_t rng_state = 0;

/* Simple linear congruential generator for simulated sensor values. */
static uint32_t rng_next(void)
{
    rng_state = rng_state * 1103515245u + 12345u;
    return (rng_state >> 16) & 0x7fffu;
}

/* Bitwise CRC-32 (IEEE 802.3 polynomial). */
static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int b;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (b = 0; b < 8; b++) {
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

static void sample_sensor(double *out, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        /* Values between 18.0 and 37.9 degrees. */
        out[i] = 18.0 + (double)(rng_next() % 1000) / 50.0;
    }
}

static stats_t compute_stats(const double *v, size_t n)
{
    stats_t s;
    double sum = 0.0;
    size_t i;

    s.min = v[0];
    s.max = v[0];
    s.variance = 0.0;

    for (i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < s.min) s.min = v[i];
        if (v[i] > s.max) s.max = v[i];
    }
    s.mean = sum / (double)n;

    for (i = 0; i < n; i++) {
        double d = v[i] - s.mean;
        s.variance += d * d;
    }
    s.variance /= (double)n;

    return s;
}

/* Checks the CRC stored after " crc=" against the record body. */
static int verify_record(const char *line)
{
    const char *tag = strstr(line, " crc=");
    unsigned stored = 0;
    uint32_t calc;

    if (!tag) return 0;
    if (sscanf(tag + 5, "%x", &stored) != 1) return 0;

    calc = crc32_buf((const unsigned char *)line, (size_t)(tag - line));
    return calc == (uint32_t)stored;
}

static void append_log(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");

    if (!f) return;
    fputs(line, f);
    fclose(f);
}

static void rotate_log_if_large(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) != 0) return;
    if (st.st_size < LOG_ROTATE_BYTES) return;

    /* Overwrites the previous rotated file. */
    rename(LOG_PATH, LOG_PATH_OLD);
}

/* Reads the log back and counts lines whose checksum matches. */
static size_t verify_log(size_t *bad)
{
    FILE *f = fopen(LOG_PATH, "r");
    char line[320];
    size_t good = 0;

    *bad = 0;
    if (!f) return 0;

    while (fgets(line, sizeof line, f)) {
        if (verify_record(line)) {
            good++;
        } else {
            (*bad)++;
        }
    }
    fclose(f);
    return good;
}

static void save_state(const state_t *st)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f) return;
    fprintf(f, "seq=%u\nlast_crc=%08x\n", st->seq, (unsigned)st->last_crc);
    fclose(f);
}

static void load_state(state_t *st)
{
    FILE *f = fopen(STATE_PATH, "r");
    char line[64];

    st->seq = 0;
    st->last_crc = 0;
    if (!f) return;

    while (fgets(line, sizeof line, f)) {
        unsigned v;

        if (sscanf(line, "seq=%u", &v) == 1) {
            st->seq = v;
        } else if (sscanf(line, "last_crc=%x", &v) == 1) {
            st->last_crc = (uint32_t)v;
        }
    }
    fclose(f);
}

/* Creates and removes a short-lived scratch file in /tmp. */
static void scratch_cycle(unsigned seq)
{
    char path[64];
    FILE *f;

    snprintf(path, sizeof path, SCRATCH_FMT, seq);
    f = fopen(path, "w");
    if (f) {
        fprintf(f, "scratch %u\n", seq);
        fclose(f);
    }
    unlink(path);
}

static int make_sockaddr(const char *ip, uint16_t port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

/* The resolver's own timeout (resolv.conf) bounds this call. */
static int resolve_ipv4(const char *host, struct in_addr *out)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, NULL, &hints, &res) != 0 || res == NULL) {
        return -1;
    }
    *out = ((struct sockaddr_in *)res->ai_addr)->sin_addr;
    freeaddrinfo(res);
    return 0;
}

/* Non-blocking connect with a select() deadline. Returns a blocking fd. */
static int connect_with_timeout(const struct sockaddr_in *sa, int timeout_sec)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int flags;
    int rc;
    struct timeval io;

    if (fd < 0) return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)sa, sizeof *sa);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t len = sizeof err;

        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
            rc = (err == 0) ? 0 : -1;
        } else {
            rc = -1;
        }
    }

    if (rc != 0) {
        close(fd);
        return -1;
    }

    /* Restore blocking mode, but keep I/O bounded by timeouts. */
    fcntl(fd, F_SETFL, flags);
    io.tv_sec = IO_TIMEOUT;
    io.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
    return fd;
}

static int tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sa;
    int fd;

    if (make_sockaddr(ip, port, &sa) != 0) return -1;
    fd = connect_with_timeout(&sa, CONNECT_TIMEOUT);
    if (fd < 0) return -1;
    close(fd);
    return 0;
}

static int http_get(const struct sockaddr_in *sa, const char *host,
                    const char *path, int *status)
{
    char req[512];
    char resp[256];
    ssize_t got;
    int n;
    int fd;

    *status = 0;
    fd = connect_with_timeout(sa, CONNECT_TIMEOUT);
    if (fd < 0) return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.1\r\nHost: %s\r\n"
                 "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                 path, host);
    if (n <= 0 || (size_t)n >= sizeof req ||
        send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    got = recv(fd, resp, sizeof resp - 1, 0);
    close(fd);
    if (got <= 0) return -1;

    resp[got] = '\0';
    if (sscanf(resp, "HTTP/%*d.%*d %d", status) != 1) {
        *status = 0;
    }
    return 0;
}

/* Resolves a host name and performs an HTTP GET on port 80. */
static int fetch_external(const char *host)
{
    struct sockaddr_in sa;
    struct in_addr addr;
    int status = 0;

    if (resolve_ipv4(host, &addr) != 0) return -1;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(HTTP_PORT);
    sa.sin_addr = addr;

    if (http_get(&sa, host, "/", &status) != 0) return -1;
    return status;
}

static void send_udp_report(int sock, const char *ip,
                            const char *payload, size_t len)
{
    struct sockaddr_in sa;

    if (make_sockaddr(ip, UDP_PORT, &sa) != 0) return;
    (void)sendto(sock, payload, len, 0,
                 (const struct sockaddr *)&sa, sizeof sa);
}

int main(void)
{
    time_t start = time(NULL);
    time_t deadline = start + RUN_SECONDS;
    state_t state;
    state_t check;
    double readings[SAMPLES_PER_ITER];
    char body[256];
    char line[320];
    char payload[320];
    int udp;
    size_t i;

    /* Seed from the device identity and the start time. */
    rng_state = 0xfad56aefu ^ (uint32_t)start;

    load_state(&state);

    udp = socket(AF_INET, SOCK_DGRAM, 0);

    while (time(NULL) < deadline) {
        stats_t st;
        uint32_t crc;
        int n;
        size_t bad = 0;
        size_t good;
        size_t reach = 0;
        size_t ext_ok = 0;
        int len;

        state.seq++;

        /* Sensor sampling and statistics. */
        sample_sensor(readings, SAMPLES_PER_ITER);
        st = compute_stats(readings, SAMPLES_PER_ITER);

        n = snprintf(body, sizeof body,
                     "seq=%u dev=%s mean=%.3f min=%.3f max=%.3f var=%.4f",
                     state.seq, DEVICE_ID, st.mean, st.min, st.max, st.variance);
        crc = crc32_buf((const unsigned char *)body, (size_t)n);
        snprintf(line, sizeof line, "%s crc=%08x\n", body, (unsigned)crc);

        /* Local logging, state persistence and read-back verification. */
        rotate_log_if_large();
        append_log(line);

        state.last_crc = crc;
        save_state(&state);

        load_state(&check);
        if (check.seq != state.seq) {
            /* Mismatch: keep the in-memory state and continue. */
            state.seq = check.seq;
        }

        good = verify_log(&bad);

        if (state.seq % 3 == 0) {
            scratch_cycle(state.seq);
        }

        if (time(NULL) >= deadline) break;

        /* Telemetry to internal collectors. */
        len = snprintf(payload, sizeof payload,
                       "TLM dev=%s seq=%u mean=%.3f ok=%zu bad=%zu crc=%08x",
                       DEVICE_ID, state.seq, st.mean, good, bad, (unsigned)crc);

        for (i = 0; i < N_INTERNAL; i++) {
            if (udp >= 0 && len > 0) {
                send_udp_report(udp, INTERNAL_HOSTS[i], payload, (size_t)len);
            }
            if (tcp_probe(INTERNAL_HOSTS[i], PROBE_PORT) == 0) {
                reach++;
            }
        }

        /* Simple status requests to internal devices. */
        for (i = 0; i < N_INTERNAL; i++) {
            struct sockaddr_in sa;
            int status = 0;

            if (make_sockaddr(INTERNAL_HOSTS[i], HTTP_PORT, &sa) == 0) {
                if (http_get(&sa, INTERNAL_HOSTS[i], "/status", &status) == 0 &&
                    status == 200) {
                    reach++;
                }
            }
        }

        /* Cloud endpoints: DNS lookup followed by HTTP GET. */
        for (i = 0; i < N_EXTERNAL; i++) {
            if (time(NULL) >= deadline) break;
            if (fetch_external(EXTERNAL_HOSTS[i]) > 0) {
                ext_ok++;
            }
        }

        /* Wait before the next iteration without overrunning the deadline. */
        {
            time_t now = time(NULL);
            unsigned pause = SLEEP_STEP_SEC;

            if (now >= deadline) break;
            if ((time_t)pause > deadline - now) {
                pause = (unsigned)(deadline - now);
            }
            sleep(pause);
        }

        (void)reach;
        (void)ext_ok;
    }

    if (udp >= 0) close(udp);
    return 0;
}
