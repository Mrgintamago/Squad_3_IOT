/*
 * iot_telemetry_agent.c
 *
 * Periodic telemetry task for an OpenWrt-based IoT gateway.
 * Samples sensor-style readings, computes simple statistics and CRC32
 * checksums, keeps a size- and age-rotated log under /tmp, reports
 * summaries over UDP, and performs best-effort connectivity checks.
 * Runs for about 120 seconds, then exits with status 0.
 */

#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <dirent.h>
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
#define LOOP_PAUSE_SEC   5
#define NET_TIMEOUT_SEC  3
#define SAMPLE_COUNT     64
#define READ_BACK_COUNT  16
#define TELEMETRY_PORT   9000

#define LOG_BASE         "/tmp/iot_telemetry.log"
#define LOG_MAX_BYTES    16384L
#define LOG_KEEP         3
#define LOG_MAX_AGE_SEC  90

#define READINGS_PATH    "/tmp/iot_readings.dat"
#define READINGS_TMP     "/tmp/iot_readings.tmp"
#define READINGS_MAX     65536L
#define STATE_PATH       "/tmp/iot_state.txt"

#define NUM_INTERNAL     (sizeof internal_hosts / sizeof internal_hosts[0])
#define NUM_EXTERNAL     (sizeof external_hosts / sizeof external_hosts[0])

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static const uint32_t SAMPLE_SEED = 0xb524bbb4u;

typedef struct {
    uint32_t seq;
    int32_t  value;
    uint32_t crc;
} reading_t;

typedef struct {
    double  mean;
    double  variance;
    int32_t min;
    int32_t max;
} stats_t;

typedef struct {
    uint32_t crc_table[256];
    uint32_t node_id;
    uint32_t xs;
    time_t   start;
} agent_t;

static agent_t agent;

/* ---------- helpers ---------- */

static void pause_seconds(long s)
{
    struct timespec ts = { s, 0 };
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR)
        ;
}

static long time_left(const agent_t *a)
{
    return RUN_SECONDS - (long)(time(NULL) - a->start);
}

static uint32_t next_rand(agent_t *a)
{
    uint32_t x = a->xs;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    a->xs = x;
    return x;
}

static void crc_init(uint32_t *table)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        table[i] = c;
    }
}

static uint32_t crc32_buf(const uint32_t *table, const void *data, size_t len)
{
    const unsigned char *p = data;
    uint32_t c = 0xFFFFFFFFu;
    while (len--)
        c = table[(c ^ *p++) & 0xFFu] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

static uint32_t checksum_file(const agent_t *a, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    uint32_t c = 0xFFFFFFFFu;
    unsigned char buf[512];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        for (size_t i = 0; i < n; i++)
            c = a->crc_table[(c ^ buf[i]) & 0xFFu] ^ (c >> 8);
    fclose(f);
    return c ^ 0xFFFFFFFFu;
}

static void log_line(const char *msg)
{
    FILE *f = fopen(LOG_BASE, "a");
    if (!f)
        return;
    fprintf(f, "[%ld] %s\n", (long)time(NULL), msg);
    fclose(f);
}

/* ---------- state file ---------- */

static void load_state(agent_t *a, uint32_t *runs)
{
    unsigned int id = 0, n = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (f) {
        if (fscanf(f, "node_id=%x\nruns=%u", &id, &n) != 2) {
            id = 0;
            n = 0;
        }
        fclose(f);
    }
    if (id == 0)
        id = 0x10000u | ((unsigned int)time(NULL) & 0xFFFFu);
    a->node_id = id;
    *runs = n;
}

static void save_state(const agent_t *a, uint32_t runs)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "node_id=%08x\nruns=%u\nlast_start=%ld\n",
            a->node_id, runs, (long)a->start);
    fclose(f);
}

/* ---------- sampling and readings file ---------- */

static stats_t sample_and_store(agent_t *a, uint32_t seq_base)
{
    int32_t vals[SAMPLE_COUNT];
    double sum = 0.0, sumsq = 0.0;
    int32_t mn = INT32_MAX, mx = INT32_MIN;

    for (int i = 0; i < SAMPLE_COUNT; i++) {
        /* Simulated ADC-style reading: 2048 +/- 512 with noise. */
        int32_t v = 2048 + (int32_t)(next_rand(a) % 1025u) - 512;
        vals[i] = v;
        sum += v;
        sumsq += (double)v * (double)v;
        if (v < mn) mn = v;
        if (v > mx) mx = v;
    }

    stats_t s;
    s.mean = sum / SAMPLE_COUNT;
    s.variance = sumsq / SAMPLE_COUNT - s.mean * s.mean;
    if (s.variance < 0.0)
        s.variance = 0.0;
    s.min = mn;
    s.max = mx;

    FILE *f = fopen(READINGS_PATH, "ab");
    if (f) {
        for (int i = 0; i < SAMPLE_COUNT; i++) {
            reading_t r;
            uint32_t buf[2];
            r.seq = seq_base * SAMPLE_COUNT + (uint32_t)i;
            r.value = vals[i];
            buf[0] = r.seq;
            buf[1] = (uint32_t)r.value;
            r.crc = crc32_buf(a->crc_table, buf, sizeof buf);
            fwrite(&r, sizeof r, 1, f);
        }
        fclose(f);
    }
    return s;
}

