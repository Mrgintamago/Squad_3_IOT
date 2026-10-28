#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <math.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS        120
#define SEED               0x240df42c9abaULL
#define TELEMETRY_PORT     5683
#define HTTP_PORT          80
#define IO_TIMEOUT_MS     2000
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_ROT_PATH      "/tmp/iot_telemetry.log.1"
#define STATE_PATH        "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES  4096
#define STATS_WINDOW      16
#define LINE_MAX_LEN      192

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

/* ---------- deterministic pseudo-random generator (xorshift64*) ---------- */

static uint64_t rng_state = SEED;

static uint32_t rng_next(void)
{
    rng_state ^= rng_state >> 12;
    rng_state ^= rng_state << 25;
    rng_state ^= rng_state >> 27;
    return (uint32_t)((rng_state * 0x2545F4914F6CDD1DULL) >> 32);
}

static double rng_unit(void)
{
    return rng_next() / 4294967296.0;
}

/* ---------- simulated sensors ---------- */

typedef struct {
    double temp_c;
    double humidity;
} reading_t;

static reading_t sensor_read(const reading_t *prev)
{
    reading_t r;

    r.temp_c = prev->temp_c + (rng_unit() - 0.5) * 0.6;
    r.humidity = prev->humidity + (rng_unit() - 0.5) * 1.5;

    if (r.humidity < 20.0) r.humidity = 20.0;
    if (r.humidity > 95.0) r.humidity = 95.0;

    return r;
}

/* ---------- CPU work: checksum, statistics, parsing ---------- */

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

typedef struct {
    double window[STATS_WINDOW];
    size_t count;
    size_t head;
} stats_t;

static void stats_push(stats_t *s, double v)
{
    s->window[s->head] = v;
    s->head = (s->head + 1) % STATS_WINDOW;
    if (s->count < STATS_WINDOW)
        s->count++;
}

static void stats_summary(const stats_t *s, double *mean, double *stddev)
{
    double sum = 0.0, var = 0.0;
    size_t i;

    if (s->count == 0) {
        *mean = 0.0;
        *stddev = 0.0;
        return;
    }

    for (i = 0; i < s->count; i++)
        sum += s->window[i];
    *mean = sum / (double)s->count;

    for (i = 0; i < s->count; i++) {
        double d = s->window[i] - *mean;
        var += d * d;
    }
    *stddev = sqrt(var / (double)s->count);
}

static int parse_line(const char *line, unsigned *seq, double *t, double *h)
{
    return sscanf(line, "dev=%*[^;];seq=%u;t=%lf;h=%lf", seq, t, h) == 3;
}

/* ---------- disk activity under /tmp ---------- */

static void log_append(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

static size_t log_count_lines(void)
{
    FILE *f = fopen(LOG_PATH, "r");
    char buf[LINE_MAX_LEN];
    size_t n = 0;

    if (!f)
        return 0;
    while (fgets(buf, sizeof buf, f))
        n++;
    fclose(f);
    return n;
}

static void log_rotate_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_ROT_PATH);
}

static void state_save(unsigned seq, const reading_t *r)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "%u %.3f %.3f\n", seq, r->temp_c, r->humidity);
    fclose(f);
}

static int state_load(unsigned *seq, reading_t *r)
{
    FILE *f = fopen(STATE_PATH, "r");
    int ok;

    if (!f)
        return -1;
    ok = fscanf(f, "%u %lf %lf", seq, &r->temp_c, &r->humidity) == 3;
    fclose(f);
    return ok ? 0 : -1;
}

/* ---------- network activity (bounded by timeouts) ---------- */

static void set_socket_timeouts(int fd, int timeout_ms)
{
    struct timeval tv;

    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_timeout(const char *ip, int port, int timeout_ms)
{
    struct sockaddr_in sa;
    struct pollfd pfd;
    socklen_t len;
    int fd, flags, rc, err = 0;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;
        if (poll(&pfd, 1, timeout_ms) <= 0) {
            close(fd);
            return -1;
        }
        len = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    set_socket_timeouts(fd, timeout_ms);
    return fd;
}

static void udp_send_telemetry(const char *ip, const char *msg, size_t len)
{
    struct sockaddr_in sa;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    set_socket_timeouts(fd, IO_TIMEOUT_MS);

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, msg, len, 0, (struct sockaddr *)&sa, sizeof sa);

    close(fd);
}

