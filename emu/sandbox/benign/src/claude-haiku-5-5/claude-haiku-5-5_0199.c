/*
 * device_sync.c - benign IoT device task for an OpenWrt-style node:
 * configuration sync, telemetry sampling, log/state handling and
 * periodic connectivity checks, bounded to about 120 seconds.
 *
 * Build: gcc -std=c99 -Wall -O2 -o device_sync device_sync.c
 */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define RUN_SECONDS      120
#define SAMPLE_PERIOD    5
#define IO_TIMEOUT_SEC   1
#define BUDGET_MARGIN    3
#define SEED             0x00c4dc4a94c3ULL

#define CONFIG_PATH      "/tmp/device_sync.conf"
#define CONFIG_TMP       "/tmp/device_sync.conf.tmp"
#define LOG_PATH         "/tmp/device_telemetry.log"
#define LOG_ROTATED      "/tmp/device_telemetry.log.1"
#define STATE_PATH       "/tmp/device_sync.state"
#define STATE_BAK        "/tmp/device_sync.state.bak"
#define LOG_ROTATE_BYTES 4096

#define MAX_KEYS         32
#define KEY_LEN          64
#define VAL_LEN          128

#define TELEMETRY_PORT   9999
#define TCP_PROBE_PORT   8883

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    char key[KEY_LEN];
    char val[VAL_LEN];
} kv_t;

typedef struct {
    double mean, median, var, min, max;
} stats_t;

static unsigned long long rng_state = SEED;

static unsigned int rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (unsigned int)(rng_state >> 33);
}

/* Standard CRC-32 (reflected, polynomial 0xEDB88320). */
static unsigned int crc32_buf(const unsigned char *p, size_t n)
{
    unsigned int crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static int budget_left(time_t start)
{
    return difftime(time(NULL), start) < (double)(RUN_SECONDS - BUDGET_MARGIN);
}

/* ---------- key=value configuration handling ---------- */

static int kv_find(const kv_t *kv, int n, const char *key)
{
    int i;
    for (i = 0; i < n; i++)
        if (strcmp(kv[i].key, key) == 0)
            return i;
    return -1;
}

static void kv_set(kv_t *kv, int *n, const char *key, const char *val)
{
    int i = kv_find(kv, *n, key);

    if (i < 0) {
        if (*n >= MAX_KEYS)
            return;
        i = (*n)++;
        strncpy(kv[i].key, key, KEY_LEN - 1);
        kv[i].key[KEY_LEN - 1] = '\0';
    }
    strncpy(kv[i].val, val, VAL_LEN - 1);
    kv[i].val[VAL_LEN - 1] = '\0';
}

static int kv_load(const char *path, kv_t *kv)
{
    char line[KEY_LEN + VAL_LEN + 2];
    int n = 0;
    FILE *f = fopen(path, "r");

    if (!f)
        return 0;

    while (fgets(line, sizeof line, f)) {
        size_t len = strlen(line);
        char *eq;

        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';

        eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = '\0';
        kv_set(kv, &n, line, eq + 1);
    }
    fclose(f);
    return n;
}

/* Read the config, update sync bookkeeping, and write it back atomically. */
static void config_sync(time_t now, unsigned long iter)
{
    kv_t kv[MAX_KEYS];
    char num[VAL_LEN];
    char body[MAX_KEYS * (KEY_LEN + VAL_LEN + 2)];
    size_t len = 0;
    int n = kv_load(CONFIG_PATH, kv);
    int i;
    FILE *f;

    if (n == 0) {
        kv_set(kv, &n, "device_id", "ow-node-07");
        kv_set(kv, &n, "server", "172.50.0.2");
        kv_set(kv, &n, "server_port", "8883");
        kv_set(kv, &n, "sample_period", "5");
        kv_set(kv, &n, "log_limit", "4096");
    }

    snprintf(num, sizeof num, "%lu", iter);
    kv_set(kv, &n, "sync_count", num);
    snprintf(num, sizeof num, "%ld", (long)now);
    kv_set(kv, &n, "last_sync", num);

    for (i = 0; i < n; i++)
        len += (size_t)snprintf(body + len, sizeof body - len, "%s=%s\n",
                                kv[i].key, kv[i].val);

    f = fopen(CONFIG_TMP, "w");
    if (!f)
        return;
    fwrite(body, 1, len, f);
    fclose(f);
    rename(CONFIG_TMP, CONFIG_PATH);
}

/* ---------- telemetry sampling (CPU work) ---------- */

static stats_t sample_and_compute(unsigned int *crc_out)
{
    double r[64], sorted[64];
    double sum = 0.0, sq = 0.0;
    stats_t s;
    int i, j;

    s.min = 1e9;
    s.max = -1e9;
    for (i = 0; i < 64; i++) {
        r[i] = 20.0 + (double)(rng_next() % 1000) / 100.0;
        sum += r[i];
        sq += r[i] * r[i];
        if (r[i] < s.min) s.min = r[i];
        if (r[i] > s.max) s.max = r[i];
    }
    s.mean = sum / 64.0;
    s.var = sq / 64.0 - s.mean * s.mean;

    /* Insertion sort on a copy to get the median. */
    memcpy(sorted, r, sizeof r);
    for (i = 1; i < 64; i++) {
        double key = sorted[i];
        for (j = i - 1; j >= 0 && sorted[j] > key; j--)
            sorted[j + 1] = sorted[j];
        sorted[j + 1] = key;
    }
    s.median = (sorted[31] + sorted[32]) / 2.0;

    *crc_out = crc32_buf((const unsigned char *)r, sizeof r);
    return s;
}

/* ---------- log handling ---------- */

static void log_rotate_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        unlink(LOG_ROTATED);
        rename(LOG_PATH, LOG_ROTATED);
    }
}

