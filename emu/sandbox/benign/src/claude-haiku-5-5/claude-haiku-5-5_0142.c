/* iot_agent.c - periodic telemetry, firmware manifest check and local log upkeep
 * for an OpenWrt (musl libc) device. Runs for about RUN_SECONDS and exits with 0.
 * Only C99 and POSIX interfaces are used. Failures are ignored quietly. */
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

#define RUN_SECONDS      120
#define SLEEP_STEP_SEC   5
#define IO_TIMEOUT_SEC   3
#define CONNECT_TIMEOUT  2
#define READINGS_PER_RUN 16
#define TELEMETRY_PORT   5683
#define LOG_PATH         "/tmp/iot_readings.log"
#define LOG_PATH_OLD     "/tmp/iot_readings.log.1"
#define LOG_ROTATE_BYTES 4096
#define STATE_PATH       "/tmp/iot_state.dat"
#define MANIFEST_TMP     "/tmp/fw_manifest.tmp"
#define SCRATCH_PATH     "/tmp/iot_scratch.bin"
#define SEED             0x7ABF48D2UL

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static char resp[512];
static char manifest_body[2048];

/* ---------- CPU helpers ---------- */

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static uint32_t lcg_next(uint32_t *s)
{
    *s = *s * 1664525u + 1013904223u;
    return *s;
}

static void stats(const double *v, int n, double *mean, double *var)
{
    double m = 0.0, s = 0.0;
    for (int i = 0; i < n; i++)
        m += v[i];
    m /= n;
    for (int i = 0; i < n; i++)
        s += (v[i] - m) * (v[i] - m);
    *mean = m;
    *var = s / n;
}

/* ---------- Network helpers ---------- */

static int connect_with_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    int rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { secs, 0 };
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc > 0) {
            int err = 0;
            socklen_t el = sizeof err;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = (err == 0) ? 0 : -1;
        } else {
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

static int open_tcp(const char *host, const char *port)
{
    struct addrinfo hints, *res, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        int s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s < 0)
            continue;
        if (connect_with_timeout(s, ai->ai_addr, ai->ai_addrlen, CONNECT_TIMEOUT) == 0) {
            fd = s;
            break;
        }
        close(s);
    }
    freeaddrinfo(res);

    if (fd >= 0) {
        struct timeval tv = { IO_TIMEOUT_SEC, 0 };
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    }
    return fd;
}

static int tcp_probe(const char *host, const char *port)
{
    int fd = open_tcp(host, port);
    if (fd < 0)
        return 0;
    close(fd);
    return 1;
}

static long http_get(const char *host, const char *path, char *out, size_t outlen)
{
    char req[512];
    size_t total = 0;

    int fd = open_tcp(host, "80");
    if (fd < 0)
        return -1;

    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/1.0\r\n"
                     "Connection: close\r\n\r\n",
                     path, host);
    if (n < 0 || (size_t)n >= sizeof req) {
        close(fd);
        return -1;
    }

    size_t sent = 0;
    while (sent < (size_t)n) {
        ssize_t w = send(fd, req + sent, (size_t)n - sent, 0);
        if (w <= 0) {
            close(fd);
            return -1;
        }
        sent += (size_t)w;
    }

    if (out && outlen > 0) {
        while (total < outlen - 1) {
            ssize_t r = recv(fd, out + total, outlen - 1 - total, 0);
            if (r <= 0)
                break;
            total += (size_t)r;
        }
        out[total] = '\0';
    }

    close(fd);
    return (long)total;
}

static int dns_lookup(const char *host, char *ip, size_t iplen)
{
    struct addrinfo hints, *res;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res)
        return -1;

    struct sockaddr_in *sin = (struct sockaddr_in *)res->ai_addr;
    if (!inet_ntop(AF_INET, &sin->sin_addr, ip, (socklen_t)iplen)) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

static void send_telemetry(const char *payload, size_t len)
{
    struct sockaddr_in dst;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&dst, 0, sizeof dst);
    dst.sin_family = AF_INET;
    dst.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, internal_hosts[0], &dst.sin_addr) == 1)
        sendto(fd, payload, len, 0, (struct sockaddr *)&dst, sizeof dst);

    close(fd);
}

/* ---------- Disk helpers (all paths are under /tmp) ---------- */

static void append_log(const char *line)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_PATH_OLD);   /* rotate; overwrites older rotation */

    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

static int count_log_lines(void)
{
    char buf[256];
    int n = 0;
    FILE *f = fopen(LOG_PATH, "r");
    if (!f)
        return 0;
    while (fgets(buf, sizeof buf, f))
        n++;
    fclose(f);
    return n;
}

static int write_file(const char *path, const unsigned char *buf, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return -1;
    size_t w = fwrite(buf, 1, n, f);
    fclose(f);
    return (w == n) ? 0 : -1;
}

static size_t read_file(const char *path, unsigned char *buf, size_t n)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    size_t r = fread(buf, 1, n, f);
    fclose(f);
    return r;
}

