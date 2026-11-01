/* iot_telemetry.c - OpenWrt device telemetry and firmware manifest check.
 * Build: gcc -std=c99 -Wall -Wextra -o iot_telemetry iot_telemetry.c
 */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS          120
#define IO_TIMEOUT_SEC       3
#define CONNECT_TIMEOUT_SEC  2
#define SLEEP_MAX_SEC       8
#define READING_COUNT       64
#define HTTP_BUF_SIZE       4096
#define LOG_ROTATE_BYTES    16384
#define UDP_TELEMETRY_PORT  5005
#define FW_VERSION          "1.4.2"

#define LOG_PATH         "/tmp/iot_telemetry.log"
#define LOG_ROTATE_PATH  "/tmp/iot_telemetry.log.1"
#define STATE_PATH       "/tmp/iot_state.dat"
#define MANIFEST_PATH    "/tmp/iot_fw_manifest.json"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

/* ---------- logging ---------- */

static void log_line(const char *fmt, ...)
{
    va_list ap;
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static long count_log_lines(void)
{
    char line[256];
    long n = 0;
    FILE *f = fopen(LOG_PATH, "r");
    if (!f)
        return 0;
    while (fgets(line, sizeof line, f))
        n++;
    fclose(f);
    return n;
}

static void rotate_log_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) != 0)
        return;
    if (st.st_size < LOG_ROTATE_BYTES)
        return;
    remove(LOG_ROTATE_PATH);
    rename(LOG_PATH, LOG_ROTATE_PATH);
}

/* ---------- state file ---------- */

static long load_state(void)
{
    long iter = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return 0;
    if (fscanf(f, "iter=%ld", &iter) != 1)
        iter = 0;
    fclose(f);
    return iter;
}

static void save_state(long iter)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iter=%ld\nfw=%s\n", iter, FW_VERSION);
    fclose(f);
}

/* ---------- networking helpers (all failures are silent) ---------- */

static int connect_timeout(int family, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags, rc, err;
    socklen_t elen = sizeof err;
    struct timeval tv, io;
    fd_set wfds;
    int fd = socket(family, SOCK_STREAM, 0);

    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        err = 0;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    io.tv_sec = IO_TIMEOUT_SEC;
    io.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
    return fd;
}

/* Returns 1 if the name resolves to at least one IPv4 address, 0 otherwise. */
static int resolve_host(const char *host)
{
    struct addrinfo hints, *res = NULL;
    int ok;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    ok = (getaddrinfo(host, NULL, &hints, &res) == 0 && res != NULL);
    if (res)
        freeaddrinfo(res);
    return ok;
}

/* Plain HTTP/1.0 GET. Response (headers + body) is stored in buf.
 * Returns number of bytes received, or -1 on any failure. */
static int http_get(const char *host, const char *port, const char *path,
                    char *buf, size_t buflen)
{
    struct addrinfo hints, *res = NULL, *ai;
    char req[512];
    int fd = -1, n;
    size_t total = 0;
    ssize_t r;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai && fd < 0; ai = ai->ai_next)
        fd = connect_timeout(ai->ai_family, ai->ai_addr, ai->ai_addrlen,
                             CONNECT_TIMEOUT_SEC);
    freeaddrinfo(res);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
                 "Connection: close\r\n\r\n", path, host);
    if (n < 0 || (size_t)n >= sizeof req || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    while (total + 1 < buflen) {
        r = recv(fd, buf + total, buflen - 1 - total, 0);
        if (r <= 0)
            break;
        total += (size_t)r;
    }
    buf[total] = '\0';
    close(fd);
    return (int)total;
}

