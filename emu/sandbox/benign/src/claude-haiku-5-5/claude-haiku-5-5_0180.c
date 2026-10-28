/*
 * iot_telemetry.c - simulated environmental sensor node for OpenWrt (musl).
 * Samples simulated temperature/humidity, keeps local logs and state in /tmp,
 * reports telemetry over UDP and runs basic connectivity checks.
 * Runs for about RUN_SECONDS, then exits with status 0.
 */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS        120
#define LOOP_INTERVAL_SEC  3
#define WINDOW_SIZE        16
#define LOG_PATH           "/tmp/iot_telemetry.log"
#define LOG_BACKUP_PATH    "/tmp/iot_telemetry.log.1"
#define STATE_PATH         "/tmp/iot_node_state.txt"
#define LOG_ROTATE_BYTES   4096
#define NET_TIMEOUT_MS     2000
#define UDP_PORT           5683
#define TCP_PORT           1883
#define HTTP_PORT          80
#define DEVICE_ID          "node-07"
#define SEED_TEXT          "c7550f2ac9b1"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    uint32_t state;
} rng_t;

typedef struct {
    double temp_c;
    double humidity;
} reading_t;

typedef struct {
    double temp[WINDOW_SIZE];
    double hum[WINDOW_SIZE];
    int count;
    int next;
} window_t;

/* ---------- small utilities ---------- */

static uint32_t fnv1a(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    return h;
}

static uint32_t rng_next(rng_t *r)
{
    uint32_t x = r->state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    r->state = x;
    return x;
}

static double rng_unit(rng_t *r)
{
    return (double)(rng_next(r) & 0xFFFFFFu) / (double)0x1000000u;
}

static double now_monotonic(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void pause_seconds(double s)
{
    struct timespec ts;
    if (s <= 0.0) {
        return;
    }
    ts.tv_sec = (time_t)s;
    ts.tv_nsec = (long)((s - (double)ts.tv_sec) * 1e9);
    nanosleep(&ts, NULL);
}

/* ---------- simulated sensors and statistics ---------- */

static reading_t sample_sensors(rng_t *r, reading_t prev)
{
    reading_t out;

    out.temp_c = prev.temp_c + (rng_unit(r) - 0.5) * 0.4;
    out.humidity = prev.humidity + (rng_unit(r) - 0.5) * 1.2;

    if (out.temp_c < -10.0) out.temp_c = -10.0;
    if (out.temp_c > 50.0) out.temp_c = 50.0;
    if (out.humidity < 5.0) out.humidity = 5.0;
    if (out.humidity > 99.0) out.humidity = 99.0;

    return out;
}

static void window_push(window_t *w, reading_t r)
{
    w->temp[w->next] = r.temp_c;
    w->hum[w->next] = r.humidity;
    w->next = (w->next + 1) % WINDOW_SIZE;
    if (w->count < WINDOW_SIZE) {
        w->count++;
    }
}

static double mean_of(const double *v, int n)
{
    double s = 0.0;
    int i;

    for (i = 0; i < n; i++) {
        s += v[i];
    }
    return n > 0 ? s / n : 0.0;
}

static double variance_of(const double *v, int n)
{
    double m, acc = 0.0;
    int i;

    if (n < 2) {
        return 0.0;
    }
    m = mean_of(v, n);
    for (i = 0; i < n; i++) {
        acc += (v[i] - m) * (v[i] - m);
    }
    return acc / (n - 1);
}

static uint16_t fletcher16(const unsigned char *data, size_t len)
{
    uint16_t s1 = 0, s2 = 0;
    size_t i;

    for (i = 0; i < len; i++) {
        s1 = (uint16_t)((s1 + data[i]) % 255);
        s2 = (uint16_t)((s2 + s1) % 255);
    }
    return (uint16_t)((s2 << 8) | s1);
}

/* ---------- network helpers ---------- */

static int set_socket_timeouts(int fd, int ms)
{
    struct timeval tv;

    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv) < 0) {
        return -1;
    }
    return setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* connect() bounded by timeout_ms, using a temporarily non-blocking socket. */
static int connect_bounded(int fd, const struct sockaddr *sa, socklen_t salen, int timeout_ms)
{
    int flags, rc;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        return -1;
    }

    rc = connect(fd, sa, salen);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t elen = sizeof err;

        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);

        if (select(fd + 1, NULL, &wfds, NULL, &tv) == 1) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

static int make_ipv4_addr(const char *ip, uint16_t port, struct sockaddr_in *out)
{
    memset(out, 0, sizeof *out);
    out->sin_family = AF_INET;
    out->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &out->sin_addr) == 1 ? 0 : -1;
}

/* Sends one HTTP/1.1 GET and returns the status code, or -1 on failure. */
static int http_get(const struct sockaddr *sa, socklen_t salen, const char *host, const char *path)
{
    char req[256];
    char resp[512];
    int fd, n, status = -1;
    ssize_t got;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    set_socket_timeouts(fd, NET_TIMEOUT_MS);

    if (connect_bounded(fd, sa, salen, NET_TIMEOUT_MS) != 0) {
        close(fd);
        return -1;
    }

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: iot-node/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n < 0 || n >= (int)sizeof req) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    got = recv(fd, resp, sizeof resp - 1, 0);
    if (got > 0) {
        resp[got] = '\0';
        if (sscanf(resp, "HTTP/%*d.%*d %d", &status) != 1) {
            status = -1;
        }
    }

    close(fd);
    return status;
}

