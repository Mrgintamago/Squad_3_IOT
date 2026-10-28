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

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    5
#define IO_TIMEOUT_SEC    2
#define CONNECT_TIMEOUT   2
#define HTTP_PORT         80
#define MQTT_PORT         1883
#define TELEMETRY_PORT   9999
#define RESPONSE_BUF      512
#define SAMPLE_COUNT      256
#define LOG_ROTATE_BYTES  (16 * 1024)

#define CONFIG_PATH   "/tmp/iot_device.conf"
#define LOG_PATH      "/tmp/iot_telemetry.log"
#define LOG_ROTATED   "/tmp/iot_telemetry.log.1"
#define SCRATCH_PATH  "/tmp/iot_scratch.tmp"
#define STATE_PATH    "/tmp/iot_state.bin"

#define CFG_MAX_LINES 16
#define CFG_LINE_LEN  128

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define INTERNAL_COUNT (sizeof internal_hosts / sizeof internal_hosts[0])
#define EXTERNAL_COUNT (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    char line[CFG_LINE_LEN];
} cfg_line_t;

typedef struct {
    cfg_line_t lines[CFG_MAX_LINES];
    int count;
} config_t;

typedef struct {
    uint32_t magic;
    uint32_t iterations;
    uint64_t last_sync_epoch;
    uint32_t checksum;
} state_t;

/* ---------- small helpers ---------- */

static uint32_t fnv1a(const void *data, size_t len)
{
    const unsigned char *p = data;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static void set_io_timeout(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int make_addr(const char *ip, uint16_t port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

/* Non-blocking connect with a bounded wait. Returns a blocking fd or -1. */
static int connect_with_timeout(const struct sockaddr *sa, socklen_t len, int secs)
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
        struct timeval tv;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t el = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    set_io_timeout(fd);
    return fd;
}

/* ---------- configuration sync ---------- */

static void config_set_defaults(config_t *cfg)
{
    cfg->count = 0;
    snprintf(cfg->lines[cfg->count++].line, CFG_LINE_LEN, "device_id=owrt-7f3a");
    snprintf(cfg->lines[cfg->count++].line, CFG_LINE_LEN, "report_interval=60");
    snprintf(cfg->lines[cfg->count++].line, CFG_LINE_LEN, "sync_rev=0");
}

static void config_load(config_t *cfg)
{
    FILE *f = fopen(CONFIG_PATH, "r");
    cfg->count = 0;
    if (!f) {
        config_set_defaults(cfg);
        return;
    }
    while (cfg->count < CFG_MAX_LINES &&
           fgets(cfg->lines[cfg->count].line, CFG_LINE_LEN, f)) {
        cfg->lines[cfg->count].line[strcspn(cfg->lines[cfg->count].line, "\r\n")] = '\0';
        cfg->count++;
    }
    fclose(f);
    if (cfg->count == 0)
        config_set_defaults(cfg);
}

static const char *config_get(const config_t *cfg, const char *key)
{
    size_t klen = strlen(key);
    for (int i = 0; i < cfg->count; i++) {
        const char *l = cfg->lines[i].line;
        if (strncmp(l, key, klen) == 0 && l[klen] == '=')
            return l + klen + 1;
    }
    return NULL;
}

static void config_set(config_t *cfg, const char *key, const char *value)
{
    size_t klen = strlen(key);
    char buf[CFG_LINE_LEN];
    snprintf(buf, sizeof buf, "%s=%s", key, value);

    for (int i = 0; i < cfg->count; i++) {
        char *l = cfg->lines[i].line;
        if (strncmp(l, key, klen) == 0 && l[klen] == '=') {
            snprintf(l, CFG_LINE_LEN, "%s", buf);
            return;
        }
    }
    if (cfg->count < CFG_MAX_LINES)
        snprintf(cfg->lines[cfg->count++].line, CFG_LINE_LEN, "%s", buf);
}

static void config_save(const config_t *cfg)
{
    const char *tmp = CONFIG_PATH ".tmp";
    FILE *f = fopen(tmp, "w");
    if (!f)
        return;
    for (int i = 0; i < cfg->count; i++)
        fprintf(f, "%s\n", cfg->lines[i].line);
    fclose(f);
    rename(tmp, CONFIG_PATH);
}

/* ---------- network ---------- */

static int http_exchange(const struct sockaddr *sa, socklen_t len,
                         const char *host, const char *path,
                         char *out, size_t outsz)
{
    char req[256];
    int fd = connect_with_timeout(sa, len, CONNECT_TIMEOUT);
    if (fd < 0)
        return -1;

    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: owrt-agent/1.0\r\n"
                     "Connection: close\r\n\r\n",
                     path, host);
    if (n < 0 || (size_t)n >= sizeof req) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)n, 0) < 0) {
        close(fd);
        return -1;
    }

    size_t total = 0;
    if (out && outsz > 0) {
        while (total < outsz - 1) {
            ssize_t r = recv(fd, out + total, outsz - 1 - total, 0);
            if (r <= 0)
                break;
            total += (size_t)r;
        }
        out[total] = '\0';
    }
    close(fd);
    return (int)total;
}

