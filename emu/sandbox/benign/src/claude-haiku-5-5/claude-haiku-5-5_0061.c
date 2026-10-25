/* device_telemetry.c - sensor logger and telemetry agent for OpenWrt (musl) */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define WORK_DIR            "/tmp/iot_telemetry"
#define LOG_PATH            WORK_DIR "/device.log"
#define READINGS_PATH       WORK_DIR "/readings.csv"
#define STATE_PATH          WORK_DIR "/state.dat"
#define RUN_SECONDS         120
#define LOOP_PAUSE_SEC      10
#define LOG_ROTATE_BYTES    (16 * 1024)
#define READINGS_ROTATE_BYTES (8 * 1024)
#define SAMPLES_PER_ITER    64
#define CONNECT_TIMEOUT_MS  2000
#define IO_TIMEOUT_SEC      3
#define TELEMETRY_PORT      9000
#define SYNC_EVERY          3
#define SEED                0x039f69362c37ULL

typedef struct {
    double mean;
    double min;
    double max;
    double var;
} stats_t;

static uint64_t rng_state = SEED;
static int iteration = 0;
static unsigned int last_crc = 0;
static int sync_ok_count = 0;

/* ---------- utilities ---------- */

static uint64_t rng_next(void)
{
    /* xorshift64 */
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static double rng_unit(void)
{
    return (double)(rng_next() % 100000ULL) / 100000.0;
}

static void log_event(const char *fmt, ...)
{
    char stamp[32];
    time_t now = time(NULL);
    struct tm tmv;
    va_list ap;
    FILE *fp;

    gmtime_r(&now, &tmv);
    strftime(stamp, sizeof stamp, "%Y-%m-%dT%H:%M:%SZ", &tmv);

    fp = fopen(LOG_PATH, "a");
    if (!fp)
        return;
    fprintf(fp, "%s [iter %d] ", stamp, iteration);
    va_start(ap, fmt);
    vfprintf(fp, fmt, ap);
    va_end(ap);
    fputc('\n', fp);
    fclose(fp);
}

static unsigned int crc32_buf(const unsigned char *data, size_t len)
{
    unsigned int crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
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
        if (v[i] < s->min)
            s->min = v[i];
        if (v[i] > s->max)
            s->max = v[i];
    }
    s->mean = sum / (double)n;
    for (i = 0; i < n; i++) {
        double d = v[i] - s->mean;
        sq += d * d;
    }
    s->var = sq / (double)n;
}

/* ---------- state and file housekeeping ---------- */

static void load_state(void)
{
    FILE *fp = fopen(STATE_PATH, "r");
    int it = 0, ok = 0;
    unsigned int crc = 0;

    if (!fp)
        return;
    if (fscanf(fp, "%d %u %d", &it, &crc, &ok) == 3) {
        iteration = it;
        last_crc = crc;
        sync_ok_count = ok;
    }
    fclose(fp);
}

static void save_state(void)
{
    FILE *fp = fopen(STATE_PATH, "w");

    if (!fp)
        return;
    fprintf(fp, "%d %u %d\n", iteration, last_crc, sync_ok_count);
    fflush(fp);
    fsync(fileno(fp));
    fclose(fp);
}

static void rotate_files_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        rename(LOG_PATH, LOG_PATH ".1");   /* replaces previous .1 */
        log_event("log rotated");
    }

    if (stat(READINGS_PATH, &st) == 0 && st.st_size > READINGS_ROTATE_BYTES)
        rename(READINGS_PATH, WORK_DIR "/readings.csv.1");

    if (iteration % 5 == 4) {
        /* occasional cleanup of the rotated copy */
        unlink(WORK_DIR "/readings.csv.1");
    }
}

/* ---------- sensor simulation and local storage ---------- */

