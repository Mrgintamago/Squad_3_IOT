#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdarg.h>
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
#define LOOP_SLEEP_SEC   5
#define NET_TIMEOUT_SEC  2
#define TELEMETRY_PORT   9999
#define HTTP_PORT        80
#define SAMPLES          32
#define MAX_CFG          16
#define LINE_SZ          256
#define LOG_MAX_BYTES    4096

#define CONFIG_PATH      "/tmp/iot_sync.conf"
#define CONFIG_TMP       "/tmp/iot_sync.conf.tmp"
#define LOG_PATH         "/tmp/iot_telemetry.log"
#define LOG_ROTATED      "/tmp/iot_telemetry.log.1"
#define READINGS_PATH    "/tmp/iot_readings.csv"
#define STATE_PATH       "/tmp/iot_state.dat"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static uint32_t lcg_state = 0x9a6c50e3u;

typedef struct {
    char key[32];
    char value[96];
} cfg_kv_t;

typedef struct {
    cfg_kv_t kv[MAX_CFG];
    int count;
} cfg_t;

/* ---------- utilities ---------- */

static double mono_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static uint32_t rng_next(void)
{
    lcg_state = lcg_state * 1664525u + 1013904223u;
    return lcg_state;
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 8) / 16777216.0;
}

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static unsigned long count_primes(unsigned long limit)
{
    unsigned long count = 0;
    for (unsigned long n = 2; n <= limit; n++) {
        int prime = 1;
        for (unsigned long d = 2; d * d <= n; d++) {
            if (n % d == 0) {
                prime = 0;
                break;
            }
        }
        count += (unsigned long)prime;
    }
    return count;
}

static void log_line(const char *fmt, ...)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_MAX_BYTES)
        rename(LOG_PATH, LOG_ROTATED);

    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;

    time_t t = time(NULL);
    struct tm tmv;
    char ts[32];
    gmtime_r(&t, &tmv);
    strftime(ts, sizeof(ts), "%Y-%m-%dT%H:%M:%SZ", &tmv);
    fprintf(f, "[%s] ", ts);

    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);

    fputc('\n', f);
    fclose(f);
}

/* ---------- configuration sync ---------- */

static const char *cfg_get(const cfg_t *c, const char *key)
{
    for (int i = 0; i < c->count; i++) {
        if (strcmp(c->kv[i].key, key) == 0)
            return c->kv[i].value;
    }
    return NULL;
}

static void cfg_set(cfg_t *c, const char *key, const char *value)
{
    for (int i = 0; i < c->count; i++) {
        if (strcmp(c->kv[i].key, key) == 0) {
            snprintf(c->kv[i].value, sizeof(c->kv[i].value), "%s", value);
            return;
        }
    }
    if (c->count < MAX_CFG) {
        snprintf(c->kv[c->count].key, sizeof(c->kv[c->count].key), "%s", key);
        snprintf(c->kv[c->count].value, sizeof(c->kv[c->count].value), "%s", value);
        c->count++;
    }
}

static void cfg_load(cfg_t *c)
{
    c->count = 0;

    FILE *f = fopen(CONFIG_PATH, "r");
    if (!f)
        return;

    char line[LINE_SZ];
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (line[0] == '#' || line[0] == '\0')
            continue;
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = '\0';
        cfg_set(c, line, eq + 1);
    }
    fclose(f);
}

static int cfg_save(const cfg_t *c)
{
    FILE *f = fopen(CONFIG_TMP, "w");
    if (!f)
        return -1;

    for (int i = 0; i < c->count; i++)
        fprintf(f, "%s=%s\n", c->kv[i].key, c->kv[i].value);

    if (fclose(f) != 0)
        return -1;

    return rename(CONFIG_TMP, CONFIG_PATH);
}

