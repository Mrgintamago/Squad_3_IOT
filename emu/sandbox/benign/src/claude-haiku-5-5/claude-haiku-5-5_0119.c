/* iot_sync_telemetry.c - config sync and telemetry agent for an OpenWrt-based IoT device.
 * Build: gcc -std=c99 -O2 -o iot_sync_telemetry iot_sync_telemetry.c
 */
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

#define RUN_SECONDS      120
#define CONF_PATH        "/tmp/iot_device.conf"
#define CONF_TMP_PATH    "/tmp/iot_device.conf.tmp"
#define LOG_PATH         "/tmp/iot_telemetry.log"
#define LOG_ROTATED_PATH "/tmp/iot_telemetry.log.1"
#define STATE_PATH       "/tmp/iot_state.bin"
#define DATA_DIR         "/tmp/iot_readings"
#define SAMPLE_COUNT     64
#define LOG_ROTATE_BYTES 8192
#define KEEP_READINGS    5
#define CONNECT_MS       1500
#define IO_MS            2000
#define STATE_MAGIC      0x534e5443u
#define VARIATION_SEED   0xad26c32au

struct device_state {
    uint32_t magic;
    uint32_t iteration;
    uint32_t last_crc;
    uint32_t sync_count;
    uint64_t bytes_logged;
};

typedef struct {
    double mean;
    double stddev;
    double min;
    double max;
} stats_t;

static time_t   g_deadline;
static int      g_interval = 5;
static uint32_t g_prng;

static int time_left(void)
{
    return (int)(g_deadline - time(NULL));
}

static uint32_t prng_next(void)
{
    uint32_t x = g_prng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_prng = x;
    return x;
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

/* ---------- small key=value config helpers ---------- */

static const char *find_kv(const char *buf, const char *key)
{
    size_t kl = strlen(key);
    const char *p = buf;
    while (p && *p) {
        if (!strncmp(p, key, kl) && p[kl] == '=')
            return p + kl + 1;
        p = strchr(p, '\n');
        if (p)
            p++;
    }
    return NULL;
}

static void set_kv(char *buf, size_t cap, const char *key, const char *val)
{
    char out[1024];
    size_t used = 0, kl = strlen(key);
    int found = 0;
    const char *p = buf;

    out[0] = '\0';
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);

        if (len > 0) {
            int w;
            if (len > kl && !strncmp(p, key, kl) && p[kl] == '=') {
                w = snprintf(out + used, sizeof out - used, "%s=%s\n", key, val);
                found = 1;
            } else {
                w = snprintf(out + used, sizeof out - used, "%.*s\n", (int)len, p);
            }
            if (w > 0)
                used += (size_t)w;
            if (used >= sizeof out)
                used = sizeof out - 1;
        }
        if (!nl)
            break;
        p = nl + 1;
    }
    if (!found)
        snprintf(out + used, sizeof out - used, "%s=%s\n", key, val);
    snprintf(buf, cap, "%s", out);
}

/* ---------- networking (all operations time-bounded) ---------- */

static struct sockaddr_in make_addr(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    inet_pton(AF_INET, ip, &sa.sin_addr);
    return sa;
}

static void set_io_timeouts(int fd, int ms)
{
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_timeout(const struct sockaddr_in *sa, int ms)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int flags;

    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, (const struct sockaddr *)sa, sizeof *sa) < 0) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t len = sizeof err;

        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0 || err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);   /* back to blocking; timeouts set below */
    set_io_timeouts(fd, IO_MS);
    return fd;
}

static void tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sa = make_addr(ip, port);
    int fd = connect_timeout(&sa, CONNECT_MS);
    if (fd >= 0)
        close(fd);
}

