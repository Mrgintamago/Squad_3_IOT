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
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>

#define VARIATION_SEED      0x88248ac7f998ULL
#define RUN_SECONDS         120
#define LOOP_SLEEP_SEC      2
#define IO_TIMEOUT_SEC      2
#define SAMPLES_PER_ROUND   64
#define LOG_ROTATE_BYTES    4096
#define LOG_PATH            "/tmp/sensor_telemetry.log"
#define LOG_BACKUP_PATH     "/tmp/sensor_telemetry.log.1"
#define STATE_PATH          "/tmp/sensor_state.dat"

typedef struct {
    size_t n;
    double min;
    double max;
    double sum;
} stats_t;

static void stats_reset(stats_t *s)
{
    s->n = 0;
    s->min = 1e300;
    s->max = -1e300;
    s->sum = 0.0;
}

static void stats_add(stats_t *s, double v)
{
    if (v < s->min) s->min = v;
    if (v > s->max) s->max = v;
    s->sum += v;
    s->n++;
}

static double stats_mean(const stats_t *s)
{
    return s->n ? s->sum / (double)s->n : 0.0;
}

/* Bitwise CRC-32 (IEEE 802.3), incremental. */
static uint32_t crc32_update(uint32_t crc, const unsigned char *buf, size_t len)
{
    size_t i;
    int k;

    crc = ~crc;
    for (i = 0; i < len; i++) {
        crc ^= buf[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
    }
    return ~crc;
}

/* Simple exponential smoothing filter, used as CPU-bound signal processing. */
static double smooth_samples(const double *in, double *out, size_t n, double alpha)
{
    size_t i;
    double acc = in[0];
    double energy = 0.0;

    out[0] = acc;
    for (i = 1; i < n; i++) {
        acc = alpha * in[i] + (1.0 - alpha) * acc;
        out[i] = acc;
        energy += (out[i] - in[i]) * (out[i] - in[i]);
    }
    return energy / (double)n;
}

static void set_socket_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Fire-and-forget UDP telemetry datagram to a fixed IPv4 address. */
static void send_udp_telemetry(const char *ip, unsigned short port, const char *msg)
{
    struct sockaddr_in sa;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    set_socket_timeouts(fd);
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof sa);

    close(fd);
}

/*
 * Resolve host (name or numeric IPv4), open a TCP connection to port,
 * optionally send an HTTP/1.0 GET and return the HTTP status code.
 * Returns -1 on any failure. Socket timeouts bound every blocking call.
 */
static int http_get(const char *host, const char *port, const char *path)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *ai;
    char req[512];
    char resp[256];
    int fd = -1;
    int status = -1;
    ssize_t n;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        set_socket_timeouts(fd);
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);

    if (fd < 0)
        return -1;

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: sensor-node/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);

    if (send(fd, req, strlen(req), 0) > 0) {
        n = recv(fd, resp, sizeof resp - 1, 0);
        if (n > 0) {
            resp[n] = '\0';
            if (sscanf(resp, "HTTP/%*d.%*d %d", &status) != 1)
                status = -1;
        }
    }

    close(fd);
    return status;
}

/* Plain TCP connection attempt; succeeds if the handshake completes. */
static int tcp_probe(const char *ip, const char *port)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *ai;
    int fd = -1;
    int ok = 0;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(ip, port, &hints, &res) != 0)
        return 0;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        set_socket_timeouts(fd);
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) {
            ok = 1;
            break;
        }
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);

    if (fd >= 0)
        close(fd);
    return ok;
}

/* Append one summary line to the telemetry log under /tmp. */
static void append_log_line(unsigned long round, time_t now, const stats_t *st, double energy)
{
    FILE *fp = fopen(LOG_PATH, "a");

    if (!fp)
        return;

    fprintf(fp, "ts=%lld round=%lu n=%lu mean=%.3f min=%.3f max=%.3f smooth_err=%.5f\n",
            (long long)now, round, (unsigned long)st->n,
            stats_mean(st), st->min, st->max, energy);
    fclose(fp);
}