static unsigned long config_sync(unsigned long iter)
{
    cfg_t cfg;
    char buf[32];

    cfg_load(&cfg);
    if (cfg.count == 0) {
        cfg_set(&cfg, "device_id", "dev-9a6c50e3");
        cfg_set(&cfg, "server", "172.50.0.1");
        cfg_set(&cfg, "port", "9999");
        cfg_set(&cfg, "interval", "5");
        cfg_set(&cfg, "sync_count", "0");
    }

    const char *cnt = cfg_get(&cfg, "sync_count");
    unsigned long n = cnt ? strtoul(cnt, NULL, 10) : 0;

    snprintf(buf, sizeof(buf), "%lu", n + 1);
    cfg_set(&cfg, "sync_count", buf);

    snprintf(buf, sizeof(buf), "%lu", 5UL + (iter % 3UL));
    cfg_set(&cfg, "interval", buf);

    if (cfg_save(&cfg) != 0)
        log_line("config save failed");
    else
        log_line("config synced count=%lu interval=%s", n + 1, buf);

    return n + 1;
}

/* ---------- sensor readings and local files ---------- */

static void sensor_work(unsigned long iter, double *mean_out,
                        double *std_out, uint32_t *crc_out)
{
    double vals[SAMPLES];
    double sum = 0.0, sq = 0.0;

    for (int i = 0; i < SAMPLES; i++) {
        vals[i] = 20.0 + rng_unit() * 60.0;
        sum += vals[i];
    }
    double mean = sum / SAMPLES;

    for (int i = 0; i < SAMPLES; i++) {
        double d = vals[i] - mean;
        sq += d * d;
    }
    double std = sqrt_approx(sq / SAMPLES);

    unsigned char raw[sizeof(vals)];
    memcpy(raw, vals, sizeof(vals));
    uint32_t crc = crc32_buf(raw, sizeof(raw));

    FILE *f = fopen(READINGS_PATH, "a");
    if (f) {
        fprintf(f, "%lu,%.3f,%.3f,%08lx\n", iter, mean, std, (unsigned long)crc);
        fclose(f);
    }

    *mean_out = mean;
    *std_out = std;
    *crc_out = crc;
}

static unsigned long readings_count(void)
{
    FILE *f = fopen(READINGS_PATH, "r");
    if (!f)
        return 0;

    unsigned long n = 0;
    char line[LINE_SZ];
    while (fgets(line, sizeof(line), f))
        n++;
    fclose(f);
    return n;
}

static void write_state(unsigned long iter, double elapsed)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iteration=%lu\nelapsed=%.1f\n", iter, elapsed);
    fclose(f);
}

static unsigned long read_state_iter(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return 0;

    unsigned long v = 0;
    char line[64];
    while (fgets(line, sizeof(line), f))
        sscanf(line, "iteration=%lu", &v);
    fclose(f);
    return v;
}

/* ---------- networking (all with short timeouts, failures ignored) ---------- */

static int make_addr(struct sockaddr_in *sa, const char *ip, int port)
{
    memset(sa, 0, sizeof(*sa));
    sa->sin_family = AF_INET;
    sa->sin_port = htons((uint16_t)port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1;
}

static int connect_timeout(const struct sockaddr *sa, socklen_t len, int timeout_sec)
{
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { timeout_sec, 0 };

        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }

        int err = 0;
        socklen_t el = sizeof(err);
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);

    struct timeval tv = { timeout_sec, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    return fd;
}

static void udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    if (!make_addr(&sa, ip, TELEMETRY_PORT))
        return;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    struct timeval tv = { NET_TIMEOUT_SEC, 0 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof(sa));
    close(fd);
}

static void tcp_probe(const char *ip)
{
    struct sockaddr_in sa;
    if (!make_addr(&sa, ip, HTTP_PORT))
        return;

    int fd = connect_timeout((struct sockaddr *)&sa, sizeof(sa), NET_TIMEOUT_SEC);
    if (fd < 0) {
        log_line("tcp probe %s:%d unreachable", ip, HTTP_PORT);
        return;
    }

    log_line("tcp probe %s:%d open", ip, HTTP_PORT);
    close(fd);
}

