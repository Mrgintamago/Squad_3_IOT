/* iot_telemetry.c - log rotation, sensor-style telemetry and connectivity
 * checks for an OpenWrt device (musl libc, C99, POSIX only). */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define WORK_DIR        "/tmp/iot_telemetry"
#define EVENT_LOG       WORK_DIR "/events.log"
#define READINGS_FILE   WORK_DIR "/readings.dat"
#define STATE_FILE      WORK_DIR "/state.cfg"
#define ROTATE_BYTES    (64L * 1024L)
#define ROTATE_AGE      60
#define RUN_SECONDS     120
#define LOOP_SLEEP      5
#define NET_TIMEOUT_S   2
#define READINGS_BATCH  32
#define SEED_STR        "0ac9c0b4f096"

static uint32_t rng_state;

/* ---------- small helpers ---------- */

static uint32_t fnv1a(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    return h;
}

static uint32_t lcg_next(void)
{
    rng_state = rng_state * 1103515245u + 12345u;
    return (rng_state >> 16) & 0x7fff;
}

static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;
    for (i = 0; i < len; i++) {
        crc ^= buf[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    return ~crc;
}

/* ---------- log rotation ---------- */

static void rotate_if_needed(const char *path)
{
    struct stat st;
    time_t now = time(NULL);
    char old[256];

    if (stat(path, &st) != 0)
        return;

    if (st.st_size >= ROTATE_BYTES || (now - st.st_mtime) >= ROTATE_AGE) {
        snprintf(old, sizeof old, "%s.1", path);
        remove(old);
        rename(path, old);
    }
}

/* ---------- local telemetry ---------- */

static void generate_readings(uint32_t iter, uint32_t variant)
{
    FILE *f = fopen(READINGS_FILE, "a");
    int i;

    if (!f)
        return;

    rng_state = variant + iter;
    for (i = 0; i < READINGS_BATCH; i++)
        fprintf(f, "%d %u\n", (int)(lcg_next() % 1000), iter);

    fclose(f);
}

static int read_stats(double *mean, double *var, uint32_t *crc)
{
    FILE *f = fopen(READINGS_FILE, "r");
    struct stat st;
    unsigned char *buf;
    size_t got;
    char *p, *end;
    double sum = 0.0, sumsq = 0.0;
    int n = 0;

    if (!f)
        return 0;

    if (fstat(fileno(f), &st) != 0 || st.st_size <= 0) {
        fclose(f);
        return 0;
    }

    buf = malloc((size_t)st.st_size + 1);
    if (!buf) {
        fclose(f);
        return 0;
    }

    got = fread(buf, 1, (size_t)st.st_size, f);
    fclose(f);
    buf[got] = '\0';

    *crc = crc32_buf(buf, got);

    p = (char *)buf;
    while (*p) {
        long v = strtol(p, &end, 10);
        if (end != p) {
            sum += (double)v;
            sumsq += (double)v * (double)v;
            n++;
        }
        p = strchr(end, '\n');
        if (!p)
            break;
        p++;
    }

    free(buf);

    if (n == 0)
        return 0;

    *mean = sum / n;
    *var = sumsq / n - (*mean) * (*mean);
    return n;
}

static void save_state(uint32_t iter, uint32_t crc, double mean)
{
    FILE *f = fopen(STATE_FILE, "w");
    if (!f)
        return;
    fprintf(f, "iter %u\ncrc %08x\nmean %.2f\n", iter, crc, mean);
    fclose(f);
}

static uint32_t load_state(void)
{
    FILE *f = fopen(STATE_FILE, "r");
    uint32_t iter = 0;

    if (!f)
        return 0;
    if (fscanf(f, "iter %u", &iter) != 1)
        iter = 0;
    fclose(f);
    return iter;
}

static void append_event(uint32_t iter, double mean, double var,
                         uint32_t crc, int internal_ok, int external_ok)
{
    FILE *f = fopen(EVENT_LOG, "a");
    if (!f)
        return;
    fprintf(f, "%ld iter=%u mean=%.2f var=%.2f crc=%08x internal=%d external=%d\n",
            (long)time(NULL), iter, mean, var, crc, internal_ok, external_ok);
    fclose(f);
}

/* ---------- networking (all bounded by short timeouts) ---------- */

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t sl, int secs)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, sa, sl);

    if (rc != 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t el = sizeof err;

        tv.tv_sec = secs;
        tv.tv_usec = 0;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);

        if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

static int udp_send(const char *ip, unsigned short port, const char *payload)
{
    struct sockaddr_in sa;
    int fd, rc = -1;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        rc = sendto(fd, payload, strlen(payload), 0,
                    (struct sockaddr *)&sa, sizeof sa) < 0 ? -1 : 0;

    close(fd);
    return rc;
}

static int tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    int fd, rc = -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        rc = connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_S);

    close(fd);
    return rc;
}

/* Resolves host (name or dotted IPv4), sends a simple HTTP/1.0 GET on port 80
 * and reads the start of the reply. Returns bytes received, or -1 on failure. */
static int http_get(const char *host, const char *path)
{
    struct addrinfo hints, *res = NULL;
    struct timeval tv;
    char req[384], buf[256];
    int fd = -1, rc = -1, n;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res)
        return -1;

    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0 &&
        connect_timeout(fd, res->ai_addr, res->ai_addrlen, NET_TIMEOUT_S) == 0) {

        snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\n"
                 "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                 path, host);

        tv.tv_sec = NET_TIMEOUT_S;
        tv.tv_usec = 0;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

        if (send(fd, req, strlen(req), 0) >= 0) {
            n = recv(fd, buf, sizeof buf - 1, 0);
            if (n > 0)
                rc = n;
        }
    }

    if (fd >= 0)
        close(fd);
    freeaddrinfo(res);
    return rc;
}

static int internal_round(uint32_t iter, double mean)
{
    char payload[96];
    int ok = 0;

    snprintf(payload, sizeof payload, "telemetry iter=%u mean=%.2f", iter, mean);

    udp_send("172.50.0.1", 9514, payload);
    ok += (tcp_probe("172.50.0.2", 8080) == 0);
    ok += (http_get("192.168.1.1", "/") >= 0);

    return ok;
}

static int external_round(void)
{
    static const char *hosts[] = { "www.google.com", "www.bing.com", "example.com" };
    int i, ok = 0;

    for (i = 0; i < 3; i++)
        ok += (http_get(hosts[i], "/") >= 0);

    return ok;
}

/* ---------- main loop ---------- */

int main(void)
{
    uint32_t variant = fnv1a(SEED_STR);
    uint32_t iter, crc = 0;
    time_t start = time(NULL);
    double mean = 0.0, var = 0.0;
    int n, internal_ok, external_ok;

    mkdir(WORK_DIR, 0755);
    iter = load_state();

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        rotate_if_needed(EVENT_LOG);
        rotate_if_needed(READINGS_FILE);

        generate_readings(iter, variant);

        n = read_stats(&mean, &var, &crc);
        (void)n;

        internal_ok = internal_round(iter, mean);
        external_ok = external_round();

        append_event(iter, mean, var, crc, internal_ok, external_ok);
        save_state(iter, crc, mean);

        iter++;
        sleep(LOOP_SLEEP);
    }

    return 0;
}
