/*
 * iot_agent.c
 * Benign IoT device agent for OpenWrt (musl libc).
 * Checks a firmware manifest (read-only), sends telemetry, keeps local
 * logs under /tmp, and exits after about two minutes.
 */

#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS         120
#define LOG_DIR             "/tmp/iot_agent"
#define LOG_FILE            LOG_DIR "/telemetry.log"
#define LOG_ROTATED         LOG_DIR "/telemetry.log.1"
#define READINGS_FILE       LOG_DIR "/readings.csv"
#define STATE_FILE          LOG_DIR "/state.dat"
#define STATE_TMP           LOG_DIR "/state.tmp"
#define LOG_ROTATE_BYTES    8192L
#define CONNECT_TIMEOUT_MS  1500
#define IO_TIMEOUT_MS       2000
#define SAMPLES             8
#define DEVICE_ID           "gw-sensor-01"
#define SEED                0x27b8b280be62ULL

static const char *MANIFEST_HOST = "example.com";
static const char *MANIFEST_PATH = "/firmware/manifest.json";
static const char *UDP_TELEMETRY_IP = "172.50.0.1";
static const int   UDP_TELEMETRY_PORT = 5683;
static const char *TCP_PROBE_IP = "172.50.0.2";
static const int   TCP_PROBE_PORT = 8080;
static const char *LAN_GATEWAY_IP = "192.168.1.1";
static const char *EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_EXTERNAL (sizeof EXTERNAL_HOSTS / sizeof EXTERNAL_HOSTS[0])

static uint64_t rng_state = SEED;

static uint32_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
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

static void sample_stats(const double *v, int n, double *mean, double *variance, double *median)
{
    double sum = 0.0, var = 0.0, tmp[SAMPLES];
    int i, j;

    for (i = 0; i < n; i++)
        sum += v[i];
    *mean = sum / n;

    for (i = 0; i < n; i++)
        var += (v[i] - *mean) * (v[i] - *mean);
    *variance = var / n;

    memcpy(tmp, v, sizeof tmp);
    for (i = 1; i < n; i++) {
        double key = tmp[i];
        j = i - 1;
        while (j >= 0 && tmp[j] > key) {
            tmp[j + 1] = tmp[j];
            j--;
        }
        tmp[j + 1] = key;
    }
    *median = (n % 2) ? tmp[n / 2] : (tmp[n / 2 - 1] + tmp[n / 2]) / 2.0;
}

static void ensure_dir(void)
{
    mkdir(LOG_DIR, 0755);  /* EEXIST is fine */
}

static void append_line(const char *path, const char *line)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

static long count_lines(const char *path)
{
    FILE *f = fopen(path, "r");
    long n = 0;
    int c;

    if (!f)
        return 0;
    while ((c = fgetc(f)) != EOF)
        if (c == '\n')
            n++;
    fclose(f);
    return n;
}

static void rotate_log_if_big(void)
{
    struct stat st;

    if (stat(LOG_FILE, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        unlink(LOG_ROTATED);
        rename(LOG_FILE, LOG_ROTATED);
    }
}

static long read_state_iter(void)
{
    FILE *f = fopen(STATE_FILE, "r");
    char line[64];
    long v = 0;

    if (!f)
        return 0;
    if (fgets(line, sizeof line, f))
        sscanf(line, "iter=%ld", &v);
    fclose(f);
    return v;
}

static void write_state(long iter, int total_ok)
{
    FILE *f = fopen(STATE_TMP, "w");

    if (!f)
        return;
    fprintf(f, "iter=%ld ok=%d\n", iter, total_ok);
    fclose(f);
    rename(STATE_TMP, STATE_FILE);
}

/* Non-blocking connect with a poll() timeout. Returns 0 on success. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int timeout_ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc, err = 0;
    socklen_t el = sizeof err;
    struct pollfd p;

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, sa, len);
    if (rc != 0) {
        if (errno != EINPROGRESS)
            return -1;
        p.fd = fd;
        p.events = POLLOUT;
        p.revents = 0;
        if (poll(&p, 1, timeout_ms) <= 0)
            return -1;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err)
            return -1;
    }
    fcntl(fd, F_SETFL, flags);
    return 0;
}

static int udp_send(const char *ip, int port, const char *data, size_t len)
{
    struct sockaddr_in sa;
    ssize_t n;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    n = sendto(fd, data, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return (n == (ssize_t)len) ? 0 : -1;
}

static int tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd, rc;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    rc = connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT_MS);
    close(fd);
    return rc;
}

/* DNS lookup (IPv4). The resolver's own timeout bounds the wait. */
static int resolve_ipv4(const char *host, char *ip, size_t cap)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, NULL, &hints, &res);
    if (rc != 0 || !res)
        return -1;
    if (!inet_ntop(AF_INET, &((struct sockaddr_in *)res->ai_addr)->sin_addr, ip, cap)) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

/*
 * Minimal HTTP/1.0 GET on port 80 to an already-resolved IPv4 address.
 * Returns the HTTP status code, or -1 on any failure. The response body
 * (truncated to cap-1 bytes) is stored in body.
 */