static void verify_tail(const agent_t *a, int *ok, int *bad)
{
    *ok = 0;
    *bad = 0;

    FILE *f = fopen(READINGS_PATH, "rb");
    if (!f)
        return;

    if (fseek(f, 0, SEEK_END) == 0) {
        long size = ftell(f);
        long want = READ_BACK_COUNT * (long)sizeof(reading_t);
        long start = size > want ? size - want : 0;
        start -= start % (long)sizeof(reading_t);

        if (fseek(f, start, SEEK_SET) == 0) {
            reading_t r;
            while (fread(&r, sizeof r, 1, f) == 1) {
                uint32_t buf[2] = { r.seq, (uint32_t)r.value };
                if (crc32_buf(a->crc_table, buf, sizeof buf) == r.crc)
                    (*ok)++;
                else
                    (*bad)++;
            }
        }
    }
    fclose(f);
}

static void compact_readings(void)
{
    struct stat st;
    if (stat(READINGS_PATH, &st) != 0 || st.st_size <= READINGS_MAX)
        return;

    long keep = READINGS_MAX / 2;
    keep -= keep % (long)sizeof(reading_t);

    FILE *in = fopen(READINGS_PATH, "rb");
    if (!in)
        return;
    char *buf = malloc((size_t)keep);
    FILE *out = fopen(READINGS_TMP, "wb");

    int ok = 0;
    if (buf && out && fseek(in, -keep, SEEK_END) == 0) {
        size_t n = fread(buf, 1, (size_t)keep, in);
        ok = (n > 0 && fwrite(buf, 1, n, out) == n);
    }

    fclose(in);
    if (out)
        fclose(out);
    free(buf);

    if (ok)
        rename(READINGS_TMP, READINGS_PATH);
    else
        remove(READINGS_TMP);
}

/* ---------- log rotation ---------- */

static void rotate_log_if_needed(void)
{
    struct stat st;
    if (stat(LOG_BASE, &st) != 0 || st.st_size < LOG_MAX_BYTES)
        return;

    char older[96], newer[96];
    for (int i = LOG_KEEP; i >= 1; i--) {
        snprintf(newer, sizeof newer, "%s.%d", LOG_BASE, i);
        remove(newer);
        if (i > 1) {
            snprintf(older, sizeof older, "%s.%d", LOG_BASE, i - 1);
            rename(older, newer);
        }
    }
    snprintf(newer, sizeof newer, "%s.1", LOG_BASE);
    rename(LOG_BASE, newer);
}

static void cleanup_old_logs(void)
{
    DIR *d = opendir("/tmp");
    if (!d)
        return;

    const char *prefix = "iot_telemetry.log.";
    size_t plen = strlen(prefix);
    time_t now = time(NULL);
    struct dirent *e;

    while ((e = readdir(d)) != NULL) {
        if (strncmp(e->d_name, prefix, plen) != 0)
            continue;
        char path[128];
        snprintf(path, sizeof path, "/tmp/%s", e->d_name);
        struct stat st;
        if (stat(path, &st) == 0 && difftime(now, st.st_mtime) > LOG_MAX_AGE_SEC)
            remove(path);
    }
    closedir(d);
}

/* ---------- networking (all failures are silent) ---------- */

static int timed_connect(int fd, const struct sockaddr *sa, socklen_t len, int timeout_sec)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    int rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS)
        return -1;

    if (rc < 0) {
        fd_set wset;
        struct timeval tv = { timeout_sec, 0 };
        FD_ZERO(&wset);
        FD_SET(fd, &wset);
        rc = select(fd + 1, NULL, &wset, NULL, &tv);
        if (rc <= 0)
            return -1;

        int err = 0;
        socklen_t el = sizeof err;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) < 0 || err != 0)
            return -1;
    }

    fcntl(fd, F_SETFL, flags);
    return 0;
}

static void set_io_timeout(int fd, int sec)
{
    struct timeval tv = { sec, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_host(const char *host, const char *port, int timeout_sec)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0 || !res)
        return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        int s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s < 0)
            continue;
        if (timed_connect(s, ai->ai_addr, ai->ai_addrlen, timeout_sec) == 0) {
            fd = s;
            break;
        }
        close(s);
    }

    freeaddrinfo(res);
    if (fd >= 0)
        set_io_timeout(fd, timeout_sec);
    return fd;
}

