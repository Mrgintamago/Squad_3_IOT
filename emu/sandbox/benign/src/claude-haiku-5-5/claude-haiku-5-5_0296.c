/*
 * telemetry_logger.c - log rotation, sensor telemetry and connectivity checks
 * for an OpenWrt device. Runs for about 120 seconds, then exits with 0.
 */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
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
#define LOOP_PAUSE_SEC    5
#define NET_TIMEOUT_SEC   2
#define READING_COUNT     64
#define READINGS_MAX_LINES 200
#define TCP_PROBE_PORT    8080
#define UDP_TELEM_PORT    9999
#define RNG_SEED          0xB88790DFu

#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_ROTATED_PATH  "/tmp/iot_telemetry.log.1"
#define READINGS_PATH     "/tmp/iot_readings.csv"
#define STATE_PATH        "/tmp/iot_state.dat"
#define LOG_MAX_BYTES     4096L
#define LOG_MAX_AGE_SEC   60L

static const char *const internal_hosts[] = {
    "172.50.0.1", "172.50.0.2", "192.168.1.1"
};

static const char *const external_hosts[] = {
    "www.google.com", "www.bing.com", "example.com"
};

static time_t log_started_at;

/* ---------- logging and log rotation ---------- */

static void log_line(const char *msg)
{
    struct stat st;
    time_t now = time(NULL);
    FILE *fp;

    if (stat(LOG_PATH, &st) == 0) {
        if (st.st_size >= LOG_MAX_BYTES ||
            (st.st_size > 0 && (long)(now - log_started_at) >= LOG_MAX_AGE_SEC)) {
            remove(LOG_ROTATED_PATH);
            rename(LOG_PATH, LOG_ROTATED_PATH);
            log_started_at = now;
        }
    }

    fp = fopen(LOG_PATH, "a");
    if (!fp)
        return;
    fprintf(fp, "%ld %s\n", (long)now, msg);
    fclose(fp);
}

/* ---------- state file ---------- */

static void load_state(unsigned long *iteration, unsigned int *rng)
{
    FILE *fp = fopen(STATE_PATH, "r");
    unsigned long it = 0;
    unsigned int s = 0;

    if (fp) {
        if (fscanf(fp, "%lu %u", &it, &s) != 2) {
            it = 0;
            s = 0;
        }
        fclose(fp);
    }

    *iteration = it;
    *rng = s ? s : RNG_SEED;
}

static void save_state(unsigned long iteration, unsigned int rng)
{
    FILE *fp = fopen(STATE_PATH, "w");

    if (!fp)
        return;
    fprintf(fp, "%lu %u\n", iteration, rng);
    fclose(fp);
}

/* ---------- CPU work: PRNG, checksum, statistics ---------- */

