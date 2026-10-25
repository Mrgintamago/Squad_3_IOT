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
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    3
#define SENSOR_SEED       0x9e66cbbbb001ULL
#define SAMPLE_COUNT      64
#define NET_TIMEOUT_MS    1500
#define EXTERNAL_EVERY    6
#define DATA_DIR          "/tmp/iot_sensor"
#define LOG_PATH          DATA_DIR "/readings.log"
#define LOG_BACKUP_PATH   DATA_DIR "/readings.log.1"
#define STATE_PATH        DATA_DIR "/state.dat"
#define LOG_ROTATE_BYTES  4096L
#define REC_MAX           512

typedef struct {
    double min, max, mean, variance;
} stats_t;

static uint64_t rng_state = SENSOR_SEED;

/* xorshift64* pseudo-random generator for simulated sensor readings */
static uint32_t rng_next(void)
{
    rng_state ^= rng_state >> 12;
    rng_state ^= rng_state << 25;
    rng_state ^= rng_state >> 27;
    return (uint32_t)((rng_state * 0x2545F4914F6CDD1DULL) >> 32);
}

/* CRC-32 (IEEE 802.3) over a buffer */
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

/* Simulated temperature readings in the range 15.0 .. 34.9 C */
static void sample_sensor(double *out, int n)
{
    int i;

    for (i = 0; i < n; i++) {
        uint32_t raw = rng_next() % 200u;
        out[i] = 15.0 + raw / 10.0;
    }
}

static void compute_stats(const double *x, int n, stats_t *st)
{
    double sum = 0.0, sq = 0.0;
    int i;

    st->min = st->max = x[0];
    for (i = 0; i < n; i++) {
        if (x[i] < st->min) st->min = x[i];
        if (x[i] > st->max) st->max = x[i];
        sum += x[i];
    }
    st->mean = sum / n;

    for (i = 0; i < n; i++) {
        double d = x[i] - st->mean;
        sq += d * d;
    }
    st->variance = sq / n;
}

static int build_record(char *buf, size_t cap, unsigned iter,
                        const stats_t *st, uint32_t crc)
{
    return snprintf(buf, cap,
                    "iter=%u min=%.2f max=%.2f mean=%.3f var=%.4f crc=%08lx ts=%ld\n",
                    iter, st->min, st->max, st->mean, st->variance,
                    (unsigned long)crc, (long)time(NULL));
}

/* Parse the mean back out of a record to validate the text form */
static int parse_record_mean(const char *rec, double *mean_out)
{
    const char *p = strstr(rec, "mean=");
    char *end;

    if (!p)
        return -1;
    *mean_out = strtod(p + 5, &end);
    return (end == p + 5) ? -1 : 0;
}

static void set_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = NET_TIMEOUT_MS / 1000;
    tv.tv_usec = (NET_TIMEOUT_MS % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
}

/* Non-blocking connect bounded by NET_TIMEOUT_MS. Returns fd or -1. */
static int connect_timeout(const struct sockaddr *sa, socklen_t salen)
{
    int fd, flags, err = 0;
    socklen_t elen = sizeof err;
    fd_set wset;
    struct timeval tv;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_timeouts(fd);

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, sa, salen) < 0) {
        if (errno != EINPROGRESS)
            goto fail;
        FD_ZERO(&wset);
        FD_SET(fd, &wset);
        tv.tv_sec = NET_TIMEOUT_MS / 1000;
        tv.tv_usec = (NET_TIMEOUT_MS % 1000) * 1000;
        if (select(fd + 1, NULL, &wset, NULL, &tv) <= 0)
            goto fail;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0)
            goto fail;
    }

    fcntl(fd, F_SETFL, flags);
    return fd;

fail:
    close(fd);
    return -1;
}

/* Sends a minimal HTTP/1.0 GET and returns the status code, or -1 */
static int http_get(int fd, const char *host, const char *path)
{
    char req[512], resp[256];
    int len, n, code = -1;

    len = snprintf(req, sizeof req,
                   "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-sensor/1.0\r\n"
                   "Connection: close\r\n\r\n",
                   path, host);
    if (len <= 0 || (size_t)len >= sizeof req)
        return -1;
    if (send(fd, req, (size_t)len, 0) < 0)
        return -1;

    n = (int)recv(fd, resp, sizeof resp - 1, 0);
    if (n > 0) {
        resp[n] = '\0';
        if (sscanf(resp, "HTTP/%*d.%*d %d", &code) != 1)
            code = -1;
    }
    return code;
}