static void udp_report(const char *ip, const char *payload)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TELEMETRY_PORT);

    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        set_io_timeout(fd, 1);
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    }
    close(fd);
}

static int request_fd(int fd, const char *host, const char *path,
                      char *status, size_t status_len, size_t *bytes)
{
    char req[512];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: iot-telemetry/1.2\r\nConnection: close\r\n\r\n",
                     path, host);

    status[0] = '\0';
    *bytes = 0;
    if (n <= 0 || (size_t)n >= sizeof req)
        return -1;

    size_t sent = 0;
    while (sent < (size_t)n) {
        ssize_t w = send(fd, req + sent, (size_t)n - sent, 0);
        if (w < 0 && errno == EINTR)
            continue;
        if (w <= 0)
            return -1;
        sent += (size_t)w;
    }

    char buf[256];
    for (;;) {
        ssize_t r = recv(fd, buf, sizeof buf, 0);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            break;
        if (*bytes == 0) {
            size_t c = (size_t)r < status_len - 1 ? (size_t)r : status_len - 1;
            memcpy(status, buf, c);
            status[c] = '\0';
        }
        *bytes += (size_t)r;
        if (*bytes > 65536)
            break;
    }

    if (strncmp(status, "HTTP/", 5) != 0)
        return -1;
    const char *sp = strchr(status, ' ');
    return sp ? atoi(sp + 1) : -1;
}

static int fetch(const char *host, const char *path,
                 char *status, size_t status_len, size_t *bytes)
{
    int fd = connect_host(host, "80", NET_TIMEOUT_SEC);
    if (fd < 0) {
        status[0] = '\0';
        *bytes = 0;
        return -1;
    }
    int code = request_fd(fd, host, path, status, status_len, bytes);
    close(fd);
    return code;
}

static void external_checks(const agent_t *a)
{
    char status[64], msg[192];
    size_t bytes = 0;

    for (size_t i = 0; i < NUM_EXTERNAL && time_left(a) > 10; i++) {
        struct addrinfo hints, *res = NULL;
        memset(&hints, 0, sizeof hints);
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;

        if (getaddrinfo(external_hosts[i], "80", &hints, &res) != 0 || !res) {
            snprintf(msg, sizeof msg, "dns host=%s result=failed", external_hosts[i]);
            log_line(msg);
            if (res)
                freeaddrinfo(res);
            continue;
        }

        char ip[INET_ADDRSTRLEN] = "?";
        struct sockaddr_in *sin = (struct sockaddr_in *)res->ai_addr;
        inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof ip);
        freeaddrinfo(res);

        int code = fetch(external_hosts[i], "/", status, sizeof status, &bytes);
        snprintf(msg, sizeof msg, "external host=%s ip=%s http=%d bytes=%zu",
                 external_hosts[i], ip, code, bytes);
        log_line(msg);
    }
}

/* ---------- main loop ---------- */

int main(void)
{
    agent_t *a = &agent;
    uint32_t runs = 0;

    crc_init(a->crc_table);
    load_state(a, &runs);
    a->start = time(NULL);
    a->xs = (SAMPLE_SEED ^ a->node_id) | 1u;

    uint32_t seq_base = runs * 1000u;
    uint32_t iter = 0;

    char msg[256], summary[160], status[64];
    size_t bytes = 0;

    while (time_left(a) > 0) {
        iter++;

        stats_t st = sample_and_store(a, seq_base + iter);

        int ok = 0, bad = 0;
        verify_tail(a, &ok, &bad);
        compact_readings();
        rotate_log_if_needed();
        cleanup_old_logs();

        uint32_t log_crc = checksum_file(a, LOG_BASE);

        snprintf(summary, sizeof summary,
                 "node=%08x seq=%u mean=%.1f var=%.1f min=%ld max=%ld",
                 a->node_id, seq_base + iter, st.mean, st.variance,
                 (long)st.min, (long)st.max);
        snprintf(msg, sizeof msg,
                 "iter=%u %s verify_ok=%d verify_bad=%d log_crc=%08x",
                 iter, summary, ok, bad, log_crc);
        log_line(msg);

        for (size_t i = 0; i < NUM_INTERNAL && time_left(a) > 0; i++) {
            udp_report(internal_hosts[i], summary);
            int code = fetch(internal_hosts[i], "/status", status, sizeof status, &bytes);
            snprintf(msg, sizeof msg, "internal host=%s http=%d bytes=%zu",
                     internal_hosts[i], code, bytes);
            log_line(msg);
        }

        if (iter % 3 == 0)
            external_checks(a);

        long left = time_left(a);
        if (left <= 0)
            break;
        pause_seconds(left < LOOP_PAUSE_SEC ? left : LOOP_PAUSE_SEC);
    }

    save_state(a, runs + 1);
    log_line("run complete");
    return 0;
}
