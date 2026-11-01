/*
 * devlogd.c - telemetry and log maintenance task for an OpenWrt device.
 *
 * Rotates log and reading files by size and age, records simulated sensor
 * readings, computes simple statistics and checksums, and sends best-effort
 * telemetry. Network and file failures are ignored so the task keeps running
 * when no network is available.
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

#define RUN_SECONDS        120
#define ITER_SLEEP_SEC     10
#define NET_TIMEOUT_SEC    2
#define MAX_FILE_BYTES     4096L
#define MAX_FILE_AGE_SEC   60
#define SAMPLE_COUNT       10
#define MEDIAN_WINDOW      64
#define SEED_VALUE         0x7f23aae30519ULL

#define LOG_DIR            "/tmp/devlogd"
#define LOG_FILE           "/tmp/devlogd/telemetry.log"
#define LOG_ROTATED        "/tmp/devlogd/telemetry.log.1"
#define READINGS_FILE      "/tmp/devlogd/readings.csv"
#define READINGS_ROTATED   "/tmp/devlogd/readings.csv.1"
#define STATE_FILE         "/tmp/devlogd/state.dat"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

/* FNV-1a 32-bit hash. */
static uint32_t fnv1a(const unsigned char *data, size_t len)
{
    uint32_t h = 2166136261u;
    size_t i;
    for (i = 0; i < len; i++) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h;
}

static uint32_t checksum_file(const char *path)
{
    unsigned char buf[MAX_FILE_BYTES];
    FILE *fp = fopen(path, "rb");
    size_t n;
    if (!fp)
        return 0;
    n = fread(buf, 1, sizeof buf, fp);
    fclose(fp);
    return fnv1a(buf, n);
}

static void ensure_dir(void)
{
    if (mkdir(LOG_DIR, 0755) != 0 && errno != EEXIST)
        return;
}

static void append_log(const char *msg)
{
    FILE *fp = fopen(LOG_FILE, "a");
    if (!fp)
        return;
    fprintf(fp, "%ld %s\n", (long)time(NULL), msg);
    fclose(fp);
}

/* Rotate a file when it is too large or too old; drop stale rotated copies. */
static void rotate_file(const char *path, const char *rotated)
{
    struct stat st;
    time_t now = time(NULL);

    if (stat(path, &st) == 0 &&
        (st.st_size >= MAX_FILE_BYTES || (now - st.st_mtime) >= MAX_FILE_AGE_SEC)) {
        remove(rotated);
        if (rename(path, rotated) == 0)
            append_log("rotated file");
    }

    if (stat(rotated, &st) == 0 && (now - st.st_mtime) > 3 * MAX_FILE_AGE_SEC)
        remove(rotated);
}

static void load_state(unsigned *iter)
{
    FILE *fp = fopen(STATE_FILE, "r");
    if (!fp)
        return;
    if (fscanf(fp, "%u", iter) != 1)
        *iter = 0;
    fclose(fp);
}

static void save_state(unsigned iter, uint32_t csum)
{
    FILE *fp = fopen(STATE_FILE, "w");
    if (!fp)
        return;
    fprintf(fp, "%u %08lx\n", iter, (unsigned long)csum);
    fclose(fp);
}

static void collect_readings(void)
{
    FILE *fp = fopen(READINGS_FILE, "a");
    int i;
    if (!fp)
        return;
    for (i = 0; i < SAMPLE_COUNT; i++)
        fprintf(fp, "%.2f\n", 20.0 + (rand() % 1000) / 100.0);
    fclose(fp);
}

/* Read back recent readings, compute mean, deviation and median. */
static void report_stats(void)
{
    double values[MEDIAN_WINDOW];
    double sum = 0.0, sumsq = 0.0, v, tmp, mean, var, median;
    unsigned long n = 0;
    unsigned long i, j;
    char msg[160];
    FILE *fp = fopen(READINGS_FILE, "r");

    if (!fp)
        return;

    while (fscanf(fp, "%lf", &v) == 1) {
        sum += v;
        sumsq += v * v;
        if (n < MEDIAN_WINDOW)
            values[n] = v;
        n++;
    }
    fclose(fp);

    if (n == 0)
        return;

    mean = sum / (double)n;
    var = sumsq / (double)n - mean * mean;
    if (var < 0.0)
        var = 0.0;

    /* Insertion sort over the window, then take the middle value. */
    {
        unsigned long count = n < MEDIAN_WINDOW ? n : MEDIAN_WINDOW;
        for (i = 1; i < count; i++) {
            tmp = values[i];
            for (j = i; j > 0 && values[j - 1] > tmp; j--)
                values[j] = values[j - 1];
            values[j] = tmp;
        }
        median = values[count / 2];
    }

    snprintf(msg, sizeof msg, "stats n=%lu mean=%.2f sd=%.2f median=%.2f",
             n, mean, var > 0.0 ? __builtin_sqrt(var) : 0.0, median);
    append_log(msg);
}