static void send_udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    if (make_addr(ip, TELEMETRY_PORT, &sa) == 0) {
        set_io_timeout(fd);
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    }
    close(fd);
}

static void tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sa;
    if (make_addr(ip, port, &sa) != 0)
        return;
    int fd = connect_with_timeout((struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT);
    if (fd >= 0)
        close(fd);
}

static int resolve_ipv4(const char *name, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(name, NULL, &hints, &res) != 0 || res == NULL)
        return -1;

    size_t copy = res->ai_addrlen < sizeof *out ? res->ai_addrlen : sizeof *out;
    memset(out, 0, sizeof *out);
    memcpy(out, res->ai_addr, copy);
    out->sin_port = htons(HTTP_PORT);
    freeaddrinfo(res);
    return 0;
}

/* ---------- logs, rotation and scratch files ---------- */

static void log_append(const char *fmt_line)
{
    FILE *f = fopen(LOG_PATH, "a");
    time_t now = time(NULL);
    if (!f)
        return;
    fprintf(f, "%ld %s\n", (long)now, fmt_line);
    fclose(f);
}

static void rotate_log_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_ROTATED);
}

static void scratch_roundtrip(int iteration, uint32_t value)
{
    char buf[64];
    char back[64] = { 0 };
    FILE *f = fopen(SCRATCH_PATH, "w");
    if (!f)
        return;
    snprintf(buf, sizeof buf, "iter=%d value=%u\n", iteration, value);
    fputs(buf, f);
    fclose(f);

    f = fopen(SCRATCH_PATH, "r");
    if (f) {
        fgets(back, sizeof back, f);
        fclose(f);
    }

    if (iteration % 3 == 0)
        unlink(SCRATCH_PATH);
}

static void state_load(state_t *st)
{
    FILE *f = fopen(STATE_PATH, "rb");
    memset(st, 0, sizeof *st);
    st->magic = 0x4f57524bu; /* "OWRK" */
    if (!f)
        return;
    if (fread(st, sizeof *st, 1, f) != 1 || st->magic != 0x4f57524bu)
        memset(st, 0, sizeof *st), st->magic = 0x4f57524bu;
    fclose(f);
}

static void state_save(const state_t *st)
{
    FILE *f = fopen(STATE_PATH, "wb");
    if (!f)
        return;
    fwrite(st, sizeof *st, 1, f);
    fclose(f);
}

/* ---------- CPU work ---------- */

static uint32_t compute_statistics(double *mean_out, double *stddev_out)
{
    double samples[SAMPLE_COUNT];
    double sum = 0.0, var = 0.0;

    for (int i = 0; i < SAMPLE_COUNT; i++)
        samples[i] = 20.0 + (double)(rand() % 1000) / 100.0;

    for (int i = 0; i < SAMPLE_COUNT; i++)
        sum += samples[i];
    double mean = sum / SAMPLE_COUNT;

    for (int i = 0; i < SAMPLE_COUNT; i++) {
        double d = samples[i] - mean;
        var += d * d;
    }
    double stddev = 0.0;
    /* simple Newton iteration for square root, no libm needed */
    if (var > 0.0) {
        double x = var / SAMPLE_COUNT;
        stddev = x;
        for (int k = 0; k < 20; k++)
            stddev = 0.5 * (stddev + x / stddev);
    }

    *mean_out = mean;
    *stddev_out = stddev;

    int32_t quantized[SAMPLE_COUNT];
    for (int i = 0; i < SAMPLE_COUNT; i++)
        quantized[i] = (int32_t)(samples[i] * 100.0);
    return fnv1a(quantized, sizeof quantized);
}

