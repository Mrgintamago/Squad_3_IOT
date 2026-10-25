#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS          120
#define LOOP_SLEEP_SEC       5
#define IO_TIMEOUT_SEC       2
#define CONNECT_TIMEOUT_SEC  2
#define CONFIG_PATH          "/tmp/sync_device.conf"
#define CONFIG_TMP_PATH      "/tmp/sync_device.conf.tmp"
#define STATE_PATH           "/tmp/sync_state.bin"
#define LOG_DIR              "/tmp/telemetry"
#define LOG_PATH             "/tmp/telemetry/readings.log"
#define LOG_ROTATE_BYTES     (16 * 1024)
#define MAX_ROTATED          3
#define SEED                 UINT64_C(0x6fb1d2d9cdcf)
#define STATE_MAGIC          0x53544131u

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

struct config {
    unsigned int report_port;
    unsigned long sync_count;
};

struct state_rec {
    uint32_t magic;
    uint32_t iter;
    uint32_t log_crc;
    uint32_t check;
};

/* Simple PRNG used for sensor simulation and jitter. */
static uint64_t xorshift64(uint64_t *s)
{
    uint64_t x = *s;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    *s = x;
    return x;
}

/* Bitwise CRC-32 (IEEE 802.3 polynomial). */
static uint32_t crc32_update(uint32_t crc, const void *data, size_t n)
{
    const unsigned char *p = (const unsigned char *)data;
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

/* ---------- configuration sync ---------- */

static void config_sync(struct config *cfg)
{
    char line[128];
    FILE *f;

    cfg->report_port = 5140;
    cfg->sync_count = 0;

    f = fopen(CONFIG_PATH, "r");
    if (f) {
        while (fgets(line, sizeof line, f)) {
            if (strncmp(line, "report_port=", 12) == 0)
                cfg->report_port = (unsigned int)strtoul(line + 12, NULL, 10);
            else if (strncmp(line, "sync_count=", 11) == 0)
                cfg->sync_count = strtoul(line + 11, NULL, 10);
        }
        fclose(f);
    }

    cfg->sync_count++;

    /* Write back atomically: temp file, then rename. */
    f = fopen(CONFIG_TMP_PATH, "w");
    if (!f)
        return;
    fprintf(f, "report_port=%u\nsync_count=%lu\ntelemetry_host=%s\n",
            cfg->report_port, cfg->sync_count, internal_hosts[0]);
    fclose(f);
    rename(CONFIG_TMP_PATH, CONFIG_PATH);
}

/* ---------- local log / statistics ---------- */

static int append_reading(unsigned long iter, double value)
{
    char line[128];
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return -1;
    int len = snprintf(line, sizeof line, "%lu %.3f %08x\n",
                       iter, value, crc32_update(0, &value, sizeof value));
    fwrite(line, 1, (size_t)len, f);
    fclose(f);
    return 0;
}

static void rotate_logs_if_needed(void)
{
    struct stat st;
    char a[160], b[160];
    int i;

    if (stat(LOG_PATH, &st) != 0 || st.st_size < LOG_ROTATE_BYTES)
        return;

    /* Drop the oldest rotated file, shift the rest, then rotate the live log. */
    snprintf(a, sizeof a, "%s.%d", LOG_PATH, MAX_ROTATED);
    unlink(a);
    for (i = MAX_ROTATED - 1; i >= 1; i--) {
        snprintf(a, sizeof a, "%s.%d", LOG_PATH, i);
        snprintf(b, sizeof b, "%s.%d", LOG_PATH, i + 1);
        rename(a, b);
    }
    snprintf(b, sizeof b, "%s.1", LOG_PATH);
    rename(LOG_PATH, b);
}

static int compute_log_stats(double *mean, double *variance,
                             unsigned long *count, uint32_t *crc_out)
{
    char line[128];
    double m = 0.0, m2 = 0.0;
    unsigned long n = 0;
    uint32_t crc = 0;
    FILE *f = fopen(LOG_PATH, "r");

    if (!f)
        return -1;

    while (fgets(line, sizeof line, f)) {
        unsigned long it;
        unsigned int c;
        double v;
        if (sscanf(line, "%lu %lf %x", &it, &v, &c) == 3) {
            double delta;
            n++;
            delta = v - m;
            m += delta / (double)n;
            m2 += delta * (v - m);
            crc = crc32_update(crc, line, strlen(line));
        }
    }
    fclose(f);

    *mean = m;
    *variance = (n > 1) ? m2 / (double)(n - 1) : 0.0;
    *count = n;
    *crc_out = crc;
    return 0;
}

static int state_save(uint32_t iter, uint32_t log_crc)
{
    struct state_rec r;
    FILE *f;

    r.magic = STATE_MAGIC;
    r.iter = iter;
    r.log_crc = log_crc;
    r.check = crc32_update(0, &r, offsetof(struct state_rec, check));

    f = fopen(STATE_PATH, "wb");
    if (!f)
        return -1;
    fwrite(&r, sizeof r, 1, f);
    fclose(f);
    return 0;
}

static int state_verify(void)
{
    struct state_rec r;
    uint32_t expect;
    FILE *f = fopen(STATE_PATH, "rb");

    if (!f)
        return -1;
    if (fread(&r, sizeof r, 1, f) != 1) {
        fclose(f);
        return -1;
    }
    fclose(f);

    expect = crc32_update(0, &r, offsetof(struct state_rec, check));
    return (r.magic == STATE_MAGIC && r.check == expect) ? 0 : -1;
}

/* ---------- networking (all bounded by short timeouts) ---------- */

static int connect_with_timeout(int fd, const struct sockaddr *sa,
                                socklen_t len, int secs)
{
    struct timeval tv;
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, len);
    if (rc < 0) {
        fd_set wfds;
        int err = 0;
        socklen_t el = sizeof err;

        if (errno != EINPROGRESS)
            return -1;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0)
            return -1;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) < 0 || err != 0)
            return -1;
    }

    /* Restore blocking mode, but bound all later I/O with timeouts. */
    fcntl(fd, F_SETFL, flags);
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return 0;
}