static int open_socket(int type)
{
    struct timeval tv;
    int fd = socket(AF_INET, type, 0);
    if (fd < 0)
        return -1;
    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    return fd;
}

static void send_udp_telemetry(struct in_addr addr, unsigned seq, uint32_t csum)
{
    char payload[128];
    struct sockaddr_in dst;
    int n, fd = open_socket(SOCK_DGRAM);

    if (fd < 0)
        return;

    memset(&dst, 0, sizeof dst);
    dst.sin_family = AF_INET;
    dst.sin_port = htons(9999);
    dst.sin_addr = addr;

    n = snprintf(payload, sizeof payload, "telemetry seq=%u csum=%08lx",
                 seq, (unsigned long)csum);
    if (n > 0)
        sendto(fd, payload, (size_t)n, 0, (struct sockaddr *)&dst, sizeof dst);

    close(fd);
}

static void tcp_probe(struct in_addr addr, uint16_t port)
{
    struct sockaddr_in sa;
    int fd = open_socket(SOCK_STREAM);

    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    sa.sin_addr = addr;

    connect(fd, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static void http_get(struct in_addr addr, const char *host)
{
    char req[256], buf[512], msg[160];
    struct sockaddr_in sa;
    int code = 0, n, fd = open_socket(SOCK_STREAM);
    ssize_t r;

    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(80);
    sa.sin_addr = addr;

    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) == 0) {
        n = snprintf(req, sizeof req,
                     "GET / HTTP/1.1\r\nHost: %s\r\nUser-Agent: devlogd/1.0\r\n"
                     "Connection: close\r\n\r\n", host);
        if (n > 0 && send(fd, req, (size_t)n, 0) > 0) {
            r = recv(fd, buf, sizeof buf - 1, 0);
            if (r > 0) {
                buf[r] = '\0';
                sscanf(buf, "HTTP/%*s %3d", &code);
            }
        }
        snprintf(msg, sizeof msg, "http %s status=%d", host, code);
        append_log(msg);
    }

    close(fd);
}

static void resolve_and_fetch(const char *name)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sa;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(name, "80", &hints, &res) != 0 || res == NULL)
        return;

    sa = (struct sockaddr_in *)res->ai_addr;
    http_get(sa->sin_addr, name);
    freeaddrinfo(res);
}

int main(void)
{
    time_t start = time(NULL);
    unsigned iter = 0;
    unsigned i;
    uint32_t csum = 0;
    long left;

    srand((unsigned)SEED_VALUE);
    ensure_dir();
    load_state(&iter);

    for (;;) {
        left = RUN_SECONDS - (long)(time(NULL) - start);
        if (left <= 0)
            break;

        iter++;

        rotate_file(LOG_FILE, LOG_ROTATED);
        rotate_file(READINGS_FILE, READINGS_ROTATED);

        collect_readings();
        report_stats();

        csum = checksum_file(LOG_FILE);
        save_state(iter, csum);

        for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
            struct in_addr addr;
            if (inet_pton(AF_INET, internal_hosts[i], &addr) != 1)
                continue;
            send_udp_telemetry(addr, iter, csum);
            tcp_probe(addr, 8080);
            http_get(addr, internal_hosts[i]);
        }

        for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++)
            resolve_and_fetch(external_hosts[i]);

        left = RUN_SECONDS - (long)(time(NULL) - start);
        if (left <= 0)
            break;
        sleep((unsigned)(left < ITER_SLEEP_SEC ? left : ITER_SLEEP_SEC));
    }

    append_log("devlogd finished");
    return 0;
}
