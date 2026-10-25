/*
 * telemetry_agent.c - small device telemetry and log maintenance task
 * for an OpenWrt router-class device (musl libc, C99, POSIX only).
 *
 * Each pass:
 *   - appends timestamped events to a size/age-rotated log under /tmp
 *   - generates sensor-style readings, computes simple statistics and a CRC,
 *     appends them to a CSV file and reads the file back to count entries
 *   - saves and reloads a small key=value state file
 *   - sends UDP telemetry datagrams and TCP/HTTP status probes to the
 *     configured internal hosts
 *   - resolves and fetches HTTP status from a few external hosts
 * Runs for about RUN_SECONDS seconds and exits with status 0.
 */

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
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
#define LOOP_SLEEP_SEC      3
#define LOG_DIR             "/tmp/telemetry"
#define LOG_FILE            "/tmp/telemetry/device.log"
#define LOG_ROTATED         "/tmp/telemetry/device.log.1"
#define STATE_FILE          "/tmp/telemetry/state.dat"
#define READINGS_FILE       "/tmp/telemetry/readings.csv"
#define MAX_LOG_BYTES       16384L
#define MAX_LOG_AGE_SEC     45
#define MAX_READINGS_BYTES  32768L
#define READINGS_PER_PASS   64
#define CONNECT_TIMEOUT_MS  1500
#define IO_TIMEOUT_SEC      2
#define HTTP_BUF            512
#define SEED_VALUE          0x12774b86acabULL

static const char *internal_hosts[] = {
    "172.50.0.1",
    "172.50.0.2",
    "192.168.1.1"
};

static const char *external_hosts[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};

#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

static time_t g_log_created;
static uint32_t g_rng;
static unsigned long g_iterations;

/* xorshift32 PRNG, seeded from the variation seed */
static uint32_t next_rand(void)
{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 17;
    g_rng ^= g_rng << 5;
    return g_rng;
}

static int ensure_dir(void)
{
    if (mkdir(LOG_DIR, 0755) != 0 && errno != EEXIST)
        return -1;
    return 0;
}

static void now_str(char *buf, size_t n)
{
    time_t t = time(NULL);
    struct tm tmv;

    gmtime_r(&t, &tmv);
    strftime(buf, n, "%Y-%m-%dT%H:%M:%SZ", &tmv);
}

/* Rotate the log when it is too large or too old. */
static void rotate_log_if_needed(void)
{
    struct stat st;
    time_t now = time(NULL);

    if (stat(LOG_FILE, &st) != 0)
        return;
    if (st.st_size < MAX_LOG_BYTES && (now - g_log_created) < MAX_LOG_AGE_SEC)
        return;

    remove(LOG_ROTATED);
    if (rename(LOG_FILE, LOG_ROTATED) == 0)
        g_log_created = now;
}

static void log_event(const char *msg)
{
    char ts[32];
    struct stat st;
    FILE *fp;

    rotate_log_if_needed();

    if (stat(LOG_FILE, &st) != 0)
        g_log_created = time(NULL);

    now_str(ts, sizeof ts);
    fp = fopen(LOG_FILE, "a");
    if (!fp)
        return;
    fprintf(fp, "%s %s\n", ts, msg);
    fclose(fp);
}

static unsigned long load_iterations(void)
{
    FILE *fp = fopen(STATE_FILE, "r");
    char line[64];
    unsigned long v = 0;

    if (!fp)
        return 0;
    while (fgets(line, sizeof line, fp)) {
        if (sscanf(line, "iterations=%lu", &v) == 1)
            break;
    }
    fclose(fp);
    return v;
}

static void save_state(uint32_t crc, double mean)
{
    FILE *fp = fopen(STATE_FILE, "w");

    if (!fp)
        return;
    fprintf(fp, "iterations=%lu\nlast_crc=%08lx\nlast_mean=%.3f\n",
            g_iterations, (unsigned long)crc, mean);
    fclose(fp);
}

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
    }
    return ~crc;
}

static long count_readings(void)
{
    FILE *fp = fopen(READINGS_FILE, "r");
    char line[64];
    long n = 0;

    if (!fp)
        return 0;
    while (fgets(line, sizeof line, fp))
        n++;
    fclose(fp);
    return n;
}

static void maintain_files(void)
{
    struct stat st;

    if (stat(READINGS_FILE, &st) == 0 && st.st_size > MAX_READINGS_BYTES) {
        remove(READINGS_FILE);
        log_event("readings file rotated out");
    }
}

/* Generate readings, compute statistics and checksum, persist them. */
static void sensor_pass(double *out_mean)
{
    double vals[READINGS_PER_PASS];
    double sum = 0.0, mean, var = 0.0, mn, mx;
    char ts[32], msg[192];
    uint32_t crc;
    long stored;
    FILE *fp;
    int i;

    for (i = 0; i < READINGS_PER_PASS; i++) {
        vals[i] = 18.0 + (double)(next_rand() % 1000u) / 100.0;
        sum += vals[i];
    }
    mean = sum / READINGS_PER_PASS;

    mn = mx = vals[0];
    for (i = 0; i < READINGS_PER_PASS; i++) {
        double d = vals[i] - mean;
        var += d * d;
        if (vals[i] < mn)
            mn = vals[i];
        if (vals[i] > mx)
            mx = vals[i];
    }
    var /= READINGS_PER_PASS;

    crc = crc32_buf((const unsigned char *)vals, sizeof vals);

    now_str(ts, sizeof ts);
    fp = fopen(READINGS_FILE, "a");
    if (fp) {
        for (i = 0; i < READINGS_PER_PASS; i++)
            fprintf(fp, "%s,%.2f\n", ts, vals[i]);
        fclose(fp);
    }

    stored = count_readings();

    snprintf(msg, sizeof msg,
             "readings mean=%.3f min=%.2f max=%.2f var=%.4f crc=%08lx stored=%ld",
             mean, mn, mx, var, (unsigned long)crc, stored);
    log_event(msg);

    *out_mean = mean;
    save_state(crc, mean);
}

