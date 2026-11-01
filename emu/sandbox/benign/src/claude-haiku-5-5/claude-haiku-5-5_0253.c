/*
 * iot_telemetry.c - sensor batching and telemetry agent for an OpenWrt device.
 * Plain C99 + POSIX (musl). Runs for about RUN_SECONDS, then exits 0.
 */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS      120
#define SLEEP_SECONDS    10
#define BATCH_MAX        16
#define NET_TIMEOUT_S    2
#define LOG_ROTATE_BYTES 4096
#define DATA_DIR         "/tmp/iot_telemetry"
#define LOG_PATH         DATA_DIR "/readings.log"
#define LOG_OLD_PATH     DATA_DIR "/readings.log.1"
#define STATE_PATH       DATA_DIR "/state.txt"
#define TELEMETRY_IP     "172.50.0.1"
#define TELEMETRY_PORT   1883
#define PROBE_IP         "172.50.0.2"
#define PROBE_PORT       1883
#define GATEWAY_IP       "192.168.1.1"
#define SEED             0x6d5ac9d7fc3aUL

static const char *ext_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define EXT_COUNT (sizeof(ext_hosts) / sizeof(ext_hosts[0]))

struct reading { long ts; char sensor[12]; double value; };
struct batch   { struct reading item[BATCH_MAX]; int count; };

static uint32_t crc_table[256];

static void crc_init(void)
{
    uint32_t c;
    int i, k;

    for (i = 0; i < 256; i++) {
        c = (uint32_t)i;
        for (k = 0; k < 8; k++)
            c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        crc_table[i] = c;
    }
}

static uint32_t crc32_buf(const char *buf, size_t len)
{
    uint32_t c = 0xFFFFFFFFu;
    size_t i;

    for (i = 0; i < len; i++)
        c = crc_table[(c ^ (unsigned char)buf[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

static void append_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "a");

    if (!f)
        return;
    fputs(text, f);
    fclose(f);
}

static int read_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    int iter = 0;

    if (!f)
        return 0;
    if (fscanf(f, "%d", &iter) != 1)
        iter = 0;
    fclose(f);
    return iter;
}

static void write_state(int iter)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "%d\n", iter);
    fclose(f);
}

static void batch_stats(const struct batch *b, double *mean, double *var,
                        double *lo, double *hi)
{
    double sum = 0.0, sq = 0.0;
    int i;

    *lo = *hi = b->item[0].value;
    for (i = 0; i < b->count; i++) {
        double v = b->item[i].value;

        sum += v;
        sq += v * v;
        if (v < *lo)
            *lo = v;
        if (v > *hi)
            *hi = v;
    }
    *mean = sum / b->count;
    *var = sq / b->count - (*mean) * (*mean);
}

static void set_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = NET_TIMEOUT_S;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
}

static void udp_send(const char *ip, int port, const char *data, size_t len)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, data, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static int tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd, rc;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_timeouts(fd);

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return -1;
    }
    rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return rc;
}

static int resolve_host(const char *name)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    rc = getaddrinfo(name, NULL, &hints, &res);
    if (res)
        freeaddrinfo(res);
    return rc == 0 ? 0 : -1;
}

static int http_get(const char *host, const char *path)
{
    struct addrinfo hints, *res = NULL;
    char req[384];
    char buf[256];
    ssize_t n, total = 0;
    int fd, rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res)
        return -1;

    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        freeaddrinfo(res);
        return -1;
    }
    set_timeouts(fd);
    rc = connect(fd, res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);
    if (rc != 0) {
        close(fd);
        return -1;
    }

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);
    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }
    while ((n = recv(fd, buf, sizeof buf, 0)) > 0)
        total += n;

    close(fd);
    return total > 0 ? (int)total : -1;
}