static void log_append(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");

    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

static unsigned long log_readback(void)
{
    FILE *f = fopen(LOG_PATH, "r");
    unsigned long lines = 0;
    int ch;

    if (!f)
        return 0;
    while ((ch = fgetc(f)) != EOF)
        if (ch == '\n')
            lines++;
    fclose(f);
    return lines;
}

/* Rotate the previous state file to a backup every 4th iteration, then write. */
static void state_update(unsigned long iter, unsigned int crc, unsigned long lines)
{
    FILE *f;

    if (iter % 4 == 0) {
        unlink(STATE_BAK);
        rename(STATE_PATH, STATE_BAK);   /* harmless if STATE_PATH is absent */
    }

    f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iter=%lu\ncrc=%08x\nlog_lines=%lu\nseed=%012llx\n",
            iter, crc, lines, (unsigned long long)SEED);
    fclose(f);
}

/* ---------- networking (short timeouts, failures ignored) ---------- */

/* Non-blocking connect that gives up after `secs` seconds. Returns 0 on success. */
static int connect_with_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0)
        return -1;
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t el = sizeof err;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

static void udp_send(const char *ip, unsigned short port, const char *msg, size_t n)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, msg, n, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static int tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    int fd, rc;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    rc = connect_with_timeout(fd, (struct sockaddr *)&sa, sizeof sa, IO_TIMEOUT_SEC);
    close(fd);
    return rc;
}

static int resolve_host(const char *name, char *out, size_t outlen)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(name, NULL, &hints, &res) != 0 || !res)
        return -1;

    sin = (struct sockaddr_in *)res->ai_addr;
    if (!inet_ntop(AF_INET, &sin->sin_addr, out, outlen)) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

/* Simple HTTP/1.0 GET on port 80; stores the status line in `status`. */
static int http_get(const char *host, const char *path, char *status, size_t slen)
{
    struct addrinfo hints, *res = NULL, *ai;
    struct timeval tv;
    char req[512];
    char resp[256];
    ssize_t got;
    int fd = -1, ok = 0;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res)
        return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        if (connect_with_timeout(fd, ai->ai_addr, ai->ai_addrlen, IO_TIMEOUT_SEC) == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0)
        return -1;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: ow-device-sync/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);

    if (send(fd, req, strlen(req), 0) >= 0) {
        got = recv(fd, resp, sizeof resp - 1, 0);
        if (got > 0) {
            size_t i = 0;

            resp[got] = '\0';
            if (status && slen > 0) {
                while (i + 1 < slen && i < (size_t)got &&
                       resp[i] != '\r' && resp[i] != '\n') {
                    status[i] = resp[i];
                    i++;
                }
                status[i] = '\0';
            }
            ok = 1;
        }
    }

    close(fd);
    return ok ? 0 : -1;
}

static void network_round(time_t start, unsigned long iter)
{
    char msg[160];
    char status[64];
    char ip[INET_ADDRSTRLEN];
    size_t i;

    snprintf(msg, sizeof msg, "{\"dev\":\"ow-node-07\",\"seq\":%lu,\"t\":%ld}\n",
             iter, (long)time(NULL));

    for (i = 0; i < N_INTERNAL && budget_left(start); i++) {
        udp_send(internal_hosts[i], TELEMETRY_PORT, msg, strlen(msg));
        tcp_probe(internal_hosts[i], TCP_PROBE_PORT);
        http_get(internal_hosts[i], "/", status, sizeof status);
    }

    for (i = 0; i < N_EXTERNAL && budget_left(start); i++) {
        if (resolve_host(external_hosts[i], ip, sizeof ip) == 0)
            http_get(external_hosts[i], "/", status, sizeof status);
    }
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    unsigned long iter = 0;
    unsigned long lines;
    unsigned int crc;
    stats_t st;
    char line[192];

    while (budget_left(start)) {
        time_t now = time(NULL);
        double elapsed;
        long left;

        iter++;

        /* 1. Configuration sync */
        config_sync(now, iter);

        /* 2. Telemetry sampling and statistics */
        st = sample_and_compute(&crc);
        log_rotate_if_needed();
        snprintf(line, sizeof line,
                 "%ld seq=%lu mean=%.3f median=%.3f var=%.3f min=%.2f max=%.2f crc=%08x\n",
                 (long)now, iter, st.mean, st.median, st.var, st.min, st.max, crc);
        log_append(line);
        lines = log_readback();

        /* 3. State file */
        state_update(iter, crc, lines);

        /* 4. Connectivity checks */
        network_round(start, iter);

        /* 5. Sleep until the next sample, respecting the total run time */
        elapsed = difftime(time(NULL), start);
        left = (long)((double)RUN_SECONDS - elapsed);
        if (left > 0)
            sleep((unsigned int)(left < SAMPLE_PERIOD ? left : SAMPLE_PERIOD));
    }

    return 0;
}