static void udp_telemetry(const char *ip, unsigned short port, const char *msg)
{
    struct sockaddr_in sa = make_addr(ip, port);
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;
    set_io_timeouts(fd, 1000);
    sendto(fd, msg, strlen(msg), 0, (const struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/* Sends a request and reads the reply until close or timeout. Returns bytes read or -1. */
static ssize_t http_exchange(const struct sockaddr_in *sa, const char *req,
                             char *buf, size_t cap)
{
    int fd = connect_timeout(sa, CONNECT_MS);
    ssize_t total = 0;

    if (fd < 0)
        return -1;
    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }
    while ((size_t)total < cap - 1) {
        ssize_t n = recv(fd, buf + total, cap - 1 - (size_t)total, 0);
        if (n <= 0)
            break;
        total += n;
    }
    buf[total] = '\0';
    close(fd);
    return total;
}

static ssize_t fetch_host(const char *host, char *buf, size_t cap)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in sa;
    char req[256];

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return -1;
    memcpy(&sa, res->ai_addr, sizeof sa);
    freeaddrinfo(res);

    snprintf(req, sizeof req,
             "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-dev/1.2\r\nConnection: close\r\n\r\n",
             host);
    return http_exchange(&sa, req, buf, cap);
}

static void network_round(uint32_t iter, uint32_t crc)
{
    static const char *internal_ips[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
    static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
    char msg[160], req[256], resp[512];
    size_t i;

    snprintf(msg, sizeof msg, "{\"dev\":\"sensor-07\",\"iter\":%u,\"crc\":\"%08x\"}\n",
             (unsigned)iter, (unsigned)crc);

    for (i = 0; i < sizeof internal_ips / sizeof internal_ips[0]; i++) {
        struct sockaddr_in sa;

        if (time_left() <= 0)
            return;
        udp_telemetry(internal_ips[i], 9000, msg);
        tcp_probe(internal_ips[i], 8883);

        sa = make_addr(internal_ips[i], 80);
        snprintf(req, sizeof req,
                 "GET /status HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n",
                 internal_ips[i]);
        http_exchange(&sa, req, resp, sizeof resp);
    }

    for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
        if (time_left() <= 0)
            return;
        fetch_host(external_hosts[i], resp, sizeof resp);
    }
}

/* ---------- configuration sync ---------- */

static void sync_config(void)
{
    static const char cfg_req[] =
        "GET /api/config HTTP/1.0\r\nHost: 192.168.1.1\r\nConnection: close\r\n\r\n";
    char buf[1024], resp[512], val[64];
    size_t n = 0;
    FILE *f;
    struct sockaddr_in gw;
    const char *v, *sc, *iv;
    unsigned long count;
    time_t now;
    int x;

    f = fopen(CONF_PATH, "r");
    if (f) {
        n = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
    }
    buf[n] = '\0';
    if (n == 0)
        snprintf(buf, sizeof buf, "device_id=sensor-07\ninterval=5\nsync_count=0\n");

    gw = make_addr("192.168.1.1", 80);
    if (http_exchange(&gw, cfg_req, resp, sizeof resp) > 0) {
        v = find_kv(resp, "interval");
        if (v) {
            x = atoi(v);
            if (x >= 1 && x <= 15) {
                snprintf(val, sizeof val, "%d", x);
                set_kv(buf, sizeof buf, "interval", val);
            }
        }
    }

    sc = find_kv(buf, "sync_count");
    count = sc ? strtoul(sc, NULL, 10) : 0;
    snprintf(val, sizeof val, "%lu", count + 1);
    set_kv(buf, sizeof buf, "sync_count", val);

    now = time(NULL);
    snprintf(val, sizeof val, "%ld", (long)now);
    set_kv(buf, sizeof buf, "last_sync", val);

    iv = find_kv(buf, "interval");
    if (iv) {
        x = atoi(iv);
        if (x >= 1 && x <= 15)
            g_interval = x;
    }

    f = fopen(CONF_TMP_PATH, "w");
    if (f) {
        fputs(buf, f);
        fclose(f);
        rename(CONF_TMP_PATH, CONF_PATH);
    }
}

/* ---------- CPU work: readings, statistics, parsing ---------- */

static size_t generate_readings(double *vals, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        int32_t raw = (int32_t)(prng_next() % 2001u) - 1000;
        vals[i] = 21.5 + raw / 100.0;
    }
    return n;
}

static stats_t compute_stats(const double *v, size_t n)
{
    stats_t s;
    double sum = 0.0, sq = 0.0;

    s.min = v[0];
    s.max = v[0];
    for (size_t i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < s.min)
            s.min = v[i];
        if (v[i] > s.max)
            s.max = v[i];
    }
    s.mean = sum / (double)n;
    for (size_t i = 0; i < n; i++)
        sq += (v[i] - s.mean) * (v[i] - s.mean);
    s.stddev = (n > 1) ? sqrt_approx(sq / (double)(n - 1)) : 0.0;
    return s;
}