static void udp_send(const char *ip, unsigned short port,
                     const char *msg, size_t len)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, msg, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static int tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int ok = 0;

    if (fd < 0)
        return 0;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        ok = (connect_with_timeout(fd, (struct sockaddr *)&sa, sizeof sa,
                                   CONNECT_TIMEOUT_SEC) == 0);
    close(fd);
    return ok;
}

/* Resolves a hostname (or dotted IPv4 literal) to an IPv4 socket address. */
static int resolve_ipv4(const char *host, unsigned short port,
                        struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    char portstr[8];

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(portstr, sizeof portstr, "%u", (unsigned int)port);

    if (getaddrinfo(host, portstr, &hints, &res) != 0 || !res)
        return -1;
    if (res->ai_addrlen < sizeof *out) {
        freeaddrinfo(res);
        return -1;
    }
    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

/* Simple HTTP GET on port 80; returns the HTTP status code or -1 on failure. */
static int http_get(const char *host, const char *path)
{
    struct sockaddr_in sa;
    char req[512], resp[256];
    int rl, fd, code = -1;
    ssize_t r;
    size_t sent = 0;

    if (resolve_ipv4(host, 80, &sa) != 0)
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    if (connect_with_timeout(fd, (struct sockaddr *)&sa, sizeof sa,
                             CONNECT_TIMEOUT_SEC) != 0) {
        close(fd);
        return -1;
    }

    rl = snprintf(req, sizeof req,
                  "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: iot-sync/1.0\r\n"
                  "Accept: */*\r\nConnection: close\r\n\r\n",
                  path, host);
    while (sent < (size_t)rl) {
        ssize_t w = send(fd, req + sent, (size_t)rl - sent, 0);
        if (w <= 0) {
            close(fd);
            return -1;
        }
        sent += (size_t)w;
    }

    r = recv(fd, resp, sizeof resp - 1, 0);
    close(fd);
    if (r <= 0)
        return -1;

    resp[r] = '\0';
    if (sscanf(resp, "HTTP/%*d.%*d %d", &code) != 1)
        return -1;
    return code;
}

/* ---------- main ---------- */

int main(void)
{
    time_t start = time(NULL);
    uint64_t rng = SEED;
    unsigned long iter = 0;
    size_t i;

    mkdir(LOG_DIR, 0700);

    for (;;) {
        struct config cfg;
        double reading, mean, var;
        unsigned long n;
        uint32_t lcrc;
        char payload[160];
        int plen;
        double remain;
        int s;

        if (difftime(time(NULL), start) >= RUN_SECONDS)
            break;

        iter++;

        /* Configuration sync: read, modify, write back. */
        config_sync(&cfg);

        /* Sensor reading, logged to /tmp. */
        reading = 20.0 + (double)(xorshift64(&rng) % 1000u) / 100.0;
        append_reading(iter, reading);
        rotate_logs_if_needed();

        /* Parse the log back, compute statistics, and checkpoint state. */
        if (compute_log_stats(&mean, &var, &n, &lcrc) == 0) {
            state_save((uint32_t)iter, lcrc);
            state_verify();
        }

        plen = snprintf(payload, sizeof payload,
                        "iter=%lu n=%lu mean=%.3f var=%.3f sync=%lu",
                        iter, n, mean, var, cfg.sync_count);

        /* Telemetry and connection attempts to internal addresses. */
        for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
            udp_send(internal_hosts[i], (unsigned short)cfg.report_port,
                     payload, (size_t)plen);
            tcp_probe(internal_hosts[i], 80);
            http_get(internal_hosts[i], "/status");
        }

        /* DNS resolution followed by HTTP GET for external hosts. */
        for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++)
            http_get(external_hosts[i], "/");

        /* Sleep between iterations without overshooting the run window. */
        remain = RUN_SECONDS - difftime(time(NULL), start);
        if (remain <= 0)
            break;
        s = (int)remain;
        if (s > LOOP_SLEEP_SEC)
            s = LOOP_SLEEP_SEC;
        if (s < 1)
            s = 1;
        sleep((unsigned int)s);
    }

    return 0;
}