static int http_get_ip(const char *ip, const char *host, const char *path,
                       char *body, size_t cap, size_t *blen)
{
    struct sockaddr_in sa;
    struct timeval tv;
    char req[512];
    size_t total = 0;
    int fd, n, status = -1;
    ssize_t r;

    body[0] = '\0';
    if (blen)
        *blen = 0;
    if (cap < 2)
        return -1;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(80);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    if (connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT_MS) != 0) {
        close(fd);
        return -1;
    }

    tv.tv_sec = IO_TIMEOUT_MS / 1000;
    tv.tv_usec = (IO_TIMEOUT_MS % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n < 0 || (size_t)n >= sizeof req) {
        close(fd);
        return -1;
    }
    if (send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    while (total < cap - 1) {
        r = recv(fd, body + total, cap - 1 - total, 0);
        if (r <= 0)
            break;
        total += (size_t)r;
    }
    body[total] = '\0';
    if (blen)
        *blen = total;
    close(fd);

    if (total >= 12 && strncmp(body, "HTTP/1.", 7) == 0)
        status = atoi(body + 9);
    return status;
}

/* Download the manifest only and log its version string. Never writes firmware. */
static int check_manifest(void)
{
    char ip[INET_ADDRSTRLEN], body[2048], line[160];
    char *p, *q;
    size_t blen = 0;

    if (resolve_ipv4(MANIFEST_HOST, ip, sizeof ip) != 0)
        return -1;
    if (http_get_ip(ip, MANIFEST_HOST, MANIFEST_PATH, body, sizeof body, &blen) != 200)
        return -1;

    p = strstr(body, "\"version\"");
    if (!p)
        return -1;
    p = strchr(p + 9, '"');
    if (!p)
        return -1;
    p++;
    q = strchr(p, '"');
    if (!q || q - p > 31)
        return -1;

    snprintf(line, sizeof line, "manifest_version=%.*s\n", (int)(q - p), p);
    append_line(LOG_FILE, line);
    return 0;
}

static int run_iteration(long iter)
{
    double readings[SAMPLES], mean, variance, median;
    char line[256], packet[160], ip[INET_ADDRSTRLEN], body[1024];
    char csv[160];
    uint32_t rcrc;
    size_t blen = 0;
    int ok = 0, i;

    /* 1. Simulated sensor readings: statistics, CRC, CSV append and read-back. */
    for (i = 0; i < SAMPLES; i++)
        readings[i] = 20.0 + (rng_next() % 1000) / 100.0;
    sample_stats(readings, SAMPLES, &mean, &variance, &median);
    rcrc = crc32_buf((const unsigned char *)readings, sizeof readings);

    snprintf(csv, sizeof csv, "%ld,%.2f,%.3f,%.2f,%08lx\n",
             iter, mean, variance, median, (unsigned long)rcrc);
    append_line(READINGS_FILE, csv);
    if (count_lines(READINGS_FILE) > 0)
        ok++;

    /* 2. UDP telemetry to an internal collector (fire-and-forget). */
    snprintf(packet, sizeof packet, "dev=%s seq=%ld mean=%.2f crc=%08lx",
             DEVICE_ID, iter, mean, (unsigned long)rcrc);
    if (udp_send(UDP_TELEMETRY_IP, UDP_TELEMETRY_PORT, packet, strlen(packet)) == 0)
        ok++;

    /* 3. TCP connection attempt to an internal host. */
    if (tcp_probe(TCP_PROBE_IP, TCP_PROBE_PORT) == 0)
        ok++;

    /* 4. Simple HTTP request to the LAN gateway. */
    if (http_get_ip(LAN_GATEWAY_IP, LAN_GATEWAY_IP, "/", body, sizeof body, &blen) > 0)
        ok++;

    /* 5. Firmware manifest check (download only). */
    if (check_manifest() == 0)
        ok++;

    /* 6. External hosts: DNS lookup, then HTTP GET on port 80. */
    for (i = 0; i < (int)N_EXTERNAL; i++) {
        if (resolve_ipv4(EXTERNAL_HOSTS[i], ip, sizeof ip) != 0)
            continue;
        if (http_get_ip(ip, EXTERNAL_HOSTS[i], "/", body, sizeof body, &blen) > 0)
            ok++;
    }

    /* 7. Iteration summary to the log. */
    snprintf(line, sizeof line, "iter=%ld ok=%d mean=%.2f median=%.2f\n",
             iter, ok, mean, median);
    append_line(LOG_FILE, line);

    return ok;
}

int main(void)
{
    time_t start = time(NULL);
    long iter;
    int total_ok = 0;

    signal(SIGPIPE, SIG_IGN);
    ensure_dir();
    iter = read_state_iter();

    while (time(NULL) - start < RUN_SECONDS) {
        time_t elapsed;
        int wait;

        iter++;
        total_ok += run_iteration(iter);

        rotate_log_if_big();
        if (iter % 10 == 0)
            unlink(LOG_ROTATED);
        write_state(iter, total_ok);

        elapsed = time(NULL) - start;
        if (elapsed >= RUN_SECONDS)
            break;

        wait = 4 + (int)(rng_next() % 4);
        if (elapsed + wait > RUN_SECONDS)
            wait = (int)(RUN_SECONDS - elapsed);
        sleep((unsigned int)wait);
    }

    return 0;
}