static void send_udp_telemetry(const char *ip, const char *payload, size_t len)
{
    struct sockaddr_in sa;
    int fd;

    if (make_ipv4_addr(ip, UDP_PORT, &sa) != 0) {
        return;
    }
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return;
    }
    set_socket_timeouts(fd, NET_TIMEOUT_MS);
    sendto(fd, payload, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static void tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sa;
    int fd;

    if (make_ipv4_addr(ip, port, &sa) != 0) {
        return;
    }
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return;
    }
    connect_bounded(fd, (struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_MS);
    close(fd);
}

static int fetch_external(const char *host)
{
    struct addrinfo hints, *res = NULL;
    int status = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL) {
        return -1;
    }
    status = http_get(res->ai_addr, res->ai_addrlen, host, "/");
    freeaddrinfo(res);
    return status;
}

/* ---------- file helpers in /tmp ---------- */

static void append_log(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");

    if (f == NULL) {
        return;
    }
    fputs(line, f);
    fclose(f);
}

static void rotate_log_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) != 0) {
        return;
    }
    if (st.st_size >= LOG_ROTATE_BYTES) {
        rename(LOG_PATH, LOG_BACKUP_PATH);
    }
}

/* Reads the last line back from the log and checks it against what was written. */
static int readback_matches(const char *expected)
{
    char last[512];
    FILE *f = fopen(LOG_PATH, "r");
    int ok = 0;

    if (f == NULL) {
        return 0;
    }
    last[0] = '\0';
    while (fgets(last, sizeof last, f) != NULL) {
        /* keep the most recent line */
    }
    fclose(f);

    ok = (strcmp(last, expected) == 0);
    return ok;
}

static unsigned load_state_seq(void)
{
    char line[128];
    unsigned seq = 0;
    FILE *f = fopen(STATE_PATH, "r");

    if (f == NULL) {
        return 0;
    }
    while (fgets(line, sizeof line, f) != NULL) {
        if (strncmp(line, "seq=", 4) == 0) {
            sscanf(line + 4, "%u", &seq);
        }
    }
    fclose(f);
    return seq;
}

static void write_state(unsigned seq, reading_t r, double uptime)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (f == NULL) {
        return;
    }
    fprintf(f, "device=%s\nseq=%u\ntemp_c=%.2f\nhumidity=%.2f\nuptime_s=%.1f\n",
            DEVICE_ID, seq, r.temp_c, r.humidity, uptime);
    fclose(f);
}

/* ---------- main loop ---------- */

int main(void)
{
    rng_t rng;
    reading_t cur = { 21.0, 45.0 };
    window_t win;
    unsigned seq;
    double start, elapsed;
    char body[384];
    char line[512];

    rng.state = fnv1a(SEED_TEXT) | 1u;
    memset(&win, 0, sizeof win);
    seq = load_state_seq();
    start = now_monotonic();

    while ((elapsed = now_monotonic() - start) < RUN_SECONDS) {
        int n, body_len, line_len;
        uint16_t ck;
        size_t i;
        struct sockaddr_in sa;

        /* sensing and statistics */
        cur = sample_sensors(&rng, cur);
        window_push(&win, cur);
        seq++;
        n = win.count;

        body_len = snprintf(body, sizeof body,
                            "{\"dev\":\"%s\",\"seq\":%u,\"t\":%.2f,\"h\":%.2f,"
                            "\"tmean\":%.2f,\"tvar\":%.3f,\"hmean\":%.2f",
                            DEVICE_ID, seq, cur.temp_c, cur.humidity,
                            mean_of(win.temp, n), variance_of(win.temp, n),
                            mean_of(win.hum, n));
        if (body_len < 0 || body_len >= (int)sizeof body) {
            body_len = (int)strlen(body);
        }
        ck = fletcher16((const unsigned char *)body, (size_t)body_len);
        line_len = snprintf(line, sizeof line, "%s,\"ck\":\"%04x\"}\n", body, ck);
        if (line_len < 0 || line_len >= (int)sizeof line) {
            line_len = (int)strlen(line);
        }

        /* local disk activity: rotate, append, read back, persist state */
        rotate_log_if_needed();
        append_log(line);
        readback_matches(line);
        write_state(seq, cur, elapsed);

        if (seq % 10 == 0) {
            /* occasional cleanup of the rotated backup, only inside /tmp */
            unlink(LOG_BACKUP_PATH);
        }

        /* internal network activity */
        send_udp_telemetry(internal_hosts[0], line, (size_t)line_len);
        tcp_probe(internal_hosts[1], TCP_PORT);
        if (make_ipv4_addr(internal_hosts[2], HTTP_PORT, &sa) == 0) {
            http_get((struct sockaddr *)&sa, sizeof sa, internal_hosts[2], "/status");
        }

        /* external lookups and HTTP GETs, every fourth iteration */
        if (seq % 4 == 0) {
            for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
                fetch_external(external_hosts[i]);
                if (now_monotonic() - start >= RUN_SECONDS) {
                    break;
                }
            }
        }

        /* sleep between iterations, never past the total run time */
        {
            double remaining = RUN_SECONDS - (now_monotonic() - start);
            double nap;

            if (remaining <= 0.0) {
                break;
            }
            nap = remaining < LOOP_INTERVAL_SEC ? remaining : LOOP_INTERVAL_SEC;
            pause_seconds(nap);
        }
    }

    write_state(seq, cur, now_monotonic() - start);
    return 0;
}
