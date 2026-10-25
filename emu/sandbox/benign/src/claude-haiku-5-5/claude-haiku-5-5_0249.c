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
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS       120
#define CONF_PATH         "/tmp/iot_device.conf"
#define CONF_TMP_PATH     "/tmp/iot_device.conf.tmp"
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_ROTATED_PATH  "/tmp/iot_telemetry.log.1"
#define LOG_ROTATE_BYTES  8192
#define NET_TIMEOUT_SEC   2
#define NSAMPLES          32
#define SEED_STR          "523ee55e39d2"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static uint32_t rng_state;

static uint32_t rng_next(void)
{
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static void rng_seed_from_string(const char *s)
{
    uint32_t h = 2166136261u;
    for (; *s; s++) {
        h ^= (unsigned char)*s;
        h *= 16777619u;
    }
    rng_state = h ? h : 1u;
}

static uint16_t fletcher16(const unsigned char *data, size_t len)
{
    uint16_t s1 = 0, s2 = 0;
    for (size_t i = 0; i < len; i++) {
        s1 = (uint16_t)((s1 + data[i]) % 255);
        s2 = (uint16_t)((s2 + s1) % 255);
    }
    return (uint16_t)((s2 << 8) | s1);
}

static void timestamp(char *buf, size_t n)
{
    time_t now = time(NULL);
    struct tm tmv;
    gmtime_r(&now, &tmv);
    strftime(buf, n, "%Y-%m-%dT%H:%M:%SZ", &tmv);
}

/* Read config, update counter and last_sync, write back atomically within /tmp. */
static void sync_config(void)
{
    char line[256], ts[32];
    long counter = 0;
    FILE *in = fopen(CONF_PATH, "r");
    FILE *out = fopen(CONF_TMP_PATH, "w");

    if (!out) {
        if (in) fclose(in);
        return;
    }
    if (in) {
        while (fgets(line, sizeof line, in)) {
            if (strncmp(line, "counter=", 8) == 0) {
                counter = strtol(line + 8, NULL, 10);
                continue;
            }
            if (strncmp(line, "last_sync=", 10) == 0 || strncmp(line, "seed=", 5) == 0)
                continue;
            fputs(line, out);
            if (strchr(line, '\n') == NULL)
                fputc('\n', out);
        }
        fclose(in);
    } else {
        fputs("device_id=iot-node-01\nreport_interval=5\n", out);
    }

    counter++;
    timestamp(ts, sizeof ts);
    fprintf(out, "counter=%ld\nlast_sync=%s\nseed=%s\n", counter, ts, SEED_STR);
    fclose(out);
    rename(CONF_TMP_PATH, CONF_PATH);
}

/* Simulated temperature readings, summarised as mean / stddev / min / max. */
static void sensor_stats(double *mean, double *sd, double *mn, double *mx)
{
    double s[NSAMPLES], sum = 0.0, sq = 0.0;
    *mn = 1e9;
    *mx = -1e9;
    for (int i = 0; i < NSAMPLES; i++) {
        s[i] = 20.0 + (rng_next() % 1000) / 100.0;
        sum += s[i];
        if (s[i] < *mn) *mn = s[i];
        if (s[i] > *mx) *mx = s[i];
    }
    *mean = sum / NSAMPLES;
    for (int i = 0; i < NSAMPLES; i++) {
        double d = s[i] - *mean;
        sq += d * d;
    }
    *sd = sq / NSAMPLES;
    /* Integer square root approximation via Newton iterations. */
    double r = *sd;
    if (r > 0.0) {
        for (int i = 0; i < 20; i++)
            r = 0.5 * (r + *sd / r);
    }
    *sd = r;
}

static size_t build_packet(unsigned char *buf, size_t cap, uint32_t seq, double mean, double sd)
{
    int n = snprintf((char *)buf, cap, "seq=%u;mean=%.2f;sd=%.2f;", seq, mean, sd);
    uint16_t ck = fletcher16(buf, (size_t)n);
    n += snprintf((char *)buf + n, cap - (size_t)n, "ck=%04x\n", ck);
    return (size_t)n;
}

static void send_udp_telemetry(const unsigned char *pkt, size_t len)
{
    for (size_t i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
        struct sockaddr_in sin;
        memset(&sin, 0, sizeof sin);
        sin.sin_family = AF_INET;
        sin.sin_port = htons(9000);
        if (inet_pton(AF_INET, internal_hosts[i], &sin.sin_addr) != 1)
            continue;
        int fd = socket(AF_INET, SOCK_DGRAM, 0);
        if (fd < 0)
            continue;
        sendto(fd, pkt, len, 0, (struct sockaddr *)&sin, sizeof sin);
        close(fd);
    }
}

/* Non-blocking connect with timeout. Returns connected fd or -1. */
static int tcp_connect_timeout(const struct sockaddr *sa, socklen_t salen, int timeout_sec)
{
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, sa, salen);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { timeout_sec, 0 };
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t el = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    struct timeval io = { timeout_sec, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
    return fd;
}

/* Sends a simple HTTP/1.0 GET and returns the status code, or -1. */
static int http_get_fd(int fd, const char *host, const char *path)
{
    char req[256], resp[512];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-node/1.0\r\n"
                     "Connection: close\r\n\r\n", path, host);
    if (n <= 0 || send(fd, req, (size_t)n, 0) < 0)
        return -1;

    ssize_t got = recv(fd, resp, sizeof resp - 1, 0);
    if (got <= 0)
        return -1;
    resp[got] = '\0';

    if (strncmp(resp, "HTTP/", 5) == 0) {
        const char *sp = strchr(resp, ' ');
        if (sp)
            return atoi(sp + 1);
    }
    return -1;
}

