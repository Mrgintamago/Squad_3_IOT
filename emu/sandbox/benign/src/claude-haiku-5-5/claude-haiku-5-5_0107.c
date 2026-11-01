/*
 * iot_telemetry.c - periodic sensor telemetry agent for an OpenWrt device.
 *
 * Simulates sensor readings, checksums each batch, logs it under /tmp,
 * reads the log back, and reports the state to local and remote endpoints.
 * Network failures are ignored and every socket operation has a timeout.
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
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS         120
#define ITER_SLEEP_SEC      8
#define NET_TIMEOUT_SEC     2
#define SAMPLES_PER_ITER    64
#define TELEMETRY_UDP_PORT  5514
#define HTTP_PORT           80
#define LOG_PATH            "/tmp/iot_readings.log"
#define LOG_ROTATED         "/tmp/iot_readings.log.1"
#define STATE_PATH          "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES    4096
#define LINE_MAX_LEN        256

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    double mean;
    double min;
    double max;
    double variance;
} stats_t;

static uint32_t rng_state = 0x9E3779B9u;

static uint32_t rng_next(void)
{
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state;
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 8) / 16777216.0;
}

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int b;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (b = 0; b < 8; b++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

static void compute_stats(const double *v, size_t n, stats_t *s)
{
    double sum = 0.0, sq = 0.0;
    size_t i;

    s->min = v[0];
    s->max = v[0];
    for (i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < s->min) s->min = v[i];
        if (v[i] > s->max) s->max = v[i];
    }
    s->mean = sum / (double)n;

    for (i = 0; i < n; i++) {
        double d = v[i] - s->mean;
        sq += d * d;
    }
    s->variance = sq / (double)n;
}

static int append_line(const char *path, const char *line)
{
    FILE *f = fopen(path, "a");
    if (!f) return -1;
    fputs(line, f);
    fclose(f);
    return 0;
}

static void rotate_log_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) != 0) return;
    if (st.st_size < LOG_ROTATE_BYTES) return;

    remove(LOG_ROTATED);
    rename(LOG_PATH, LOG_ROTATED);
}

static long read_log_last_line(const char *path, char *last, size_t last_len)
{
    FILE *f = fopen(path, "r");
    long lines = 0;

    if (!f) return 0;
    while (fgets(last, (int)last_len, f)) {
        lines++;
    }
    fclose(f);
    return lines;
}

static int verify_line(const char *line, unsigned long *out_seq)
{
    long ts;
    unsigned long seq, crc;
    double mean, mn, mx, var;

    if (sscanf(line, "%ld,%lu,%lf,%lf,%lf,%lf,%lx",
               &ts, &seq, &mean, &mn, &mx, &var, &crc) != 7) {
        return -1;
    }
    *out_seq = seq;
    return (mn <= mean && mean <= mx && var >= 0.0) ? 0 : -1;
}

static void write_state(unsigned long seq, long lines, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) return;
    fprintf(f, "seq=%lu lines=%ld crc=%08lx\n", seq, lines, (unsigned long)crc);
    fclose(f);
}

static int connect_with_timeout(int fd, const struct sockaddr_in *sa, int secs)
{
    int flags = fcntl(fd, F_GETFL, 0);
    struct timeval tv;
    fd_set wfds;
    int rc, err = 0;
    socklen_t errlen = sizeof(err);

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)sa, sizeof(*sa));
    if (rc != 0 && errno != EINPROGRESS) {
        fcntl(fd, F_SETFL, flags);
        return -1;
    }

    if (rc != 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &errlen);
        if (err != 0) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);

    tv.tv_sec = secs;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    return 0;
}

static void udp_send(const struct sockaddr_in *sa, const char *payload, size_t len)
{
    struct sockaddr_in dst;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0) return;

    dst = *sa;
    dst.sin_port = htons(TELEMETRY_UDP_PORT);
    sendto(fd, payload, len, 0, (struct sockaddr *)&dst, sizeof(dst));
    close(fd);
}

static int http_get(const struct sockaddr_in *sa, const char *host, const char *path)
{
    char req[512];
    char resp[256];
    ssize_t r;
    int n, fd;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    if (connect_with_timeout(fd, sa, NET_TIMEOUT_SEC) != 0) {
        close(fd);
        return -1;
    }

    n = snprintf(req, sizeof(req),
                 "GET %s HTTP/1.0\r\nHost: %s\r\n"
                 "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                 path, host);
    if (n < 0 || n >= (int)sizeof(req)) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)n, 0) < 0) {
        close(fd);
        return -1;
    }

    r = recv(fd, resp, sizeof(resp) - 1, 0);
    close(fd);
    return (r > 0) ? 0 : -1;
}

static int resolve_ipv4(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    int rc;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL) {
        return -1;
    }
    if (res->ai_family != AF_INET || res->ai_addrlen < sizeof(*out)) {
        freeaddrinfo(res);
        return -1;
    }

    memcpy(out, res->ai_addr, sizeof(*out));
    out->sin_port = htons(HTTP_PORT);
    freeaddrinfo(res);
    return 0;
}

int main(void)
{
    time_t start = time(NULL);
    unsigned long seq = 0;
    unsigned long ok_net = 0, fail_net = 0;
    FILE *sf;

    rng_state ^= (uint32_t)start;

    sf = fopen(STATE_PATH, "r");
    if (sf) {
        unsigned long saved = 0;
        if (fscanf(sf, "seq=%lu", &saved) == 1) {
            seq = saved;
        }
        fclose(sf);
    }

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        double samples[SAMPLES_PER_ITER];
        stats_t st;
        uint32_t crc;
        char line[LINE_MAX_LEN];
        char last[LINE_MAX_LEN];
        char path[128];
        char payload[128];
        unsigned long parsed_seq = 0;
        long lines;
        size_t i;

        seq++;

        for (i = 0; i < SAMPLES_PER_ITER; i++) {
            samples[i] = 20.0 + 15.0 * rng_unit() + 0.5 * rng_unit();
        }
        compute_stats(samples, SAMPLES_PER_ITER, &st);
        crc = crc32_buf((const unsigned char *)samples, sizeof(samples));

        snprintf(line, sizeof(line), "%ld,%lu,%.3f,%.3f,%.3f,%.4f,%08lx\n",
                 (long)time(NULL), seq, st.mean, st.min, st.max,
                 st.variance, (unsigned long)crc);

        rotate_log_if_needed();
        append_line(LOG_PATH, line);

        last[0] = '\0';
        lines = read_log_last_line(LOG_PATH, last, sizeof(last));
        if (lines > 0) {
            verify_line(last, &parsed_seq);
        }

        write_state(seq, lines, crc);

        if (seq % 5 == 0) {
            remove(LOG_ROTATED);
        }

        snprintf(path, sizeof(path), "/telemetry?seq=%lu&crc=%08lx",
                 seq, (unsigned long)crc);
        snprintf(payload, sizeof(payload), "seq=%lu crc=%08lx mean=%.2f\n",
                 seq, (unsigned long)crc, st.mean);

        for (i = 0; i < sizeof(internal_hosts) / sizeof(internal_hosts[0]); i++) {
            struct sockaddr_in sa;

            memset(&sa, 0, sizeof(sa));
            sa.sin_family = AF_INET;
            sa.sin_port = htons(HTTP_PORT);
            if (inet_pton(AF_INET, internal_hosts[i], &sa.sin_addr) != 1) {
                fail_net++;
                continue;
            }

            udp_send(&sa, payload, strlen(payload));

            if (http_get(&sa, internal_hosts[i], path) == 0) {
                ok_net++;
            } else {
                fail_net++;
            }
        }

        for (i = 0; i < sizeof(external_hosts) / sizeof(external_hosts[0]); i++) {
            struct sockaddr_in sa;

            if (resolve_ipv4(external_hosts[i], &sa) != 0) {
                fail_net++;
                continue;
            }
            if (http_get(&sa, external_hosts[i], path) == 0) {
                ok_net++;
            } else {
                fail_net++;
            }
        }

        if (difftime(time(NULL), start) >= RUN_SECONDS) {
            break;
        }
        sleep(ITER_SLEEP_SEC);
    }

    (void)ok_net;
    (void)fail_net;
    return 0;
}