static void send_udp_telemetry(const char *ip, int port, const char *msg)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((unsigned short)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static int tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((unsigned short)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return 0;

    fd = connect_timeout(AF_INET, (struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT_SEC);
    if (fd < 0)
        return 0;
    close(fd);
    return 1;
}

/* ---------- firmware manifest (download only, never touches firmware) ---------- */

static int parse_manifest_version(const char *body, char *out, size_t outlen)
{
    const char *p = strstr(body, "\"version\"");
    const char *e;

    if (!p)
        return 0;
    p = strchr(p + 9, '"');
    if (!p)
        return 0;
    p++;
    e = strchr(p, '"');
    if (!e || (size_t)(e - p) >= outlen)
        return 0;
    memcpy(out, p, (size_t)(e - p));
    out[e - p] = '\0';
    return 1;
}

static void check_firmware_manifest(void)
{
    static char body[HTTP_BUF_SIZE];
    char remote_ver[32];
    FILE *f;
    int n;

    n = http_get("example.com", "80", "/firmware/manifest.json", body, sizeof body);
    if (n <= 0) {
        log_line("fw_check result=unreachable current=%s", FW_VERSION);
        return;
    }

    if (parse_manifest_version(body, remote_ver, sizeof remote_ver))
        log_line("fw_check result=ok current=%s remote=%s", FW_VERSION, remote_ver);
    else
        log_line("fw_check result=no_version current=%s", FW_VERSION);

    /* Save the manifest text for inspection only. */
    f = fopen(MANIFEST_PATH, "w");
    if (f) {
        fwrite(body, 1, (size_t)n, f);
        fclose(f);
    }
}

/* ---------- sensor simulation and CPU work ---------- */

static unsigned short fletcher16(const unsigned char *d, size_t n)
{
    unsigned s1 = 0, s2 = 0;
    size_t i;
    for (i = 0; i < n; i++) {
        s1 = (s1 + d[i]) % 255;
        s2 = (s2 + s1) % 255;
    }
    return (unsigned short)((s2 << 8) | s1);
}

static void compute_stats(const int *v, int n, double *mean, double *var)
{
    double sum = 0.0, sq = 0.0;
    int i;
    for (i = 0; i < n; i++)
        sum += v[i];
    *mean = sum / n;
    for (i = 0; i < n; i++)
        sq += (v[i] - *mean) * (v[i] - *mean);
    *var = sq / n;
}

static void sensor_cycle(unsigned int *seed, long iter)
{
    int readings[READING_COUNT];
    unsigned char raw[READING_COUNT * sizeof(int)];
    double mean, var;
    unsigned short ck;
    int i;

    for (i = 0; i < READING_COUNT; i++) {
        readings[i] = (int)(rand_r(seed) % 1000);
        memcpy(raw + i * sizeof(int), &readings[i], sizeof(int));
    }

    compute_stats(readings, READING_COUNT, &mean, &var);
    ck = fletcher16(raw, sizeof raw);

    log_line("ts=%ld iter=%ld sensor_mean=%.2f sensor_var=%.2f cksum=%04x lines=%ld",
             (long)time(NULL), iter, mean, var, ck, count_log_lines());
}

/* ---------- main loop ---------- */

int main(void)
{
    static char body[HTTP_BUF_SIZE];
    time_t start = time(NULL);
    unsigned int seed = (unsigned int)start ^ (unsigned int)getpid();
    long iter = load_state();
    int i, ok;
    char msg[128];

    while (1) {
        time_t elapsed = time(NULL) - start;
        long remaining;
        int sleep_for;

        if (elapsed >= RUN_SECONDS)
            break;

        iter++;
        rotate_log_if_needed();

        /* Local sensor work */
        sensor_cycle(&seed, iter);

        /* Internal telemetry: UDP, TCP attempt, HTTP request */
        snprintf(msg, sizeof msg, "telemetry iter=%ld fw=%s", iter, FW_VERSION);
        for (i = 0; i < 3; i++) {
            send_udp_telemetry(internal_hosts[i], UDP_TELEMETRY_PORT, msg);
            ok = tcp_probe(internal_hosts[i], 80);
            log_line("internal host=%s tcp80=%d", internal_hosts[i], ok);
        }
        ok = http_get("192.168.1.1", "80", "/status", body, sizeof body);
        log_line("internal_http host=192.168.1.1 bytes=%d", ok);

        /* External: DNS lookup, then HTTP GET on port 80 */
        for (i = 0; i < 3; i++) {
            int resolved = resolve_host(external_hosts[i]);
            int got = 0;
            if (resolved)
                got = http_get(external_hosts[i], "80", "/", body, sizeof body);
            log_line("external host=%s resolved=%d bytes=%d",
                     external_hosts[i], resolved, got);
        }

        /* Periodic manifest check */
        if (iter == 1 || iter % 5 == 0)
            check_firmware_manifest();

        /* Occasionally drop the rotated log to keep /tmp small */
        if (iter % 7 == 0)
            remove(LOG_ROTATE_PATH);

        save_state(iter);

        /* Sleep between iterations without overrunning the run window */
        elapsed = time(NULL) - start;
        remaining = (long)RUN_SECONDS - (long)elapsed;
        if (remaining <= 0)
            break;
        sleep_for = (remaining < SLEEP_MAX_SEC) ? (int)remaining : SLEEP_MAX_SEC;
        sleep((unsigned int)sleep_for);
    }

    save_state(iter);
    return 0;
}
