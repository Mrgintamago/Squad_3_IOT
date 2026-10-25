#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS      120
#define LOOP_SLEEP_SEC   5
#define NET_TIMEOUT_MS   1500
#define SAMPLES_PER_LOOP 16
#define ROTATE_BYTES     (64 * 1024)
#define DEVICE_ID        "owrt-node-cd9387"

#define LOG_PATH         "/tmp/iot_telemetry.log"
#define READINGS_PATH    "/tmp/iot_readings.csv"
#define STATE_PATH       "/tmp/iot_state.dat"
#define SCRATCH_FMT      "/tmp/iot_scratch_%u.tmp"

typedef struct {
    uint32_t state;
} rng_t;

typedef struct {
    double mean;
    double stddev;
    double min;
    double max;
} stats_t;

static uint32_t rng_next(rng_t *r)
{
    r->state = r->state * 1103515245u + 12345u;
    return (r->state >> 8) & 0xFFFFFFu;
}

static double rng_unit(rng_t *r)
{
    return (double)rng_next(r) / 16777216.0;
}

static double sample_temperature(rng_t *r)
{
    return 21.5 + 3.0 * (rng_unit(r) * 2.0 - 1.0);
}

static double sample_humidity(rng_t *r)
{
    return 45.0 + 10.0 * (rng_unit(r) * 2.0 - 1.0);
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        c ^= p[i];
        for (k = 0; k < 8; k++) {
            c = (c & 1u) ? (c >> 1) ^ 0xEDB88320u : (c >> 1);
        }
    }
    return ~c;
}

static stats_t compute_stats(const double *v, size_t n)
{
    stats_t s;
    double sum = 0.0, var = 0.0;
    size_t i;

    s.min = v[0];
    s.max = v[0];
    for (i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < s.min) s.min = v[i];
        if (v[i] > s.max) s.max = v[i];
    }
    s.mean = sum / (double)n;
    for (i = 0; i < n; i++) {
        double d = v[i] - s.mean;
        var += d * d;
    }
    s.stddev = (n > 1) ? __builtin_sqrt(var / (double)(n - 1)) : 0.0;
    return s;
}

static void set_socket_timeouts(int fd, int ms)
{
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0) return -1;
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) return -1;

    rc = connect(fd, sa, len);
    if (rc < 0) {
        if (errno != EINPROGRESS) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
        {
            fd_set wfds;
            struct timeval tv;
            int err = 0;
            socklen_t el = sizeof(err);

            FD_ZERO(&wfds);
            FD_SET(fd, &wfds);
            tv.tv_sec = ms / 1000;
            tv.tv_usec = (ms % 1000) * 1000;

            rc = select(fd + 1, NULL, &wfds, NULL, &tv);
            if (rc <= 0) {
                fcntl(fd, F_SETFL, flags);
                return -1;
            }
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            if (err != 0) {
                fcntl(fd, F_SETFL, flags);
                errno = err;
                return -1;
            }
        }
    }
    fcntl(fd, F_SETFL, flags);
    return 0;
}

static int udp_send_telemetry(const char *ip, int port, const char *msg, size_t len)
{
    struct sockaddr_in sa;
    int fd, ok = -1;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;

    set_socket_timeouts(fd, NET_TIMEOUT_MS);
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        if (sendto(fd, msg, len, 0, (struct sockaddr *)&sa, sizeof(sa)) >= 0) {
            ok = 0;
        }
    }
    close(fd);
    return ok;
}

static int tcp_probe(const struct sockaddr_in *sa)
{
    int fd, rc;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    set_socket_timeouts(fd, NET_TIMEOUT_MS);
    rc = connect_timeout(fd, (const struct sockaddr *)sa, sizeof(*sa), NET_TIMEOUT_MS);
    close(fd);
    return rc;
}

static int http_get_addr(const struct sockaddr_in *sa, const char *host_hdr,
                         const char *path, int *status_out)
{
    char req[256];
    char buf[512];
    int fd, rc;
    ssize_t n;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    set_socket_timeouts(fd, NET_TIMEOUT_MS);
    rc = connect_timeout(fd, (const struct sockaddr *)sa, sizeof(*sa), NET_TIMEOUT_MS);
    if (rc < 0) {
        close(fd);
        return -1;
    }

    snprintf(req, sizeof(req),
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: %s/1.0\r\nConnection: close\r\n\r\n",
             path, host_hdr, DEVICE_ID);

    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    n = recv(fd, buf, sizeof(buf) - 1, 0);
    close(fd);
    if (n <= 0) return -1;

    buf[n] = '\0';
    if (status_out) {
        int code = 0;
        if (sscanf(buf, "HTTP/%*d.%*d %d", &code) == 1) {
            *status_out = code;
        } else {
            *status_out = 0;
        }
    }
    return 0;
}

static int resolve_and_get(const char *host, const char *path)
{
    struct addrinfo hints, *res = NULL, *ai;
    int rc, status = 0, ok = -1;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL) {
        return -1;
    }

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        if (ai->ai_family != AF_INET) continue;
        if (http_get_addr((const struct sockaddr_in *)ai->ai_addr, host, path, &status) == 0) {
            ok = 0;
            break;
        }
    }
    freeaddrinfo(res);
    return ok;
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
    char rotated[256];

    if (stat(path, &st) != 0) return;
    if ((size_t)st.st_size < ROTATE_BYTES) return;

    snprintf(rotated, sizeof(rotated), "%s.1", path);
    rename(path, rotated);
}