/* ---------- disk activity under /tmp ---------- */

static int write_readings(const char *path, const double *vals, size_t n)
{
    FILE *f = fopen(path, "w");
    if (!f)
        return -1;
    for (size_t i = 0; i < n; i++)
        fprintf(f, "%zu,%.2f\n", i, vals[i]);
    fclose(f);
    return 0;
}

static size_t read_readings_back(const char *path)
{
    FILE *f = fopen(path, "r");
    char line[64];
    size_t count = 0;

    if (!f)
        return 0;
    while (fgets(line, sizeof line, f)) {
        char *comma = strchr(line, ',');
        if (comma) {
            double v = strtod(comma + 1, NULL);
            if (v > -1000.0 && v < 1000.0)
                count++;
        }
    }
    fclose(f);
    return count;
}

static int append_log(uint32_t iter, const stats_t *st, uint32_t crc, size_t parsed,
                      uint32_t sync_count, uint64_t *bytes_logged)
{
    FILE *f = fopen(LOG_PATH, "a");
    int w;

    if (!f)
        return -1;
    w = fprintf(f, "iter=%u sync=%u parsed=%zu mean=%.3f sd=%.3f min=%.2f max=%.2f crc=%08x\n",
                (unsigned)iter, (unsigned)sync_count, parsed,
                st->mean, st->stddev, st->min, st->max, (unsigned)crc);
    fclose(f);
    if (w > 0)
        *bytes_logged += (uint64_t)w;
    return 0;
}

static void rotate_log_if_needed(void)
{
    struct stat sb;

    if (stat(LOG_PATH, &sb) == 0 && sb.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_ROTATED_PATH);
}

static void save_state(const struct device_state *st)
{
    FILE *f = fopen(STATE_PATH, "wb");
    if (!f)
        return;
    fwrite(st, sizeof *st, 1, f);
    fclose(f);
}

static void load_state(struct device_state *st)
{
    FILE *f = fopen(STATE_PATH, "rb");
    memset(st, 0, sizeof *st);
    if (f) {
        if (fread(st, sizeof *st, 1, f) != 1 || st->magic != STATE_MAGIC)
            memset(st, 0, sizeof *st);
        fclose(f);
    }
    st->magic = STATE_MAGIC;
}

static void prune_readings(uint32_t iter)
{
    char path[256];

    if (iter > KEEP_READINGS) {
        snprintf(path, sizeof path, DATA_DIR "/r_%u.csv", (unsigned)(iter - KEEP_READINGS));
        unlink(path);
    }
}

/* ---------- main loop ---------- */

static void pause_interval(void)
{
    int s = g_interval;
    int left = time_left();

    if (left <= 0)
        return;
    if (s > left)
        s = left;
    if (s > 0)
        sleep((unsigned)s);
}

int main(void)
{
    struct device_state state;
    uint32_t iter = 0;
    time_t start = time(NULL);

    signal(SIGPIPE, SIG_IGN);
    g_deadline = start + RUN_SECONDS;
    g_prng = VARIATION_SEED ^ (uint32_t)start;
    if (g_prng == 0)
        g_prng = 1;

    mkdir(DATA_DIR, 0755);
    load_state(&state);

    while (time_left() > 0) {
        double vals[SAMPLE_COUNT];
        stats_t st;
        uint32_t crc;
        size_t parsed;
        char path[256];

        iter++;

        sync_config();

        generate_readings(vals, SAMPLE_COUNT);
        st = compute_stats(vals, SAMPLE_COUNT);
        crc = crc32_buf((const unsigned char *)vals, sizeof vals);

        snprintf(path, sizeof path, DATA_DIR "/r_%u.csv", (unsigned)iter);
        write_readings(path, vals, SAMPLE_COUNT);
        parsed = read_readings_back(path);

        rotate_log_if_needed();
        append_log(iter, &st, crc, parsed, state.sync_count + 1, &state.bytes_logged);

        state.iteration = iter;
        state.last_crc = crc;
        state.sync_count++;
        save_state(&state);

        network_round(iter, crc);
        prune_readings(iter);

        pause_interval();
    }

    return 0;
}
