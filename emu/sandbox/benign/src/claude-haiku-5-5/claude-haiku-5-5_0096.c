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
#define LOOP_SLEEP_SEC    5
#define IO_TIMEOUT_SEC    2
#define READINGS_PER_RUN  20
#define DATA_DIR          "/tmp/iot_telemetry"
#define LOG_FILE          DATA_DIR "/readings.csv"
#define STATE_FILE        DATA_DIR "/state.txt"
#define LOG_MAX_BYTES     (32 * 1024)
#define LOG_KEEP          3
#define LOG_MAX_AGE_SEC   60
#define UDP_PORT          9999
#define HTTP_PORT         80
#define HTTP_READ_CAP     512
#define DEVICE_ID         "owrt-node-01"

static const char *tcp_probe_hosts[] = { "172.50.0.1", "172.50.0.2" };
static const char *udp_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *http_internal_host = "192.168.1.1";
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    size_t n;
    double mean;
    double variance;
    uint32_t crc;
} Stats;

static uint32_t rng_state;

static uint32_t rng_next(void)
{
    rng_state = rng_state * 1103515245u + 12345u;
    return (rng_state >> 16) & 0x7fffu;
}

static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= buf[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void set_io_timeout(int fd)
{
    struct timeval tv;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Non-blocking connect bounded by IO_TIMEOUT_SEC. Returns 0 on success. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t slen)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;
    int err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    if (flags < 0)
        return -1;

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, sa, slen);
    if (rc < 0 && errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = IO_TIMEOUT_SEC;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc > 0) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
            rc = (err == 0) ? 0 : -1;
        } else {
            rc = -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return rc;
}

static int make_addr(const char *ip, int port, struct sockaddr_in *sin)
{
    memset(sin, 0, sizeof *sin);
    sin->sin_family = AF_INET;
    sin->sin_port = htons((uint16_t)port);
    return inet_pton(AF_INET, ip, &sin->sin_addr) == 1 ? 0 : -1;
}

static void send_telemetry(const char *ip, const char *payload, size_t len)
{
    struct sockaddr_in sin;
    int fd;

    if (make_addr(ip, UDP_PORT, &sin) != 0)
        return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    set_io_timeout(fd);
    sendto(fd, payload, len, 0, (struct sockaddr *)&sin, sizeof sin);
    close(fd);
}

static int tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sin;
    int fd, rc;

    if (make_addr(ip, port, &sin) != 0)
        return -1;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_io_timeout(fd);
    rc = connect_timeout(fd, (struct sockaddr *)&sin, sizeof sin);
    close(fd);
    return rc;
}

/* Sends a minimal HTTP/1.0 GET and reads the start of the reply. */
static int http_get(const struct sockaddr *sa, socklen_t slen, const char *host)
{
    char req[256];
    char resp[HTTP_READ_CAP];
    int fd;
    int len;
    int rc = -1;
    ssize_t got;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_io_timeout(fd);
    if (connect_timeout(fd, sa, slen) != 0)
        goto out;

    len = snprintf(req, sizeof req,
                   "GET / HTTP/1.0\r\nHost: %s\r\n"
                   "User-Agent: owrt-telemetry/1.0\r\nConnection: close\r\n\r\n",
                   host);
    if (len < 0 || (size_t)len >= sizeof req)
        goto out;
    if (send(fd, req, (size_t)len, 0) != len)
        goto out;

    got = recv(fd, resp, sizeof resp, 0);
    if (got > 0)
        rc = (int)got;
out:
    close(fd);
    return rc;
}

static int http_internal(const char *ip)
{
    struct sockaddr_in sin;

    if (make_addr(ip, HTTP_PORT, &sin) != 0)
        return -1;
    return http_get((struct sockaddr *)&sin, sizeof sin, ip);
}

/* Resolution is bounded by the resolver settings in /etc/resolv.conf. */
static int http_external(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *p;
    int rc = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;
    for (p = res; p != NULL && rc < 0; p = p->ai_next)
        rc = http_get(p->ai_addr, p->ai_addrlen, host);
    freeaddrinfo(res);
    return rc;
}

static void ensure_data_dir(void)
{
    /* If this fails, later fopen() calls fail quietly. */
    mkdir(DATA_DIR, 0755);
}

static void append_readings(time_t now)
{
    FILE *fp = fopen(LOG_FILE, "a");
    int i;

    if (fp == NULL)
        return;
    for (i = 0; i < READINGS_PER_RUN; i++) {
        double temp = 40.0 + ((double)rng_next() / 32767.0 - 0.5) * 6.0;
        fprintf(fp, "%ld,%.3f\n", (long)(now + i), temp);
    }
    fclose(fp);
}