/* Rotate the log when it exceeds the size threshold. Only touches /tmp files. */
static void rotate_log_if_needed(void)
{
    struct stat sb;

    if (stat(LOG_PATH, &sb) != 0)
        return;

    if (sb.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_BACKUP_PATH);
        rename(LOG_PATH, LOG_BACKUP_PATH);
    }
}

/* Read the whole log back and return its CRC-32 for integrity reporting. */
static uint32_t readback_log_crc(size_t *bytes_out)
{
    FILE *fp = fopen(LOG_PATH, "r");
    unsigned char buf[256];
    size_t got;
    uint32_t crc = 0;
    size_t total = 0;

    if (!fp) {
        *bytes_out = 0;
        return 0;
    }

    while ((got = fread(buf, 1, sizeof buf, fp)) > 0) {
        crc = crc32_update(crc, buf, got);
        total += got;
    }
    fclose(fp);

    *bytes_out = total;
    return crc;
}

static void write_state_file(unsigned long round, uint32_t log_crc, size_t log_bytes)
{
    FILE *fp = fopen(STATE_PATH, "w");

    if (!fp)
        return;

    fprintf(fp, "round=%lu\nlog_bytes=%lu\nlog_crc32=%08lx\n",
            round, (unsigned long)log_bytes, (unsigned long)log_crc);
    fclose(fp);
}

int main(void)
{
    static const char *external_hosts[] = {
        "www.google.com",
        "www.bing.com",
        "example.com"
    };
    const size_t external_count = sizeof external_hosts / sizeof external_hosts[0];

    time_t start = time(NULL);
    unsigned long round = 0;
    double raw[SAMPLES_PER_ROUND];
    double smoothed[SAMPLES_PER_ROUND];
    char msg[160];
    size_t i;

    srand((unsigned int)VARIATION_SEED);

    for (;;) {
        time_t now = time(NULL);
        long elapsed = (long)(now - start);
        long remaining = RUN_SECONDS - elapsed;
        stats_t st;
        double energy;
        uint32_t log_crc;
        size_t log_bytes = 0;

        if (remaining <= 0)
            break;

        round++;

        /* Synthetic sensor readings (temperature-like, centred near 21.5). */
        for (i = 0; i < SAMPLES_PER_ROUND; i++)
            raw[i] = 21.5 + ((double)(rand() % 2000) - 1000.0) / 1000.0;

        stats_reset(&st);
        for (i = 0; i < SAMPLES_PER_ROUND; i++)
            stats_add(&st, raw[i]);

        energy = smooth_samples(raw, smoothed, SAMPLES_PER_ROUND, 0.25);

        /* Local storage: append, rotate, read back, record state. */
        append_log_line(round, now, &st, energy);
        rotate_log_if_needed();
        log_crc = readback_log_crc(&log_bytes);
        write_state_file(round, log_crc, log_bytes);

        /* Internal telemetry over UDP. */
        snprintf(msg, sizeof msg, "node=sensor-07 round=%lu mean=%.3f crc=%08lx\n",
                 round, stats_mean(&st), (unsigned long)log_crc);
        send_udp_telemetry("172.50.0.1", 9999, msg);
        send_udp_telemetry("172.50.0.2", 9999, msg);

        /* Less frequent internal TCP and HTTP activity. */
        if (round % 3 == 0) {
            tcp_probe("172.50.0.1", "8080");
            http_get("192.168.1.1", "80", "/status");
        }

        /* External lookups and HTTP GETs on port 80, with timeouts. */
        if (round % 5 == 0) {
            for (i = 0; i < external_count; i++)
                http_get(external_hosts[i], "80", "/");
        }

        sleep((unsigned int)(remaining < LOOP_SLEEP_SEC ? remaining : LOOP_SLEEP_SEC));
    }

    return 0;
}