static void probe_internal(void)
{
    for (size_t i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
        struct sockaddr_in sin;
        memset(&sin, 0, sizeof sin);
        sin.sin_family = AF_INET;
        sin.sin_port = htons(80);
        if (inet_pton(AF_INET, internal_hosts[i], &sin.sin_addr) != 1)
            continue;

        int fd = tcp_connect_timeout((struct sockaddr *)&sin, sizeof sin, NET_TIMEOUT_SEC);
        if (fd < 0)
            continue;
        http_get_fd(fd, internal_hosts[i], "/status");
        close(fd);
    }
}

/* Resolve host, then HTTP GET on port 80. Returns status code or -1. */
static int fetch_external(const char *host)
{
    struct addrinfo hints, *res = NULL, *ai;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;

    int status = -1;
    for (ai = res; ai; ai = ai->ai_next) {
        int fd = tcp_connect_timeout(ai->ai_addr, ai->ai_addrlen, NET_TIMEOUT_SEC);
        if (fd < 0)
            continue;
        status = http_get_fd(fd, host, "/");
        close(fd);
        break;
    }
    freeaddrinfo(res);
    return status;
}

static void append_log(const char *msg)
{
    char ts[32];
    timestamp(ts, sizeof ts);
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%s %s\n", ts, msg);
    fclose(f);
}

/* Read the log back and return the number of lines it holds. */
static long count_log_lines(void)
{
    char line[256];
    long lines = 0;
    FILE *f = fopen(LOG_PATH, "r");
    if (!f)
        return 0;
    while (fgets(line, sizeof line, f))
        lines++;
    fclose(f);
    return lines;
}

static void rotate_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        unlink(LOG_ROTATED_PATH);
        rename(LOG_PATH, LOG_ROTATED_PATH);
    }
}

int main(void)
{
    time_t start = time(NULL);
    long iter = 0;
    uint32_t seq = 0;

    rng_seed_from_string(SEED_STR);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        char msg[128];
        unsigned char pkt[256];
        double mean, sd, mn, mx;

        iter++;
        seq++;

        sync_config();

        sensor_stats(&mean, &sd, &mn, &mx);
        size_t plen = build_packet(pkt, sizeof pkt, seq, mean, sd);
        send_udp_telemetry(pkt, plen);

        probe_internal();

        for (size_t i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
            int status = fetch_external(external_hosts[i]);
            snprintf(msg, sizeof msg, "ext host=%s status=%d", external_hosts[i], status);
            append_log(msg);
        }

        snprintf(msg, sizeof msg, "iter=%ld mean=%.2f sd=%.2f min=%.2f max=%.2f",
                 iter, mean, sd, mn, mx);
        append_log(msg);

        rotate_if_needed();

        if (iter % 7 == 0) {
            long n = count_log_lines();
            snprintf(msg, sizeof msg, "housekeeping lines=%ld", n);
            append_log(msg);
            unlink(LOG_ROTATED_PATH);
        }

        time_t elapsed = time(NULL) - start;
        if (elapsed >= RUN_SECONDS)
            break;

        int pause = 3 + (int)(rng_next() % 4);
        long remaining = RUN_SECONDS - (long)elapsed;
        if (pause > remaining)
            pause = (int)remaining;
        if (pause > 0)
            sleep((unsigned)pause);
    }

    return 0;
}