static int set_socket_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return 0;
}

/* Non-blocking connect bounded by a timeout; restores blocking mode after. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t slen, int ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc, err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    if (flags < 0)
        return -1;
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, slen);
    if (rc != 0) {
        if (errno != EINPROGRESS) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err != 0) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return 0;
}

static int tcp_connect_addr(const struct sockaddr_in *sin)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0)
        return -1;
    set_socket_timeouts(fd);
    if (connect_timeout(fd, (const struct sockaddr *)sin, sizeof *sin,
                        CONNECT_TIMEOUT_MS) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/* Send a simple HTTP/1.0 GET and copy the status line. */
static int http_get_status(int fd, const char *host, const char *path,
                           char *status, size_t slen)
{
    char req[256];
    char resp[HTTP_BUF];
    ssize_t n;
    int len;
    char *eol;
    size_t l;

    len = snprintf(req, sizeof req,
                   "GET %s HTTP/1.0\r\nHost: %s\r\n"
                   "User-Agent: telemetry-agent/1.0\r\n"
                   "Connection: close\r\n\r\n",
                   path, host);
    if (len <= 0 || (size_t)len >= sizeof req)
        return -1;
    if (send(fd, req, (size_t)len, 0) != (ssize_t)len)
        return -1;

    n = recv(fd, resp, sizeof resp - 1, 0);
    if (n <= 0)
        return -1;
    resp[n] = '\0';

    eol = strstr(resp, "\r\n");
    l = eol ? (size_t)(eol - resp) : (size_t)n;
    if (l >= slen)
        l = slen - 1;
    memcpy(status, resp, l);
    status[l] = '\0';
    return 0;
}

static void probe_internal(const char *ip)
{
    struct sockaddr_in sin;
    char msg[192], status[96];
    int fd;

    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    if (inet_pton(AF_INET, ip, &sin.sin_addr) != 1)
        return;

    /* UDP telemetry datagram */
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd >= 0) {
        struct sockaddr_in u = sin;
        char payload[96];
        int plen;

        u.sin_port = htons(9999);
        plen = snprintf(payload, sizeof payload,
                        "TELEM iter=%lu host=%s\n", g_iterations, ip);
        set_socket_timeouts(fd);
        if (plen > 0)
            sendto(fd, payload, (size_t)plen, 0,
                   (struct sockaddr *)&u, sizeof u);
        close(fd);
    }

    /* TCP connection attempt */
    sin.sin_port = htons(8080);
    fd = tcp_connect_addr(&sin);
    snprintf(msg, sizeof msg, "tcp 8080 %s: %s",
             ip, fd >= 0 ? "connected" : "unreachable");
    log_event(msg);
    if (fd >= 0)
        close(fd);

    /* Simple HTTP status request on port 80 */
    sin.sin_port = htons(80);
    fd = tcp_connect_addr(&sin);
    if (fd >= 0) {
        if (http_get_status(fd, ip, "/status", status, sizeof status) == 0)
            snprintf(msg, sizeof msg, "http %s: %s", ip, status);
        else
            snprintf(msg, sizeof msg, "http %s: no response", ip);
        close(fd);
    } else {
        snprintf(msg, sizeof msg, "http %s: connect failed", ip);
    }
    log_event(msg);
}

static void fetch_external(const char *host)
{
    struct addrinfo hints, *res = NULL;
    char msg[192], status[96];
    int rc, fd;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL) {
        snprintf(msg, sizeof msg, "dns %s: lookup failed", host);
        log_event(msg);
        return;
    }

    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        freeaddrinfo(res);
        snprintf(msg, sizeof msg, "http %s: socket failed", host);
        log_event(msg);
        return;
    }

    set_socket_timeouts(fd);
    if (connect_timeout(fd, res->ai_addr, res->ai_addrlen,
                        CONNECT_TIMEOUT_MS) == 0) {
        if (http_get_status(fd, host, "/", status, sizeof status) == 0)
            snprintf(msg, sizeof msg, "http %s: %s", host, status);
        else
            snprintf(msg, sizeof msg, "http %s: no response", host);
    } else {
        snprintf(msg, sizeof msg, "http %s: connect failed", host);
    }
    log_event(msg);

    close(fd);
    freeaddrinfo(res);
}

int main(void)
{
    unsigned long long seed = SEED_VALUE;
    time_t start, deadline;
    double mean = 0.0;
    char msg[128];
    size_t i;

    g_rng = (uint32_t)(seed ^ (seed >> 32));
    if (g_rng == 0)
        g_rng = 1;

    start = time(NULL);
    deadline = start + RUN_SECONDS;
    g_log_created = start;

    if (ensure_dir() != 0)
        return 0;

    g_iterations = load_iterations();
    log_event("agent start");

    while (time(NULL) < deadline) {
        g_iterations++;
        snprintf(msg, sizeof msg, "iteration %lu begin", g_iterations);
        log_event(msg);

        sensor_pass(&mean);

        for (i = 0; i < N_INTERNAL; i++)
            probe_internal(internal_hosts[i]);

        for (i = 0; i < N_EXTERNAL; i++)
            fetch_external(external_hosts[i]);

        maintain_files();

        snprintf(msg, sizeof msg, "iteration %lu end", g_iterations);
        log_event(msg);

        sleep(LOOP_SLEEP_SEC);
    }

    log_event("agent stop");
    return 0;
}