static void generate_and_store_readings(void)
{
    double temp[SAMPLES_PER_ITER];
    char payload[1024];
    char line[256];
    stats_t st;
    size_t i;
    int pos = 0;
    unsigned int crc;
    FILE *fp;

    for (i = 0; i < SAMPLES_PER_ITER; i++)
        temp[i] = 18.0 + 6.0 * rng_unit();

    compute_stats(temp, SAMPLES_PER_ITER, &st);

    payload[0] = '\0';
    for (i = 0; i < SAMPLES_PER_ITER; i++) {
        int n = snprintf(payload + pos, sizeof payload - (size_t)pos,
                         "%.3f;", temp[i]);
        if (n < 0 || pos + n >= (int)sizeof payload)
            break;
        pos += n;
    }

    crc = crc32_buf((const unsigned char *)payload, strlen(payload));
    last_crc = crc;

    snprintf(line, sizeof line, "%d,%.3f,%.3f,%.3f,%.5f,%08x\n",
             iteration, st.mean, st.min, st.max, st.var, crc);

    fp = fopen(READINGS_PATH, "a");
    if (fp) {
        fputs(line, fp);
        fflush(fp);
        fclose(fp);
    }

    log_event("readings stored: mean=%.3f min=%.3f max=%.3f crc=%08x",
              st.mean, st.min, st.max, crc);
}

static void verify_readings(void)
{
    FILE *fp = fopen(READINGS_PATH, "r");
    char line[256];
    int lines = 0;

    if (!fp)
        return;
    while (fgets(line, sizeof line, fp))
        lines++;
    fclose(fp);
    log_event("readings file verified: %d lines", lines);
}

/* ---------- networking helpers (IPv4, bounded timeouts) ---------- */

static int make_addr(struct sockaddr_in *sa, const char *ip, unsigned short port)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static int connect_with_timeout(const struct sockaddr_in *sa)
{
    struct timeval tv;
    fd_set wfds;
    int fd, flags, rc, err = 0, sel;
    socklen_t len = sizeof err;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)sa, sizeof *sa);
    if (rc < 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = CONNECT_TIMEOUT_MS / 1000;
        tv.tv_usec = (CONNECT_TIMEOUT_MS % 1000) * 1000;
        sel = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (sel <= 0 ||
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0 ||
            err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

static int http_request(const struct sockaddr_in *sa, const char *host,
                        const char *method, const char *path,
                        const char *body, char *resp, size_t resp_len)
{
    char req[2048];
    int len, fd;
    ssize_t r;
    size_t total = 0;

    if (body)
        len = snprintf(req, sizeof req,
                       "%s %s HTTP/1.1\r\nHost: %s\r\n"
                       "User-Agent: iot-telemetry/1.0\r\n"
                       "Connection: close\r\n"
                       "Content-Type: text/plain\r\n"
                       "Content-Length: %lu\r\n\r\n%s",
                       method, path, host,
                       (unsigned long)strlen(body), body);
    else
        len = snprintf(req, sizeof req,
                       "%s %s HTTP/1.1\r\nHost: %s\r\n"
                       "User-Agent: iot-telemetry/1.0\r\n"
                       "Connection: close\r\n\r\n",
                       method, path, host);

    if (len < 0 || (size_t)len >= sizeof req)
        return -1;

    fd = connect_with_timeout(sa);
    if (fd < 0)
        return -1;

    if (send(fd, req, (size_t)len, 0) < 0) {
        close(fd);
        return -1;
    }

    if (resp && resp_len > 0) {
        while (total < resp_len - 1) {
            r = recv(fd, resp + total, resp_len - 1 - total, 0);
            if (r <= 0)
                break;
            total += (size_t)r;
        }
        resp[total] = '\0';
    }

    close(fd);
    return (int)total;
}

static void udp_telemetry(const char *ip, unsigned short port, const char *msg)
{
    struct sockaddr_in sa;
    int fd;

    if (make_addr(&sa, ip, port) < 0)
        return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    if (sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof sa) < 0)
        log_event("udp to %s:%u failed: %s", ip, port, strerror(errno));
    close(fd);
}

static void tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    int fd;

    if (make_addr(&sa, ip, port) < 0)
        return;
    fd = connect_with_timeout(&sa);
    if (fd < 0) {
        log_event("tcp connect %s:%u failed", ip, port);
        return;
    }
    close(fd);
    log_event("tcp connect %s:%u ok", ip, port);
}