static void http_get(const char *ip, const char *host_header)
{
    char req[256];
    char resp[256];
    int fd, n;
    ssize_t r;

    fd = connect_timeout(ip, HTTP_PORT, IO_TIMEOUT_MS);
    if (fd < 0)
        return;

    n = snprintf(req, sizeof req,
                 "GET / HTTP/1.0\r\nHost: %s\r\n"
                 "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                 host_header);
    if (n > 0)
        send(fd, req, (size_t)n, 0);

    r = recv(fd, resp, sizeof resp - 1, 0);
    if (r > 0) {
        resp[r] = '\0';
        /* Only the status line is of interest for telemetry. */
        resp[strcspn(resp, "\r\n")] = '\0';
    }

    close(fd);
}

static int resolve_ipv4(const char *host, char *out, size_t outlen)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct sockaddr_in *sin;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;

    sin = (struct sockaddr_in *)res->ai_addr;
    if (inet_ntop(AF_INET, &sin->sin_addr, out, (socklen_t)outlen) == NULL) {
        freeaddrinfo(res);
        return -1;
    }

    freeaddrinfo(res);
    return 0;
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    reading_t cur = { 22.0, 45.0 };
    stats_t stats;
    unsigned seq = 0;
    size_t i;

    memset(&stats, 0, sizeof stats);

    if (state_load(&seq, &cur) != 0) {
        seq = 0;
        cur.temp_c = 22.0 + (rng_unit() - 0.5) * 2.0;
        cur.humidity = 45.0 + (rng_unit() - 0.5) * 10.0;
    }

    for (;;) {
        time_t now = time(NULL);
        double elapsed = difftime(now, start);
        double remaining = RUN_SECONDS - elapsed;
        char body[LINE_MAX_LEN];
        char line[LINE_MAX_LEN];
        char parse_copy[LINE_MAX_LEN];
        double mean, stddev, t_parsed, h_parsed;
        unsigned seq_parsed;
        uint32_t crc;
        int body_len;

        if (remaining <= 0.0)
            break;

        seq++;

        /* Sensor read and CPU-side processing. */
        cur = sensor_read(&cur);
        stats_push(&stats, cur.temp_c);
        stats_summary(&stats, &mean, &stddev);

        body_len = snprintf(body, sizeof body,
                            "dev=esp-%04x;seq=%u;t=%.2f;h=%.2f;mean=%.2f;sd=%.3f",
                            (unsigned)(rng_next() & 0xFFFFu), seq,
                            cur.temp_c, cur.humidity, mean, stddev);
        if (body_len < 0 || (size_t)body_len >= sizeof body)
            body_len = (int)strlen(body);

        crc = crc32_buf((const unsigned char *)body, (size_t)body_len);
        snprintf(line, sizeof line, "%s;crc=%08x\n", body, (unsigned)crc);

        /* Round-trip the line through the parser to exercise string handling. */
        strncpy(parse_copy, line, sizeof parse_copy - 1);
        parse_copy[sizeof parse_copy - 1] = '\0';
        if (parse_line(parse_copy, &seq_parsed, &t_parsed, &h_parsed) &&
            seq_parsed != seq)
            fprintf(stderr, "sequence mismatch after parse\n");

        /* Disk activity in /tmp: append, rotate, verify, occasionally clean up. */
        log_append(line);
        log_rotate_if_needed();
        (void)log_count_lines();
        state_save(seq, &cur);
        if ((rng_next() % 4u) == 0u)
            remove(LOG_ROT_PATH);

        /* Network activity: UDP telemetry to internal devices on a few iterations. */
        if (seq % 3u == 0u) {
            for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++)
                udp_send_telemetry(internal_hosts[i], line, strlen(line));
        }

        /* TCP connection attempts and a simple HTTP request to internal hosts. */
        if (seq % 4u == 0u) {
            for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
                int fd = connect_timeout(internal_hosts[i], HTTP_PORT, IO_TIMEOUT_MS);
                if (fd >= 0)
                    close(fd);
            }
            http_get("192.168.1.1", "192.168.1.1");
        }

        /* External lookups followed by HTTP GET on port 80. */
        if (seq % 5u == 0u) {
            size_t idx = (size_t)(seq / 5u) % (sizeof external_hosts / sizeof external_hosts[0]);
            char ip[INET_ADDRSTRLEN];

            if (resolve_ipv4(external_hosts[idx], ip, sizeof ip) == 0)
                http_get(ip, external_hosts[idx]);
        }

        /* Sleep between iterations without overshooting the total run time. */
        remaining = RUN_SECONDS - difftime(time(NULL), start);
        if (remaining <= 0.0)
            break;
        sleep((unsigned)(remaining < 5.0 ? (remaining < 1.0 ? 1.0 : remaining) : 5.0));
    }

    return 0;
}