static void load_state(unsigned long *iter, char *version, size_t vlen)
{
    char vbuf[32];
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return;
    if (fscanf(f, "%lu %31s", iter, vbuf) == 2) {
        strncpy(version, vbuf, vlen - 1);
        version[vlen - 1] = '\0';
    }
    fclose(f);
}

static void save_state(unsigned long iter, const char *version)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "%lu %s\n", iter, version);
    fclose(f);
}

/* ---------- Firmware manifest check (download only, never install) ---------- */

static void check_firmware_manifest(const char *current_version)
{
    char line[160];
    long n = http_get("example.com", "/manifest.json", manifest_body, sizeof manifest_body);
    if (n <= 0)
        return;

    if (write_file(MANIFEST_TMP, (const unsigned char *)manifest_body, (size_t)n) != 0)
        return;

    const char *p = strstr(manifest_body, "\"version\"");
    if (!p)
        return;
    p = strchr(p + 9, '"');
    if (!p)
        return;
    const char *q = strchr(p + 1, '"');
    if (!q)
        return;

    size_t len = (size_t)(q - (p + 1));
    char ver[32];
    if (len == 0 || len >= sizeof ver)
        return;
    memcpy(ver, p + 1, len);
    ver[len] = '\0';

    snprintf(line, sizeof line, "fw_manifest current=%s remote=%s update=%s\n",
             current_version, ver, strcmp(ver, current_version) ? "yes" : "no");
    append_log(line);
}

/* ---------- Main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    unsigned long iter = 0;
    char version[32] = "1.0.0";
    uint32_t rng = (uint32_t)SEED;

    load_state(&iter, version, sizeof version);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        char line[256];
        int ln;
        int tcp_ok = 0, ext_ok = 0;

        iter++;

        /* 1. Firmware manifest check */
        check_firmware_manifest(version);

        /* 2. Internal endpoints: TCP attempts, UDP telemetry, simple HTTP request */
        tcp_ok += tcp_probe("172.50.0.2", "80");
        tcp_ok += tcp_probe("192.168.1.1", "80");
        http_get("192.168.1.1", "/", resp, sizeof resp);

        /* 3. External hosts: DNS lookup, then HTTP GET on port 80 */
        for (size_t i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
            char ip[INET_ADDRSTRLEN];
            if (dns_lookup(external_hosts[i], ip, sizeof ip) != 0)
                continue;
            if (http_get(external_hosts[i], "/", resp, sizeof resp) > 0)
                ext_ok++;
        }

        /* 4. Readings, statistics and checksum (CPU work) */
        double vals[READINGS_PER_RUN];
        unsigned char raw[READINGS_PER_RUN * 2];
        for (int i = 0; i < READINGS_PER_RUN; i++) {
            uint32_t r = lcg_next(&rng);
            int v = 180 + (int)(r % 120);     /* tenths of a degree, 18.0..29.9 */
            vals[i] = v / 10.0;
            raw[2 * i] = (unsigned char)(v >> 8);
            raw[2 * i + 1] = (unsigned char)(v & 0xFF);
        }
        double mean, var;
        stats(vals, READINGS_PER_RUN, &mean, &var);
        uint32_t crc = crc32_buf(raw, sizeof raw);

        ln = snprintf(line, sizeof line,
                      "%ld iter=%lu n=%d mean=%.2f var=%.3f crc=%08lx tcp_ok=%d ext_ok=%d\n",
                      (long)time(NULL), iter, READINGS_PER_RUN, mean, var,
                      (unsigned long)crc, tcp_ok, ext_ok);
        if (ln > 0 && (size_t)ln < sizeof line) {
            append_log(line);
            send_telemetry(line, (size_t)ln);
        }

        /* 5. Scratch file: write, read back, verify checksum, occasionally delete */
        unsigned char blk[4096];
        unsigned char back[4096];
        for (size_t i = 0; i < sizeof blk; i++)
            blk[i] = (unsigned char)(lcg_next(&rng) >> 24);
        uint32_t wcrc = crc32_buf(blk, sizeof blk);

        if (write_file(SCRATCH_PATH, blk, sizeof blk) == 0) {
            size_t got = read_file(SCRATCH_PATH, back, sizeof back);
            if (got != sizeof back || crc32_buf(back, got) != wcrc)
                append_log("scratch crc mismatch\n");
        }
        if (iter % 3 == 0)
            unlink(SCRATCH_PATH);

        /* 6. Persist state and read back the log line count */
        save_state(iter, version);
        if (iter % 5 == 0) {
            ln = snprintf(line, sizeof line, "log_lines=%d\n", count_log_lines());
            if (ln > 0 && (size_t)ln < sizeof line)
                append_log(line);
        }

        /* 7. Sleep until the time budget is used up */
        double left = RUN_SECONDS - difftime(time(NULL), start);
        if (left <= 0)
            break;
        unsigned int s = (left < SLEEP_STEP_SEC) ? (unsigned int)left : SLEEP_STEP_SEC;
        if (s == 0)
            s = 1;
        sleep(s);
    }

    save_state(iter, version);
    return 0;
}