static int resolve_ipv4(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL, *ai;
    int rc, found = 0;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0)
        return -1;

    for (ai = res; ai && !found; ai = ai->ai_next) {
        if (ai->ai_family == AF_INET && ai->ai_addrlen >= sizeof *out) {
            memcpy(out, ai->ai_addr, sizeof *out);
            found = 1;
        }
    }
    freeaddrinfo(res);
    return found ? 0 : -1;
}

static void external_probe(const char *host)
{
    struct sockaddr_in sa;
    char resp[512];
    int n;

    if (resolve_ipv4(host, &sa) < 0) {
        log_event("dns lookup failed for %s", host);
        return;
    }
    log_event("resolved %s -> %s", host, inet_ntoa(sa.sin_addr));

    n = http_request(&sa, host, "GET", "/", NULL, resp, sizeof resp);
    log_event("GET http://%s/ -> %d bytes", host, n);
}

/* ---------- periodic activity ---------- */

static void network_round(void)
{
    static const char *internal_udp[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
    static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};
    char msg[128];
    char resp[512];
    struct sockaddr_in sa;
    size_t i;
    int n;

    snprintf(msg, sizeof msg, "telemetry iter=%d crc=%08x", iteration, last_crc);

    for (i = 0; i < sizeof internal_udp / sizeof internal_udp[0]; i++)
        udp_telemetry(internal_udp[i], TELEMETRY_PORT, msg);

    tcp_probe("172.50.0.2", 8080);

    if (make_addr(&sa, "192.168.1.1", 80) == 0) {
        n = http_request(&sa, "192.168.1.1", "GET", "/status", NULL, resp, sizeof resp);
        log_event("internal GET 192.168.1.1/status -> %d bytes", n);
    }

    for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++)
        external_probe(external_hosts[i]);
}

static void sync_to_server(void)
{
    char body[256];
    char resp[256];
    struct sockaddr_in sa;
    int n;

    snprintf(body, sizeof body,
             "device=iot-sensor-01\niter=%d\ncrc=%08x\nok=%d\n",
             iteration, last_crc, sync_ok_count);

    if (make_addr(&sa, "172.50.0.1", 8080) < 0)
        return;

    n = http_request(&sa, "172.50.0.1", "POST", "/sync", body, resp, sizeof resp);
    if (n > 0) {
        sync_ok_count++;
        log_event("sync ok (%d bytes)", n);
    } else {
        log_event("sync failed");
    }
}

/* ---------- main ---------- */

int main(void)
{
    time_t start, now;
    long remaining;
    unsigned int pause;

    signal(SIGPIPE, SIG_IGN);
    mkdir(WORK_DIR, 0755);

    load_state();
    start = time(NULL);
    log_event("telemetry agent started");

    for (;;) {
        now = time(NULL);
        if (now - start >= RUN_SECONDS)
            break;

        iteration++;
        rotate_files_if_needed();
        generate_and_store_readings();
        verify_readings();
        network_round();

        if (iteration % SYNC_EVERY == 0)
            sync_to_server();

        save_state();

        now = time(NULL);
        remaining = RUN_SECONDS - (long)(now - start);
        if (remaining <= 0)
            break;
        pause = remaining < LOOP_PAUSE_SEC ? (unsigned int)remaining : LOOP_PAUSE_SEC;
        sleep(pause);
    }

    log_event("telemetry agent stopped after %d iterations", iteration);
    save_state();
    return 0;
}
