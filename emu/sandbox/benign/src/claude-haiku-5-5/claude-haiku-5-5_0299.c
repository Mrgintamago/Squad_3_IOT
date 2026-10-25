/*
 * openwrt_sensor_sync.c
 * Benign IoT sensor agent for OpenWrt: config sync, telemetry, local logging.
 * Build with the OpenWrt SDK toolchain, e.g.:
 *   ${TARGET_CC} -std=c99 -Os -Wall -o sensor_sync openwrt_sensor_sync.c
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS        120
#define LOOP_SLEEP_SEC     5
#define NET_TIMEOUT_SEC    2
#define TELEMETRY_PORT     9000
#define SAMPLES_PER_ROUND  8
#define LOG_ROTATE_BYTES   4096
#define SEED_STR           "4689d6f6bcc6"

#define CFG_PATH           "/tmp/iot_device.cfg"
#define STATE_PATH         "/tmp/iot_state.dat"
#define LOG_PATH           "/tmp/iot_telemetry.log"
#define READINGS_PATH      "/tmp/iot_readings.csv"

#define CFG_MAX_KEYS       32
#define CFG_LINE_MAX       128

static const char *INTERNAL_HOSTS[3] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *EXTERNAL_HOSTS[3] = { "www.google.com", "www.bing.com", "example.com" };

/* ---------- small PRNG (xorshift64*), seeded from the variation seed ---------- */

static uint64_t parse_seed(const char *hex)
{
    uint64_t v = 0;
    for (; *hex; ++hex) {
        char c = *hex;
        int d;
        if (c >= '0' && c <= '9')      d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else continue;
        v = (v << 4) | (uint64_t)d;
    }
    return v ? v : 0x9E3779B97F4A7C15ULL;
}

static uint64_t rng_next(uint64_t *s)
{
    uint64_t x = *s;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    *s = x;
    return x * 2685821657736338717ULL;
}

/* ---------- checksum ---------- */

static uint16_t fletcher16(const unsigned char *d, size_t n)
{
    uint32_t s1 = 0, s2 = 0;
    for (size_t i = 0; i < n; i++) {
        s1 = (s1 + d[i]) % 255;
        s2 = (s2 + s1) % 255;
    }
    return (uint16_t)((s2 << 8) | s1);
}

/* ---------- key=value configuration ---------- */

typedef struct {
    char key[48];
    char val[80];
} cfg_entry;

typedef struct {
    cfg_entry e[CFG_MAX_KEYS];
    int n;
} cfg_t;

static void cfg_set(cfg_t *c, const char *k, const char *v)
{
    for (int i = 0; i < c->n; i++) {
        if (strcmp(c->e[i].key, k) == 0) {
            snprintf(c->e[i].val, sizeof c->e[i].val, "%s", v);
            return;
        }
    }
    if (c->n < CFG_MAX_KEYS) {
        snprintf(c->e[c->n].key, sizeof c->e[c->n].key, "%s", k);
        snprintf(c->e[c->n].val, sizeof c->e[c->n].val, "%s", v);
        c->n++;
    }
}

static const char *cfg_get(const cfg_t *c, const char *k, const char *def)
{
    for (int i = 0; i < c->n; i++)
        if (strcmp(c->e[i].key, k) == 0)
            return c->e[i].val;
    return def;
}

static int cfg_load(cfg_t *c, const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return -1;

    char line[CFG_LINE_MAX];
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = '\0';
        char *val = eq + 1;
        char *nl = strchr(val, '\n');
        if (nl)
            *nl = '\0';
        cfg_set(c, line, val);
    }
    fclose(f);
    return 0;
}

static int cfg_save(const cfg_t *c, const char *path)
{
    char tmp[160];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);

    FILE *f = fopen(tmp, "w");
    if (!f)
        return -1;

    for (int i = 0; i < c->n; i++)
        fprintf(f, "%s=%s\n", c->e[i].key, c->e[i].val);

    if (fflush(f) != 0 || ferror(f)) {
        fclose(f);
        remove(tmp);
        return -1;
    }
    fclose(f);
    return rename(tmp, path) == 0 ? 0 : -1;
}