static void take_readings(struct batch *b, long now, int iter)
{
    static const char *names[] = { "temp", "humid", "press" };
    static const double base[] = { 21.5, 48.0, 1013.0 };
    int s;

    for (s = 0; s < 3 && b->count < BATCH_MAX; s++) {
        struct reading *r = &b->item[b->count++];
        double noise = (double)(rand() % 2001 - 1000) / 1000.0;

        r->ts = now;
        strncpy(r->sensor, names[s], sizeof r->sensor - 1);
        r->sensor[sizeof r->sensor - 1] = '\0';
        r->value = base[s] + noise * (1.0 + 0.1 * (iter % 7));
    }
}

static void flush_batch(struct batch *b, int iter)
{
    char path[256], line[128], payload[2048], rd[128], summary[192];
    size_t plen = 0, verified = 0;
    double mean, var, lo, hi;
    uint32_t crc;
    FILE *f;
    int i;

    if (b->count == 0)
        return;

    snprintf(path, sizeof path, DATA_DIR "/batch_%d.txt", iter % 4);
    f = fopen(path, "w");
    for (i = 0; i < b->count; i++) {
        int n = snprintf(line, sizeof line, "%ld,%s,%.3f\n",
                         b->item[i].ts, b->item[i].sensor, b->item[i].value);

        if (n <= 0 || plen + (size_t)n >= sizeof payload)
            break;
        memcpy(payload + plen, line, (size_t)n);
        plen += (size_t)n;
        if (f)
            fputs(line, f);
    }
    if (f)
        fclose(f);

    /* read the batch back and count well-formed records */
    f = fopen(path, "r");
    if (f) {
        while (fgets(rd, sizeof rd, f)) {
            long ts;
            char sensor[12];
            double v;

            if (sscanf(rd, "%ld,%11[^,],%lf", &ts, sensor, &v) == 3)
                verified++;
        }
        fclose(f);
    }

    batch_stats(b, &mean, &var, &lo, &hi);
    crc = crc32_buf(payload, plen);
    udp_send(TELEMETRY_IP, TELEMETRY_PORT, payload, plen);

    snprintf(summary, sizeof summary,
             "batch iter=%d n=%d ok=%lu crc=%08x mean=%.3f var=%.3f min=%.3f max=%.3f\n",
             iter, b->count, (unsigned long)verified, (unsigned)crc,
             mean, var, lo, hi);
    append_text(LOG_PATH, summary);

    b->count = 0;
}

static void rotate_log(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_OLD_PATH);
}

static void cleanup_old(int iter)
{
    char path[256];

    if (iter % 6 == 0) {
        snprintf(path, sizeof path, DATA_DIR "/batch_%d.txt", (iter + 2) % 4);
        remove(path);
    }
}

int main(void)
{
    struct batch b;
    time_t start = time(NULL);
    long remaining;
    int iter, i;
    char msg[160];

    memset(&b, 0, sizeof b);
    srand((unsigned)SEED);
    crc_init();

    if (mkdir(DATA_DIR, 0700) != 0 && errno != EEXIST)
        return 0;

    iter = read_state();

    while (time(NULL) - start < RUN_SECONDS) {
        time_t now = time(NULL);

        iter++;

        take_readings(&b, (long)now, iter);
        snprintf(msg, sizeof msg, "reading iter=%d count=%d\n", iter, b.count);
        append_text(LOG_PATH, msg);

        /* internal device traffic */
        tcp_probe(PROBE_IP, PROBE_PORT);
        http_get(GATEWAY_IP, "/status");

        /* external reachability check every second iteration */
        if (iter % 2 == 0) {
            for (i = 0; i < (int)EXT_COUNT; i++) {
                resolve_host(ext_hosts[i]);
                http_get(ext_hosts[i], "/");
            }
        }

        if (b.count >= BATCH_MAX || iter % 3 == 0)
            flush_batch(&b, iter);

        rotate_log();
        cleanup_old(iter);
        write_state(iter);

        remaining = RUN_SECONDS - (long)(time(NULL) - start);
        if (remaining > 0)
            sleep(remaining < SLEEP_SECONDS ? (unsigned)remaining : SLEEP_SECONDS);
    }

    flush_batch(&b, iter);
    write_state(iter);
    append_text(LOG_PATH, "shutdown\n");
    return 0;
}
