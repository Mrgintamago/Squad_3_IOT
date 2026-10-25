#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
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
#define LOOP_SLEEP_SEC      5
#define CONNECT_TIMEOUT_MS  1500
#define IO_TIMEOUT_MS       1500
#define HTTP_BUF_SIZE       2048
#define READINGS_N          64
#define LOG_ROTATE_BYTES    4096
#define TELEMETRY_PORT      5000
#define CFG_MAX             32
#define CFG_KEY             32
#define CFG_VAL             128

#define CONFIG_PATH "/tmp/telemetry_cfg.ini"
#define CONFIG_TMP  "/tmp/telemetry_cfg.ini.tmp"
#define LOG_PATH    "/tmp/telemetry.log"
#define LOG_ROTATED "/tmp/telemetry.log.1"
#define STATE_PATH  "/tmp/telemetry.state"

static const char *const INTERNAL_HOSTS[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *const EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };
static const char SEED_HEX[] = "5a1abf4eb5bf";

typedef struct {
    char key[CFG_KEY];
    char val[CFG_VAL];
} cfg_entry;

static unsigned long seed_value(void)
{
    return strtoul(SEED_HEX, NULL, 16);
}

static long now_sec(void)
{
    return (long)time(NULL);
}

/* Resolve host:port to IPv4 addresses. Caller frees with freeaddrinfo(). */
static struct addrinfo *resolve_host(const char *host, const char *port)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return NULL;
    return res;
}

/* Non-blocking connect bounded by timeout_ms. Returns connected fd or -1. */
static int connect_timeout(const struct addrinfo *ai, int timeout_ms)
{
    struct timeval tv;
    int flags, rc, err;
    socklen_t len;
    struct pollfd pfd;
    int fd;

    fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;
        if (poll(&pfd, 1, timeout_ms) <= 0) {
            close(fd);
            return -1;
        }
        err = 0;
        len = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
        if (err) {
            close(fd);
            return -1;
        }
    }

    /* Back to blocking mode, but with bounded send/recv. */
    fcntl(fd, F_SETFL, flags);
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

/* Plain HTTP/1.0 GET. Response (headers + body) is stored in buf. Returns bytes read or -1. */
static int http_get(const char *host, const char *path, char *buf, size_t cap)
{
    struct addrinfo *res;
    struct addrinfo *ai;
    char req[512];
    int fd = -1;
    int n;
    size_t total = 0;

    res = resolve_host(host, "80");
    if (!res)
        return -1;

    for (ai = res; ai && fd < 0; ai = ai->ai_next)
        fd = connect_timeout(ai, CONNECT_TIMEOUT_MS);
    freeaddrinfo(res);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: telemetry-agent/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n <= 0 || (size_t)n >= sizeof req || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    while (total + 1 < cap) {
        ssize_t r = recv(fd, buf + total, cap - 1 - total, 0);
        if (r <= 0)
            break;
        total += (size_t)r;
    }
    buf[total] = '\0';
    close(fd);
    return (int)total;
}

static void tcp_probe(const char *host, const char *port)
{
    struct addrinfo *res;
    struct addrinfo *ai;

    res = resolve_host(host, port);
    if (!res)
        return;

    for (ai = res; ai; ai = ai->ai_next) {
        int fd = connect_timeout(ai, CONNECT_TIMEOUT_MS);
        if (fd >= 0) {
            close(fd);
            break;
        }
    }
    freeaddrinfo(res);
}

static int dns_lookup(const char *host)
{
    struct addrinfo *res = resolve_host(host, "80");
    if (!res)
        return 0;
    freeaddrinfo(res);
    return 1;
}