static void rotate_logs(void)
{
    struct stat st;
    char from[256];
    char to[256];
    int i;

    if (stat(LOG_FILE, &st) != 0 || st.st_size < LOG_MAX_BYTES)
        return;

    for (i = LOG_KEEP; i > 1; i--) {
        snprintf(from, sizeof from, "%s.%d", LOG_FILE, i - 1);
        snprintf(to, sizeof to, "%s.%d", LOG_FILE, i);
        rename(from, to);
    }
    rename(LOG_FILE, LOG_FILE ".1");
}

static void expire_rotated_logs(void)
{
    struct stat st;
    char path[256];
    time_t now = time(NULL);
    int i;

    for (i = 1; i <= LOG_KEEP; i++) {
        snprintf(path, sizeof path, "%s.%d", LOG_FILE, i);
        if (stat(path, &st) == 0 && difftime(now, st.st_mtime) > LOG_MAX_AGE_SEC)
            unlink(path);
    }
}

/* Reads the current log back and computes count, mean, variance and CRC. */
static int summarize_log(Stats *out)
{
    static unsigned char log_buf[LOG_MAX_BYTES + 4096];
    FILE *fp = fopen(LOG_FILE, "r");
    size_t len;
    double sum = 0.0;
    double sumsq = 0.0;
    char *p;
    char *line_end;

    memset(out, 0, sizeof *out);
    if (fp == NULL)
        return -1;

    len = fread(log_buf, 1, sizeof log_buf - 1, fp);
    fclose(fp);
    log_buf[len] = '\0';
    out->crc = crc32_buf(log_buf, len);

    p = (char *)log_buf;
    while ((line_end = strchr(p, '\n')) != NULL) {
        char *comma = strchr(p, ',');
        if (comma != NULL && comma < line_end) {
            double v = strtod(comma + 1, NULL);
            sum += v;
            sumsq += v * v;
            out->n++;
        }
        p = line_end + 1;
    }

    if (out->n > 0) {
        out->mean = sum / (double)out->n;
        out->variance = sumsq / (double)out->n - out->mean * out->mean;
        if (out->variance < 0.0)
            out->variance = 0.0;
    }
    return 0;
}

static unsigned int read_state_seq(void)
{
    FILE *fp = fopen(STATE_FILE, "r");
    char line[64];
    unsigned int seq = 0;

    if (fp == NULL)
        return 0;
    while (fgets(line, sizeof line, fp) != NULL) {
        if (sscanf(line, "seq=%u", &seq) == 1)
            break;
    }
    fclose(fp);
    return seq;
}

static void write_state(unsigned int seq, const Stats *s)
{
    FILE *fp = fopen(STATE_FILE, "w");

    if (fp == NULL)
        return;
    fprintf(fp,
            "device=%s\nseq=%u\nsamples=%lu\nmean=%.3f\nvariance=%.4f\ncrc32=%08lx\n",
            DEVICE_ID, seq, (unsigned long)s->n, s->mean, s->variance,
            (unsigned long)s->crc);
    fclose(fp);
}

static void network_round(unsigned int seq, const Stats *s)
{
    char payload[192];
    int n;
    size_t i;

    n = snprintf(payload, sizeof payload,
                 "dev=%s seq=%u samples=%lu mean=%.3f crc=%08lx\n",
                 DEVICE_ID, seq, (unsigned long)s->n, s->mean,
                 (unsigned long)s->crc);
    if (n < 0)
        return;

    for (i = 0; i < sizeof udp_hosts / sizeof udp_hosts[0]; i++)
        send_telemetry(udp_hosts[i], payload, (size_t)n);

    for (i = 0; i < sizeof tcp_probe_hosts / sizeof tcp_probe_hosts[0]; i++)
        tcp_probe(tcp_probe_hosts[i], HTTP_PORT);

    http_internal(http_internal_host);

    for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++)
        http_external(external_hosts[i]);
}

int main(void)
{
    time_t start = time(NULL);
    unsigned int prev_seq;
    unsigned int seq;
    Stats stats;

    rng_state = (uint32_t)start ^ ((uint32_t)getpid() << 8);
    ensure_data_dir();
    prev_seq = read_state_seq();

    for (;;) {
        double elapsed = difftime(time(NULL), start);
        double left;

        if (elapsed >= RUN_SECONDS)
            break;

        seq = prev_seq + 1;

        append_readings(time(NULL));
        rotate_logs();
        if (summarize_log(&stats) != 0)
            memset(&stats, 0, sizeof stats);
        write_state(seq, &stats);

        network_round(seq, &stats);
        expire_rotated_logs();
        prev_seq = seq;

        left = RUN_SECONDS - difftime(time(NULL), start);
        if (left <= 0)
            break;
        sleep(left < LOOP_SLEEP_SEC ? (unsigned int)left : LOOP_SLEEP_SEC);
    }

    return 0;
}