/* ---------- per-iteration work ---------- */

static void sync_config_with_server(config_t *cfg, state_t *st)
{
    char resp[RESPONSE_BUF];
    char query[64];
    struct sockaddr_in sa;
    long rev = atol(config_get(cfg, "sync_rev") ? config_get(cfg, "sync_rev") : "0");

    rev++;
    snprintf(query, sizeof query, "/api/config?rev=%ld", rev);

    if (make_addr("192.168.1.1", HTTP_PORT, &sa) == 0) {
        int n = http_exchange((struct sockaddr *)&sa, sizeof sa,
                              "192.168.1.1", query, resp, sizeof resp);
        if (n > 0 && strstr(resp, "200 OK")) {
            char v[32];
            snprintf(v, sizeof v, "%ld", rev);
            config_set(cfg, "sync_rev", v);
            snprintf(v, sizeof v, "%ld", (long)time(NULL));
            config_set(cfg, "last_sync", v);
            st->last_sync_epoch = (uint64_t)time(NULL);
        }
    }
    config_set(cfg, "report_interval", config_get(cfg, "report_interval")
               ? config_get(cfg, "report_interval") : "60");
    config_save(cfg);
}

static void contact_internal_hosts(int iteration)
{
    char payload[96];
    for (size_t i = 0; i < INTERNAL_COUNT; i++) {
        struct sockaddr_in sa;
        char resp[RESPONSE_BUF];

        snprintf(payload, sizeof payload, "dev=owrt-7f3a seq=%d idx=%zu", iteration, i);
        send_udp_telemetry(internal_hosts[i], payload);

        tcp_probe(internal_hosts[i], MQTT_PORT);

        if (make_addr(internal_hosts[i], HTTP_PORT, &sa) == 0)
            http_exchange((struct sockaddr *)&sa, sizeof sa,
                          internal_hosts[i], "/", resp, sizeof resp);
    }
}

static void contact_external_hosts(void)
{
    char resp[RESPONSE_BUF];
    for (size_t i = 0; i < EXTERNAL_COUNT; i++) {
        struct sockaddr_in sa;
        if (resolve_ipv4(external_hosts[i], &sa) != 0)
            continue;
        http_exchange((struct sockaddr *)&sa, sizeof sa,
                      external_hosts[i], "/", resp, sizeof resp);
    }
}

int main(void)
{
    time_t start = time(NULL);
    int iteration = 0;
    state_t st;
    config_t cfg;

    srand((unsigned)(start ^ getpid()));
    signal(SIGPIPE, SIG_IGN);

    state_load(&st);
    config_load(&cfg);

    while (1) {
        time_t now = time(NULL);
        double elapsed = difftime(now, start);
        double remaining = RUN_SECONDS - elapsed;
        if (remaining <= 0)
            break;

        iteration++;

        double mean, stddev;
        uint32_t cks = compute_statistics(&mean, &stddev);
        st.checksum = cks;
        st.iterations = (uint32_t)iteration;

        char line[160];
        snprintf(line, sizeof line, "iter=%d mean=%.2f stddev=%.2f cks=%08x",
                 iteration, mean, stddev, cks);
        log_append(line);
        rotate_log_if_needed();

        scratch_roundtrip(iteration, cks);

        sync_config_with_server(&cfg, &st);

        contact_internal_hosts(iteration);
        contact_external_hosts();

        state_save(&st);

        remaining = RUN_SECONDS - difftime(time(NULL), start);
        if (remaining <= 0)
            break;
        sleep(remaining < LOOP_SLEEP_SEC ? (unsigned)remaining : LOOP_SLEEP_SEC);
    }

    state_save(&st);
    return 0;
}
