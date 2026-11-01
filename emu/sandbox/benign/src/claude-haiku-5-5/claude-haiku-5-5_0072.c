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
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS          120
#define LOOP_SLEEP_SEC       3
#define CONNECT_TIMEOUT_MS   1500
#define IO_TIMEOUT_SEC       2
#define HTTP_RESP_MAX        4096
#define SAMPLE_COUNT         64
#define LOG_PATH             "/tmp/iot_telemetry.log"
#define LOG_OLD_PATH         "/tmp/iot_telemetry.log.1"
#define STATE_PATH           "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES     (64L * 1024L)
#define FW_CURRENT_VERSION   "2.4.1"
#define DEVICE_ID            "gw-ap-07"
#define TELEMETRY_PORT       5140
#define SEED                 0x3c3909aefab3ULL

static const char *internal_hosts[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

static char http_buf[HTTP_RESP_MAX];
static uint64_t lcg_state = SEED;

static double now_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
    }
    return ~crc;
}

static double lcg_next(void)
{
    lcg_state = lcg_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (double)(lcg_state >> 11) / 9007199254740992.0;
}

static void sensor_stats(double *mean, double *var, double *minv, double *maxv)
{
    double samples[SAMPLE_COUNT];
    double sum = 0.0, sq = 0.0;
    int i;

    *minv = 1e9;
    *maxv = -1e9;
    for (i = 0; i < SAMPLE_COUNT; i++) {
        samples[i] = 20.0 + 15.0 * lcg_next();
        sum += samples[i];
        if (samples[i] < *minv) *minv = samples[i];
        if (samples[i] > *maxv) *maxv = samples[i];
    }
    *mean = sum / SAMPLE_COUNT;
    for (i = 0; i < SAMPLE_COUNT; i++) {
        double d = samples[i] - *mean;
        sq += d * d;
    }
    *var = sq / SAMPLE_COUNT;
}

static void log_line(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f) return;
    fprintf(f, "%.3f %s\n", now_sec(), line);
    fclose(f);
}

static void rotate_log_if_needed(void)
{
    FILE *f = fopen(LOG_PATH, "r");
    long size;

    if (!f) return;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fclose(f);

    if (size >= LOG_ROTATE_BYTES) {
        remove(LOG_OLD_PATH);
        rename(LOG_PATH, LOG_OLD_PATH);
        log_line("log rotated");
    }
}

static void readback_log(void)
{
    FILE *f = fopen(LOG_PATH, "r");
    char line[256];
    char msg[96];
    uint32_t acc = 0;
    int lines = 0;

    if (!f) return;
    while (fgets(line, sizeof(line), f)) {
        acc ^= crc32_buf((const unsigned char *)line, strlen(line));
        lines++;
    }
    fclose(f);

    snprintf(msg, sizeof(msg), "readback lines=%d crc=%08x", lines, acc);
    log_line(msg);
}

static unsigned int load_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned int seq = 0;

    if (!f) return 0;
    if (fscanf(f, "seq=%u", &seq) != 1) seq = 0;
    fclose(f);
    return seq;
}

static void save_state(unsigned int seq)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) return;
    fprintf(f, "seq=%u\nversion=%s\nlast_run=%ld\n",
            seq, FW_CURRENT_VERSION, (long)time(NULL));
    fclose(f);
}

static int connect_addr(const struct sockaddr *sa, socklen_t len)
{
    int fd, flags, rc, err;
    socklen_t elen = sizeof(err);
    fd_set wfds;
    struct timeval tv, io;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc < 0) {
        if (errno != EINPROGRESS) goto fail;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = CONNECT_TIMEOUT_MS / 1000;
        tv.tv_usec = (CONNECT_TIMEOUT_MS % 1000) * 1000;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) goto fail;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0)
            goto fail;
    }

    fcntl(fd, F_SETFL, flags);
    io.tv_sec = IO_TIMEOUT_SEC;
    io.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof(io));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof(io));
    return fd;

fail:
    close(fd);
    return -1;
}

static int tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd;

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) return -1;

    fd = connect_addr((struct sockaddr *)&sa, sizeof(sa));
    if (fd < 0) return -1;
    close(fd);
    return 0;
}

static void udp_telemetry(const char *ip, const char *payload, size_t len)
{
    struct sockaddr_in sa;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, payload, len, 0, (struct sockaddr *)&sa, sizeof(sa));
    close(fd);
}

static long http_get(const char *host, const char *path, char *resp, size_t cap)
{
    struct addrinfo hints, *res = NULL;
    char req[512];
    size_t total = 0;
    ssize_t n;
    int fd;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return -1;

    fd = connect_addr(res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);
    if (fd < 0) return -1;

    snprintf(req, sizeof(req),
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: %s/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host, DEVICE_ID);
    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    while (total + 1 < cap) {
        n = recv(fd, resp + total, cap - 1 - total, 0);
        if (n <= 0) break;
        total += (size_t)n;
    }
    resp[total] = '\0';
    close(fd);
    return (long)total;
}