static void sync_config(long iter)
{
    cfg_t c;
    memset(&c, 0, sizeof c);

    if (cfg_load(&c, CFG_PATH) != 0) {
        cfg_set(&c, "device_id", "OPENWRT-SENSOR-4689");
        cfg_set(&c, "server_host", INTERNAL_HOSTS[0]);
        cfg_set(&c, "telemetry_port", "9000");
        cfg_set(&c, "telemetry_interval", "5");
        cfg_set(&c, "sync_count", "0");
    }

    char buf[32];
    long count = atol(cfg_get(&c, "sync_count", "0")) + 1;

    snprintf(buf, sizeof buf, "%ld", count);
    cfg_set(&c, "sync_count", buf);

    snprintf(buf, sizeof buf, "%ld", (long)time(NULL));
    cfg_set(&c, "last_sync", buf);

    snprintf(buf, sizeof buf, "%ld", iter);
    cfg_set(&c, "iteration", buf);

    cfg_save(&c, CFG_PATH); /* failures are non-fatal */
}

/* ---------- disk: readings, rotation, state file ---------- */

static void append_readings(uint64_t *rng, long iter, time_t now, uint16_t *csum_out)
{
    char buf[SAMPLES_PER_ROUND * 64];
    size_t len = 0;

    for (int i = 0; i < SAMPLES_PER_ROUND; i++) {
        double v = 20.0 + (double)(rng_next(rng) % 10000) / 500.0;
        len += (size_t)snprintf(buf + len, sizeof buf - len,
                                "%ld,%ld,%.3f\n", iter, (long)now, v);
    }

    *csum_out = fletcher16((const unsigned char *)buf, len);

    FILE *f = fopen(READINGS_PATH, "a");
    if (!f)
        return;
    fwrite(buf, 1, len, f);
    fclose(f);
}

/* Reads the readings file back and computes mean and standard deviation. */
static int compute_stats(double *mean, double *sd)
{
    *mean = 0.0;
    *sd = 0.0;

    FILE *f = fopen(READINGS_PATH, "r");
    if (!f)
        return 0;

    double sum = 0.0, sumsq = 0.0;
    int n = 0;
    char line[96];
    while (fgets(line, sizeof line, f)) {
        double v;
        if (sscanf(line, "%*ld,%*ld,%lf", &v) == 1) {
            sum += v;
            sumsq += v * v;
            n++;
        }
    }
    fclose(f);

    if (n > 0) {
        *mean = sum / n;
        double var = sumsq / n - (*mean) * (*mean);
        *sd = var > 0.0 ? sqrt_approx(var) : 0.0;
    }
    return n;
}

static void rotate_if_big(const char *path, long limit)
{
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size < limit)
        return;

    char old[160];
    snprintf(old, sizeof old, "%s.1", path);
    rename(path, old); /* replaces the previous rotation */
}

static void remove_rotations(void)
{
    char old[160];
    snprintf(old, sizeof old, "%s.1", LOG_PATH);
    remove(old);
    snprintf(old, sizeof old, "%s.1", READINGS_PATH);
    remove(old);
}

typedef struct {
    uint32_t magic;
    uint32_t iter;
    uint64_t rng;
    uint16_t csum;
    uint16_t pad;
} state_rec;

static int save_and_verify_state(const state_rec *s)
{
    FILE *f = fopen(STATE_PATH, "wb");
    if (!f)
        return -1;
    size_t w = fwrite(s, sizeof *s, 1, f);
    fclose(f);
    if (w != 1)
        return -1;

    state_rec back;
    f = fopen(STATE_PATH, "rb");
    if (!f)
        return -1;
    size_t r = fread(&back, sizeof back, 1, f);
    fclose(f);

    if (r != 1 || back.magic != s->magic || back.iter != s->iter)
        return -1;
    return 0;
}

static void append_log(long iter, const char *sync_val, double mean, double sd,
                       int n, uint16_t csum)
{
    rotate_if_big(LOG_PATH, LOG_ROTATE_BYTES);

    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "iter=%ld sync=%s n=%d mean=%.3f sd=%.3f ck=%04x\n",
            iter, sync_val, n, mean, sd, csum);
    fclose(f);
}

/* ---------- networking (all operations time-bounded) ---------- */