static int make_ipv4_addr(const char *ip, uint16_t port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

/* Fire-and-forget UDP telemetry datagram */
static int udp_telemetry(const char *ip, uint16_t port, const char *msg, size_t len)
{
    struct sockaddr_in sa;
    ssize_t r;
    int fd;

    if (make_ipv4_addr(ip, port, &sa) != 0)
        return -1;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    set_timeouts(fd);
    r = sendto(fd, msg, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return r < 0 ? -1 : 0;
}

/* TCP connection attempt only */
static int tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sa;
    int fd;

    if (make_ipv4_addr(ip, port, &sa) != 0)
        return -1;
    fd = connect_timeout((struct sockaddr *)&sa, sizeof sa);
    if (fd < 0)
        return -1;
    close(fd);
    return 0;
}

/* HTTP GET against an internal address */
static int probe_ip_http(const char *ip, uint16_t port, const char *host, const char *path)
{
    struct sockaddr_in sa;
    int fd, code;

    if (make_ipv4_addr(ip, port, &sa) != 0)
        return -1;
    fd = connect_timeout((struct sockaddr *)&sa, sizeof sa);
    if (fd < 0)
        return -1;
    code = http_get(fd, host, path);
    close(fd);
    return code;
}

/* Resolve a host name, then HTTP GET on port 80 */
static int probe_external_http(const char *host)
{
    struct addrinfo hints, *res = NULL, *rp;
    int fd = -1, code = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;
    for (rp = res; rp != NULL && fd < 0; rp = rp->ai_next)
        fd = connect_timeout(rp->ai_addr, rp->ai_addrlen);
    freeaddrinfo(res);

    if (fd < 0)
        return -1;
    code = http_get(fd, host, "/");
    close(fd);
    return code;
}

static void ensure_dir(void)
{
    mkdir(DATA_DIR, 0700); /* EEXIST is fine */
}

static long file_size(const char *path)
{
    struct stat st;

    if (stat(path, &st) != 0)
        return 0;
    return (long)st.st_size;
}

/* Keep a single backup; rename replaces any previous backup */
static void rotate_log_if_needed(void)
{
    if (file_size(LOG_PATH) > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_BACKUP_PATH);
}

static int append_log(const char *rec)
{
    FILE *f = fopen(LOG_PATH, "a");

    if (!f)
        return -1;
    fputs(rec, f);
    fclose(f);
    return 0;
}

static int write_state(unsigned iter, uint32_t crc, double mean)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return -1;
    fprintf(f, "iter=%u crc=%08lx mean=%.3f\n", iter, (unsigned long)crc, mean);
    fclose(f);
    return 0;
}

static int read_back_state(char *out, size_t cap)
{
    FILE *f = fopen(STATE_PATH, "r");

    if (!f)
        return -1;
    if (!fgets(out, (int)cap, f)) {
        fclose(f);
        return -1;
    }
    fclose(f);
    return 0;
}

static int count_log_lines(void)
{
    FILE *f = fopen(LOG_PATH, "r");
    char line[REC_MAX];
    int lines = 0;

    if (!f)
        return -1;
    while (fgets(line, sizeof line, f))
        lines++;
    fclose(f);
    return lines;
}

int main(void)
{
    stats_t st;
    double samples[SAMPLE_COUNT];
    double parsed_mean = 0.0;
    char rec[REC_MAX], state_line[128];
    unsigned iter = 0;
    time_t start = time(NULL);
    uint32_t crc;

    signal(SIGPIPE, SIG_IGN);
    ensure_dir();

    for (;;) {
        double elapsed = difftime(time(NULL), start);
        int remaining;

        if (elapsed >= RUN_SECONDS)
            break;
        iter++;

        /* Sensor data and CPU work: stats, checksum, format, parse back */
        sample_sensor(samples, SAMPLE_COUNT);
        compute_stats(samples, SAMPLE_COUNT, &st);
        crc = crc32_buf((const unsigned char *)samples, sizeof samples);
        build_record(rec, sizeof rec, iter, &st, crc);
        if (parse_record_mean(rec, &parsed_mean) != 0)
            parsed_mean = 0.0;

        /* Local storage: append, rotate, state file, read back */
        rotate_log_if_needed();
        append_log(rec);
        write_state(iter, crc, parsed_mean);
        if (read_back_state(state_line, sizeof state_line) == 0)
            printf("state: %s", state_line);
        if (iter % 10 == 0)
            remove(LOG_BACKUP_PATH);

        /* Telemetry to internal endpoints */
        udp_telemetry("172.50.0.1", 9000, rec, strlen(rec));
        udp_telemetry("172.50.0.2", 9000, rec, strlen(rec));
        udp_telemetry("192.168.1.1", 9000, rec, strlen(rec));
        tcp_probe("172.50.0.2", 8080);
        probe_ip_http("192.168.1.1", 80, "192.168.1.1", "/status");

        /* Periodic external reachability checks (fail quietly) */
        if (iter % EXTERNAL_EVERY == 1) {
            probe_external_http("www.google.com");
            probe_external_http("www.bing.com");
            probe_external_http("example.com");
        }

        printf("iter %u: records=%d\n", iter, count_log_lines());

        remaining = RUN_SECONDS - (int)difftime(time(NULL), start);
        if (remaining <= 0)
            break;
        sleep(remaining < LOOP_SLEEP_SEC ? (unsigned)remaining : LOOP_SLEEP_SEC);
    }

    /* Cleanup of temporary artifacts inside /tmp only */
    remove(LOG_BACKUP_PATH);
    remove(STATE_PATH);

    return 0;
}