static int resolve_host(const char *host, char *out, size_t cap)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;
    int rc;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    rc = getaddrinfo(host, NULL, &hints, &res);
    if (rc != 0 || res == NULL) return -1;

    sin = (struct sockaddr_in *)res->ai_addr;
    inet_ntop(AF_INET, &sin->sin_addr, out, (socklen_t)cap);
    freeaddrinfo(res);
    return 0;
}

static void check_firmware_manifest(unsigned int seq)
{
    char name[128], old[128], ver[32] = "unknown", msg[160];
    const char *body, *p, *q;
    size_t i = 0;
    int fd;
    long got;

    got = http_get("example.com", "/firmware/manifest.json",
                   http_buf, sizeof(http_buf));
    if (got <= 0) {
        log_line("manifest: unavailable");
        return;
    }

    body = strstr(http_buf, "\r\n\r\n");
    body = body ? body + 4 : http_buf;

    p = strstr(body, "\"version\"");
    if (p) {
        q = strchr(p + 9, '"');
        if (q) {
            q++;
            while (*q && *q != '"' && i < sizeof(ver) - 1)
                ver[i++] = *q++;
            ver[i] = '\0';
        }
    }

    snprintf(msg, sizeof(msg), "manifest: version=%s current=%s update_available=%d",
             ver, FW_CURRENT_VERSION, strcmp(ver, FW_CURRENT_VERSION) != 0);
    log_line(msg);

    /* Save the manifest under a new name only; O_EXCL never overwrites. */
    snprintf(name, sizeof(name), "/tmp/fw_manifest_%u.json", seq);
    fd = open(name, O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd >= 0) {
        if (write(fd, body, strlen(body)) < 0) { /* ignore */ }
        close(fd);
    }

    /* Clean up manifests kept from earlier cycles (under /tmp only). */
    if (seq >= 8) {
        snprintf(old, sizeof(old), "/tmp/fw_manifest_%u.json", seq - 8);
        remove(old);
    }
}

static void network_phase(unsigned int seq)
{
    char msg[160], ip[INET_ADDRSTRLEN];
    char path[64];
    size_t i;
    long got;

    for (i = 0; i < N_INTERNAL; i++) {
        snprintf(msg, sizeof(msg), "tcp_probe %s:80 ok=%d",
                 internal_hosts[i], tcp_probe(internal_hosts[i], 80) == 0);
        log_line(msg);

        snprintf(path, sizeof(path), "/status?seq=%u", seq);
        got = http_get(internal_hosts[i], path, http_buf, sizeof(http_buf));
        snprintf(msg, sizeof(msg), "http_internal %s bytes=%ld",
                 internal_hosts[i], got);
        log_line(msg);
    }

    for (i = 0; i < N_EXTERNAL; i++) {
        if (resolve_host(external_hosts[i], ip, sizeof(ip)) == 0) {
            snprintf(msg, sizeof(msg), "dns %s -> %s", external_hosts[i], ip);
            log_line(msg);
            got = http_get(external_hosts[i], "/", http_buf, sizeof(http_buf));
            snprintf(msg, sizeof(msg), "http_get %s bytes=%ld",
                     external_hosts[i], got);
            log_line(msg);
        } else {
            snprintf(msg, sizeof(msg), "dns %s failed", external_hosts[i]);
            log_line(msg);
        }
    }
}

static void send_sensor_telemetry(unsigned int seq, double mean, double var,
                                  double minv, double maxv)
{
    char buf[256];
    int len;
    uint32_t crc;
    size_t i;

    len = snprintf(buf, sizeof(buf),
                   "dev=%s seq=%u mean=%.3f var=%.3f min=%.2f max=%.2f",
                   DEVICE_ID, seq, mean, var, minv, maxv);
    crc = crc32_buf((const unsigned char *)buf, (size_t)len);
    len += snprintf(buf + len, sizeof(buf) - (size_t)len, " crc=%08x", crc);

    for (i = 0; i < N_INTERNAL; i++)
        udp_telemetry(internal_hosts[i], buf, (size_t)len);
}

int main(void)
{
    double start = now_sec();
    double mean, var, minv, maxv, left;
    unsigned int seq, sleep_for;
    char msg[160];

    signal(SIGPIPE, SIG_IGN);
    seq = load_state();
    log_line("boot: sensor logger started");

    while (now_sec() - start < RUN_SECONDS) {
        seq++;

        sensor_stats(&mean, &var, &minv, &maxv);
        snprintf(msg, sizeof(msg), "sample seq=%u mean=%.3f var=%.3f",
                 seq, mean, var);
        log_line(msg);

        send_sensor_telemetry(seq, mean, var, minv, maxv);
        network_phase(seq);

        if (seq % 4 == 0)
            check_firmware_manifest(seq);

        rotate_log_if_needed();
        readback_log();
        save_state(seq);

        left = RUN_SECONDS - (now_sec() - start);
        if (left <= 0) break;
        sleep_for = left < LOOP_SLEEP_SEC ? (unsigned int)left + 1 : LOOP_SLEEP_SEC;
        sleep(sleep_for);
    }

    log_line("shutdown: done");
    save_state(seq);
    return 0;
}