static int make_addr(const char *ip, uint16_t port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static void set_io_timeouts(int fd, int sec)
{
    struct timeval tv;
    tv.tv_sec = sec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static void send_udp_telemetry(const char *ip, uint16_t port,
                               const char *payload, size_t len)
{
    struct sockaddr_in sa;
    if (make_addr(ip, port, &sa) != 0)
        return;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    set_io_timeouts(fd, NET_TIMEOUT_SEC);
    sendto(fd, payload, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/* Non-blocking connect with select()-based timeout. Returns fd or -1. */
static int tcp_connect_to(const char *ip, uint16_t port, int timeout_sec)
{
    struct sockaddr_in sa;
    if (make_addr(ip, port, &sa) != 0)
        return -1;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    if (rc != 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc != 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv;
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;

        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }

        int err = 0;
        socklen_t len = sizeof err;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags); /* back to blocking, with I/O timeouts */
    set_io_timeouts(fd, timeout_sec);
    return fd;
}

static void tcp_probe(const char *ip, uint16_t port)
{
    int fd = tcp_connect_to(ip, port, NET_TIMEOUT_SEC);
    if (fd >= 0)
        close(fd);
}

/* Sends a simple HTTP/1.0 GET and returns the status code, or -1 on failure. */
static int http_get(const char *host_header, const char *ip, uint16_t port,
                    const char *path)
{
    int fd = tcp_connect_to(ip, port, NET_TIMEOUT_SEC);
    if (fd < 0)
        return -1;

    char req[256];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: openwrt-sensor/1.0\r\nConnection: close\r\n\r\n",
                     path, host_header);
    if (n < 0 || (size_t)n >= sizeof req) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    char resp[512];
    int status = -1;
    ssize_t r = recv(fd, resp, sizeof resp - 1, 0);
    if (r > 0) {
        resp[r] = '\0';
        sscanf(resp, "HTTP/%*s %d", &status);
    }
    close(fd);
    return status;
}

static int resolve_ipv4(const char *host, char *out, size_t outlen)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    /* Resolver timeouts are governed by the system resolv.conf settings. */
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || res == NULL)
        return -1;

    struct sockaddr_in *sin = (struct sockaddr_in *)res->ai_addr;
    const char *txt = inet_ntop(AF_INET, &sin->sin_addr, out, (socklen_t)outlen);
    freeaddrinfo(res);
    return txt ? 0 : -1;
}

static void network_round(long iter, double mean, uint16_t csum)
{
    char payload[128];
    int plen = snprintf(payload, sizeof payload,
                        "dev=OPENWRT-SENSOR;seq=%ld;mean=%.2f;ck=%04x\n",
                        iter, mean, csum);

    /* UDP telemetry to internal collectors */
    for (int i = 0; i < 3; i++)
        send_udp_telemetry(INTERNAL_HOSTS[i], NET_TIMEOUT_SEC > 0 ? TELEMETRY_PORT : 0,
                           payload, (size_t)plen);

    /* TCP connection attempts to internal hosts */
    tcp_probe(INTERNAL_HOSTS[0], 8080);
    tcp_probe(INTERNAL_HOSTS[1], 8080);

    /* Simple HTTP request to the LAN gateway */
    http_get(INTERNAL_HOSTS[2], INTERNAL_HOSTS[2], 80, "/status");

    /* One external host per round (rotated) to keep each round time-bounded */
    const char *ext = EXTERNAL_HOSTS[iter % 3];
    char ip[INET_ADDRSTRLEN];
    if (resolve_ipv4(ext, ip, sizeof ip) == 0)
        http_get(ext, ip, 80, "/");
}

/* ---------- main loop ---------- */

int main(void)
{
    uint64_t rng = parse_seed(SEED_STR);
    time_t start = time(NULL);
    long iter = 0;

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        time_t now = time(NULL);

        /* 1. Configuration sync (read, modify, write back) */
        sync_config(iter);

        cfg_t c;
        memset(&c, 0, sizeof c);
        cfg_load(&c, CFG_PATH);
        char sync_val[16];
        snprintf(sync_val, sizeof sync_val, "%s", cfg_get(&c, "sync_count", "0"));

        /* 2. Sensor readings: generate, checksum, append, read back, stats */
        uint16_t csum = 0;
        append_readings(&rng, iter, now, &csum);

        double mean = 0.0, sd = 0.0;
        int n = compute_stats(&mean, &sd);

        /* 3. Local state file, verified by reading it back */
        state_rec st;
        st.magic = 0x53454E53u; /* "SENS" */
        st.iter = (uint32_t)iter;
        st.rng = rng;
        st.csum = csum;
        st.pad = 0;
        save_and_verify_state(&st);

        /* 4. Network telemetry and connectivity checks */
        network_round(iter, mean, csum);

        /* 5. Local log, rotated when it grows large */
        append_log(iter, sync_val, mean, sd, n, csum);
        rotate_if_big(READINGS_PATH, LOG_ROTATE_BYTES);

        /* 6. Occasional cleanup of old rotated files in /tmp */
        if (iter % 7 == 6)
            remove_rotations();

        iter++;

        /* Sleep between iterations, never past the total run budget */
        double elapsed = difftime(time(NULL), start);
        if (elapsed >= RUN_SECONDS)
            break;
        unsigned int remaining = (unsigned int)(RUN_SECONDS - elapsed);
        sleep(remaining < LOOP_SLEEP_SEC ? remaining : LOOP_SLEEP_SEC);
    }

    return 0;
}