static void http_exchange(int fd, const char *host, const char *path, const char *tag)
{
    if (fd < 0) {
        log_line("%s: connect failed", tag);
        return;
    }

    char req[LINE_SZ];
    int n = snprintf(req, sizeof(req),
                     "GET %s HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: iot-sync/1.0\r\nConnection: close\r\n\r\n",
                     path, host);

    if (n > 0 && send(fd, req, (size_t)n, 0) == (ssize_t)n) {
        char resp[LINE_SZ];
        ssize_t r = recv(fd, resp, sizeof(resp) - 1, 0);
        if (r > 0) {
            resp[r] = '\0';
            resp[strcspn(resp, "\r\n")] = '\0';
            log_line("%s: %s", tag, resp);
        } else {
            log_line("%s: no response", tag);
        }
    }
    close(fd);
}

static void internal_http(const char *ip)
{
    struct sockaddr_in sa;
    if (!make_addr(&sa, ip, HTTP_PORT))
        return;

    int fd = connect_timeout((struct sockaddr *)&sa, sizeof(sa), NET_TIMEOUT_SEC);
    http_exchange(fd, ip, "/status", ip);
}

static void external_fetch(const char *host)
{
    struct addrinfo hints, *res = NULL, *ai;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res) {
        log_line("dns %s: lookup failed", host);
        return;
    }

    char addr[INET_ADDRSTRLEN] = "?";
    struct sockaddr_in *first = (struct sockaddr_in *)res->ai_addr;
    inet_ntop(AF_INET, &first->sin_addr, addr, sizeof(addr));
    log_line("dns %s -> %s", host, addr);

    int fd = -1;
    for (ai = res; ai && fd < 0; ai = ai->ai_next)
        fd = connect_timeout(ai->ai_addr, ai->ai_addrlen, NET_TIMEOUT_SEC);

    freeaddrinfo(res);
    http_exchange(fd, host, "/", host);
}

/* ---------- main loop ---------- */

int main(void)
{
    double start = mono_now();
    unsigned long iter = read_state_iter();

    log_line("agent start seed=9a6c50e3d114 prior_iter=%lu", iter);

    for (;;) {
        double elapsed = mono_now() - start;
        if (elapsed >= RUN_SECONDS)
            break;

        iter++;

        unsigned long sync_no = config_sync(iter);

        double mean = 0.0, std = 0.0;
        uint32_t crc = 0;
        sensor_work(iter, &mean, &std, &crc);

        unsigned long primes = count_primes(3000);
        log_line("iter %lu sync=%lu mean=%.3f std=%.3f crc=%08lx primes=%lu",
                 iter, sync_no, mean, std, (unsigned long)crc, primes);

        char msg[LINE_SZ];
        snprintf(msg, sizeof(msg),
                 "dev=dev-9a6c50e3 iter=%lu mean=%.3f std=%.3f crc=%08lx",
                 iter, mean, std, (unsigned long)crc);

        for (size_t i = 0; i < sizeof(internal_hosts) / sizeof(internal_hosts[0]); i++)
            udp_telemetry(internal_hosts[i], msg);

        for (size_t i = 0; i < sizeof(internal_hosts) / sizeof(internal_hosts[0]); i++)
            tcp_probe(internal_hosts[i]);

        for (size_t i = 0; i < sizeof(internal_hosts) / sizeof(internal_hosts[0]); i++)
            internal_http(internal_hosts[i]);

        for (size_t i = 0; i < sizeof(external_hosts) / sizeof(external_hosts[0]); i++)
            external_fetch(external_hosts[i]);

        if (iter % 10 == 0) {
            unsigned long rows = readings_count();
            log_line("rotating readings rows=%lu", rows);
            remove(READINGS_PATH);
            remove(LOG_ROTATED);
        }

        elapsed = mono_now() - start;
        write_state(iter, elapsed);
        log_line("state persisted iter=%lu readback=%lu rows",
                 read_state_iter(), readings_count());

        double remaining = RUN_SECONDS - (mono_now() - start);
        if (remaining <= 0.0)
            break;

        unsigned int nap = (remaining < LOOP_SLEEP_SEC)
                         ? (unsigned int)remaining
                         : LOOP_SLEEP_SEC;
        if (nap == 0)
            nap = 1;
        sleep(nap);
    }

    log_line("agent finished iterations=%lu", iter);
    return 0;
}