static unsigned int xorshift32(unsigned int *s)
{
    unsigned int x = *s;

    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

static unsigned int crc32_buf(const unsigned char *buf, size_t len)
{
    unsigned int crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= buf[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    return ~crc;
}

/* ---------- disk work: readings file ---------- */

static int readback_readings(double *last_mean, long *lines)
{
    FILE *fp = fopen(READINGS_PATH, "r");
    char buf[256];
    char *comma;

    *lines = 0;
    *last_mean = 0.0;
    if (!fp)
        return -1;

    while (fgets(buf, sizeof buf, fp)) {
        (*lines)++;
        comma = strchr(buf, ',');
        if (comma)
            *last_mean = strtod(comma + 1, NULL);
    }
    fclose(fp);
    return 0;
}

static void sensor_cycle(unsigned long iteration, unsigned int *rng)
{
    double values[READING_COUNT];
    double sum = 0.0, sq = 0.0, mean, var, min = 0.0, max = 0.0;
    char csv[1024];
    char msg[160];
    size_t off = 0;
    unsigned int crc;
    FILE *fp;
    double last_mean = 0.0;
    long lines = 0;
    int i, n;

    for (i = 0; i < READING_COUNT; i++) {
        values[i] = 20.0 + (xorshift32(rng) % 1000u) / 100.0;
        sum += values[i];
        sq += values[i] * values[i];
        if (i == 0 || values[i] < min)
            min = values[i];
        if (i == 0 || values[i] > max)
            max = values[i];
    }

    mean = sum / READING_COUNT;
    var = sq / READING_COUNT - mean * mean;
    if (var < 0.0)
        var = 0.0;

    for (i = 0; i < READING_COUNT; i++) {
        n = snprintf(csv + off, sizeof csv - off, "%.2f;", values[i]);
        if (n < 0 || off + (size_t)n >= sizeof csv)
            break;
        off += (size_t)n;
    }
    crc = crc32_buf((const unsigned char *)csv, off);

    fp = fopen(READINGS_PATH, "a");
    if (fp) {
        fprintf(fp, "%lu,%.3f,%.3f,%.3f,%08x\n", iteration, mean, min, max, crc);
        fclose(fp);
    }

    if (readback_readings(&last_mean, &lines) == 0 && lines > READINGS_MAX_LINES)
        remove(READINGS_PATH);

    snprintf(msg, sizeof msg,
             "sensor it=%lu mean=%.3f stddev=%.3f crc=%08x lines=%ld last_mean=%.3f",
             iteration, mean, var, crc, lines, last_mean);
    log_line(msg);
}

/* ---------- networking helpers ---------- */

static void set_socket_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_with_timeout(int fd, const struct sockaddr *sa, socklen_t len)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int err = 0;
    int rc;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    if (flags < 0)
        return -1;

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, sa, len);

    if (rc < 0 && errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = NET_TIMEOUT_SEC;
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

static void send_udp_telemetry(const char *ip, unsigned long iteration)
{
    struct sockaddr_in sa;
    char payload[64];
    int fd, len;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(UDP_TELEM_PORT);

    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        len = snprintf(payload, sizeof payload, "TELEM it=%lu dev=gw\n", iteration);
        if (len > 0)
            sendto(fd, payload, (size_t)len, 0, (struct sockaddr *)&sa, sizeof sa);
    }
    close(fd);
}

static int tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    int fd, rc;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    set_socket_timeouts(fd);

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    rc = connect_with_timeout(fd, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return rc;
}

/*
 * Resolves host (name or dotted IPv4), connects to port 80 and performs
 * a simple HTTP/1.0 GET. Returns the HTTP status code, or -1 on failure.
 */
static int http_get(const char *host)
{
    struct addrinfo hints, *res = NULL, *ai;
    char req[256];
    char resp[512];
    char drain[256];
    int fd = -1;
    int rc, reqlen, code = -1, chunks = 0;
    ssize_t first;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        set_socket_timeouts(fd);
        if (connect_with_timeout(fd, ai->ai_addr, ai->ai_addrlen) == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);

    if (fd < 0)
        return -1;

    reqlen = snprintf(req, sizeof req,
                      "GET / HTTP/1.0\r\nHost: %s\r\n"
                      "User-Agent: iot-telemetry/1.0\r\n"
                      "Connection: close\r\n\r\n", host);
    if (reqlen <= 0 || send(fd, req, (size_t)reqlen, 0) != reqlen) {
        close(fd);
        return -1;
    }

    first = recv(fd, resp, sizeof resp - 1, 0);
    if (first > 0) {
        resp[first] = '\0';
        rc = sscanf(resp, "HTTP/%*d.%*d %d", &code);
        if (rc != 1)
            code = -1;
        while (chunks < 8 && recv(fd, drain, sizeof drain, 0) > 0)
            chunks++;
    }

    close(fd);
    return code;
}

/* ---------- main loop ---------- */

static void log_result(const char *what, const char *target, int ok)
{
    char msg[160];

    snprintf(msg, sizeof msg, "%s %s %s", what, target, ok ? "ok" : "unreachable");
    log_line(msg);
}

int main(void)
{
    unsigned long iteration = 0;
    unsigned int rng = RNG_SEED;
    time_t start = time(NULL);
    long elapsed, remaining, pause;
    char msg[160];
    size_t i;
    int code;

    load_state(&iteration, &rng);
    log_started_at = start;
    log_line("telemetry task start");

    for (;;) {
        elapsed = (long)(time(NULL) - start);
        if (elapsed >= RUN_SECONDS)
            break;

        iteration++;
        sensor_cycle(iteration, &rng);

        for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
            send_udp_telemetry(internal_hosts[i], iteration);

            log_result("tcp_probe", internal_hosts[i],
                       tcp_probe(internal_hosts[i], TCP_PROBE_PORT) == 0);

            code = http_get(internal_hosts[i]);
            snprintf(msg, sizeof msg, "http_get %s status=%d", internal_hosts[i], code);
            log_line(msg);
        }

        for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
            code = http_get(external_hosts[i]);
            snprintf(msg, sizeof msg, "http_get %s status=%d", external_hosts[i], code);
            log_line(msg);
        }

        save_state(iteration, rng);

        remaining = RUN_SECONDS - (long)(time(NULL) - start);
        if (remaining <= 0)
            break;
        pause = (remaining < LOOP_PAUSE_SEC) ? remaining : LOOP_PAUSE_SEC;
        sleep((unsigned int)pause);
    }

    log_line("telemetry task done");
    return 0;
}