static int write_state(uint32_t seq, const stats_t *t, const stats_t *h)
{
    char body[256];
    char out[320];
    uint32_t crc;
    FILE *f;
    int len;

    len = snprintf(body, sizeof(body),
                   "dev=%s seq=%u t_mean=%.3f t_sd=%.3f h_mean=%.3f h_sd=%.3f",
                   DEVICE_ID, seq, t->mean, t->stddev, h->mean, h->stddev);
    if (len < 0 || (size_t)len >= sizeof(body)) return -1;

    crc = crc32_buf((const unsigned char *)body, (size_t)len);
    snprintf(out, sizeof(out), "%s crc=%08x\n", body, crc);

    f = fopen(STATE_PATH, "w");
    if (!f) return -1;
    fputs(out, f);
    fclose(f);
    return 0;
}

static int read_state_back(uint32_t *seq_out)
{
    char line[320];
    FILE *f = fopen(STATE_PATH, "r");
    unsigned int seq = 0;
    unsigned int crc_stored = 0;
    char *p;

    if (!f) return -1;
    if (!fgets(line, sizeof(line), f)) {
        fclose(f);
        return -1;
    }
    fclose(f);

    p = strstr(line, " crc=");
    if (!p) return -1;
    *p = '\0';
    if (sscanf(p + 5, "%x", &crc_stored) != 1) return -1;

    if (sscanf(line, "dev=%*s seq=%u", &seq) != 1) return -1;
    if (crc32_buf((const unsigned char *)line, strlen(line)) != crc_stored) {
        return -1;
    }
    *seq_out = seq;
    return 0;
}

int main(void)
{
    static const char *internal_udp[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
    static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
    static const char *internal_probe[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };

    rng_t rng;
    double temps[SAMPLES_PER_LOOP];
    double hums[SAMPLES_PER_LOOP];
    time_t start;
    uint32_t seq = 0;
    unsigned long iter = 0;
    size_t i;

    start = time(NULL);
    rng.state = (uint32_t)start ^ 0x9E3779B9u ^ (uint32_t)getpid();

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        stats_t ts, hs;
        char msg[256];
        char line[256];
        char scratch[64];
        int msg_len;
        unsigned int readback_seq = 0;
        time_t now = time(NULL);

        iter++;
        seq++;

        for (i = 0; i < SAMPLES_PER_LOOP; i++) {
            temps[i] = sample_temperature(&rng);
            hums[i] = sample_humidity(&rng);
        }
        ts = compute_stats(temps, SAMPLES_PER_LOOP);
        hs = compute_stats(hums, SAMPLES_PER_LOOP);

        msg_len = snprintf(msg, sizeof(msg),
                           "dev=%s seq=%u ts=%ld t=%.2f h=%.2f t_sd=%.3f h_sd=%.3f",
                           DEVICE_ID, seq, (long)now,
                           temps[SAMPLES_PER_LOOP - 1], hums[SAMPLES_PER_LOOP - 1],
                           ts.stddev, hs.stddev);
        if (msg_len < 0) msg_len = 0;

        snprintf(line, sizeof(line), "%ld,%u,%.3f,%.3f,%.3f,%.3f",
                 (long)now, seq, ts.mean, ts.stddev, hs.mean, hs.stddev);
        append_line(READINGS_PATH, line);
        append_line(LOG_PATH, msg);
        rotate_if_large(READINGS_PATH);
        rotate_if_large(LOG_PATH);

        for (i = 0; i < sizeof(internal_udp) / sizeof(internal_udp[0]); i++) {
            udp_send_telemetry(internal_udp[i], 5683, msg, (size_t)msg_len);
        }

        for (i = 0; i < sizeof(internal_probe) / sizeof(internal_probe[0]); i++) {
            struct sockaddr_in sa;
            memset(&sa, 0, sizeof(sa));
            sa.sin_family = AF_INET;
            sa.sin_port = htons(80);
            if (inet_pton(AF_INET, internal_probe[i], &sa.sin_addr) == 1) {
                tcp_probe(&sa);
                if (i == 2) {
                    http_get_addr(&sa, internal_probe[i], "/status", NULL);
                }
            }
        }

        for (i = 0; i < sizeof(external_hosts) / sizeof(external_hosts[0]); i++) {
            resolve_and_get(external_hosts[i], "/");
        }

        if (write_state(seq, &ts, &hs) == 0) {
            if (read_state_back(&readback_seq) == 0 && readback_seq != seq) {
                append_line(LOG_PATH, "state readback sequence mismatch");
            }
        }

        if (iter % 4 == 0) {
            snprintf(scratch, sizeof(scratch), SCRATCH_FMT, (unsigned int)iter);
            append_line(scratch, msg);
            remove(scratch);
        }

        {
            double remaining = RUN_SECONDS - difftime(time(NULL), start);
            unsigned int nap;
            if (remaining <= 0) break;
            nap = (remaining < LOOP_SLEEP_SEC) ? (unsigned int)remaining : LOOP_SLEEP_SEC;
            if (nap == 0) nap = 1;
            sleep(nap);
        }
    }

    return 0;
}