static void send_udp(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    struct timeval tv;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    tv.tv_sec = IO_TIMEOUT_MS / 1000;
    tv.tv_usec = (IO_TIMEOUT_MS % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/* ---- Logging with simple size-based rotation ---- */

static void log_line(const char *msg)
{
    struct stat st;
    FILE *f;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_ROTATED);

    f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%ld %s\n", now_sec(), msg);
    fclose(f);
}

/* ---- Configuration sync: read, merge remote values, write back ---- */

static int cfg_load(cfg_entry *e, int max)
{
    char line[CFG_KEY + CFG_VAL + 2];
    FILE *f;
    int n = 0;

    f = fopen(CONFIG_PATH, "r");
    if (!f)
        return 0;

    while (n < max && fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        char *val;
        size_t vl;

        if (!eq)
            continue;
        *eq = '\0';
        val = eq + 1;
        vl = strcspn(val, "\r\n");
        val[vl] = '\0';

        snprintf(e[n].key, CFG_KEY, "%s", line);
        snprintf(e[n].val, CFG_VAL, "%s", val);
        n++;
    }
    fclose(f);
    return n;
}

static void cfg_set(cfg_entry *e, int *n, int max, const char *key, const char *val)
{
    int i;

    for (i = 0; i < *n; i++) {
        if (strcmp(e[i].key, key) == 0) {
            snprintf(e[i].val, CFG_VAL, "%s", val);
            return;
        }
    }
    if (*n >= max)
        return;
    snprintf(e[*n].key, CFG_KEY, "%s", key);
    snprintf(e[*n].val, CFG_VAL, "%s", val);
    (*n)++;
}

static int cfg_save(const cfg_entry *e, int n)
{
    FILE *f;
    int i;

    f = fopen(CONFIG_TMP, "w");
    if (!f)
        return -1;
    for (i = 0; i < n; i++)
        fprintf(f, "%s=%s\n", e[i].key, e[i].val);
    if (fclose(f) != 0) {
        remove(CONFIG_TMP);
        return -1;
    }
    return rename(CONFIG_TMP, CONFIG_PATH);
}

static void config_sync(void)
{
    static cfg_entry cfg[CFG_MAX];
    char body[HTTP_BUF_SIZE];
    char stamp[32];
    int n;
    int got;

    n = cfg_load(cfg, CFG_MAX);
    if (n == 0) {
        cfg_set(cfg, &n, CFG_MAX, "device_id", "gw-5a1abf");
        cfg_set(cfg, &n, CFG_MAX, "interval", "5");
    }

    got = http_get(INTERNAL_HOSTS[0], "/api/config", body, sizeof body);
    if (got > 0) {
        char *p = strstr(body, "\r\n\r\n");
        if (p) {
            char *save = NULL;
            char *tok;

            p += 4;
            tok = strtok_r(p, "\r\n", &save);
            while (tok) {
                char *eq = strchr(tok, '=');
                if (eq) {
                    *eq = '\0';
                    cfg_set(cfg, &n, CFG_MAX, tok, eq + 1);
                }
                tok = strtok_r(NULL, "\r\n", &save);
            }
        }
    }

    snprintf(stamp, sizeof stamp, "%ld", now_sec());
    cfg_set(cfg, &n, CFG_MAX, "last_sync", stamp);
    cfg_save(cfg, n);
}

/* ---- Telemetry, readings, checksums, statistics ---- */

static unsigned int fletcher16(const unsigned char *d, size_t len)
{
    unsigned int s1 = 0, s2 = 0;
    size_t i;

    for (i = 0; i < len; i++) {
        s1 = (s1 + d[i]) % 255;
        s2 = (s2 + s1) % 255;
    }
    return (s2 << 8) | s1;
}

static void process_readings(int iter)
{
    int readings[READINGS_N];
    long sum = 0;
    double mean;
    double var = 0.0;
    unsigned int cs;
    int i;
    FILE *f;
    int stored_iter = -1;
    unsigned int stored_cs = 0;
    char line[160];

    for (i = 0; i < READINGS_N; i++)
        readings[i] = 2000 + rand() % 1000;   /* centi-degrees */

    for (i = 0; i < READINGS_N; i++)
        sum += readings[i];
    mean = (double)sum / READINGS_N;

    for (i = 0; i < READINGS_N; i++) {
        double d = readings[i] - mean;
        var += d * d;
    }
    var /= READINGS_N;

    cs = fletcher16((const unsigned char *)readings, sizeof readings);

    snprintf(line, sizeof line, "readings iter=%d mean=%.2f var=%.2f cs=%04x",
             iter, mean / 100.0, var / 10000.0, cs);
    log_line(line);

    /* Write state file, then read it back and verify. */
    f = fopen(STATE_PATH, "w");
    if (f) {
        fprintf(f, "%d %04x\n", iter, cs);
        fclose(f);
    }

    f = fopen(STATE_PATH, "r");
    if (f) {
        if (fscanf(f, "%d %x", &stored_iter, &stored_cs) != 2)
            stored_iter = -1;
        fclose(f);
    }
    if (stored_iter != iter || stored_cs != cs)
        log_line("state verify mismatch");
}

static unsigned int cpu_work(unsigned int seed)
{
    unsigned int acc = seed ^ 0x9e3779b9u;
    unsigned long i;

    for (i = 0; i < 300000UL; i++) {
        acc ^= acc << 13;
        acc ^= acc >> 17;
        acc ^= acc << 5;
        acc += (unsigned int)i;
    }
    return acc;
}

static void telemetry_round(int iter)
{
    char payload[128];
    char msg[160];
    int i;

    for (i = 0; i < 3; i++) {
        snprintf(payload, sizeof payload, "dev=gw-5a1abf seq=%d target=%s temp=%d\n",
                 iter, INTERNAL_HOSTS[i], 2000 + rand() % 1000);
        send_udp(INTERNAL_HOSTS[i], payload);
    }

    tcp_probe(INTERNAL_HOSTS[1], "80");

    {
        char body[HTTP_BUF_SIZE];
        int got = http_get(INTERNAL_HOSTS[2], "/status", body, sizeof body);
        snprintf(msg, sizeof msg, "status fetch from 192.168.1.1 bytes=%d", got);
        log_line(msg);
    }
}

static void external_round(void)
{
    char body[HTTP_BUF_SIZE];
    char msg[160];
    int i;

    for (i = 0; i < 3; i++) {
        int resolved = dns_lookup(EXTERNAL_HOSTS[i]);
        int got = -1;

        if (resolved)
            got = http_get(EXTERNAL_HOSTS[i], "/", body, sizeof body);

        snprintf(msg, sizeof msg, "external host=%s resolved=%d bytes=%d",
                 EXTERNAL_HOSTS[i], resolved, got);
        log_line(msg);
    }
}

int main(void)
{
    time_t start = time(NULL);
    unsigned int work = 0;
    int iter = 0;
    char msg[64];

    srand((unsigned int)seed_value());

    while (1) {
        long elapsed = (long)(time(NULL) - start);
        long remaining;

        if (elapsed >= RUN_SECONDS)
            break;

        config_sync();
        telemetry_round(iter);
        external_round();
        process_readings(iter);

        work = cpu_work(work + (unsigned int)iter);
        snprintf(msg, sizeof msg, "cpu iter=%d work=%08x", iter, work);
        log_line(msg);

        if (iter % 7 == 6)
            remove(LOG_ROTATED);

        iter++;

        remaining = RUN_SECONDS - (long)(time(NULL) - start);
        if (remaining <= 0)
            break;
        sleep(remaining < LOOP_SLEEP_SEC ? (unsigned int)remaining : LOOP_SLEEP_SEC);
    }

    return 0;
}
