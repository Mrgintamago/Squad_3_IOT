/*
 * iot_telemetry_agent.c
 * Benign IoT telemetry, sensor logging and firmware manifest check (OpenWrt/musl).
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

#define RUN_SECONDS       120
#define IO_TIMEOUT_SEC    2
#define SEED_HEX          "4b18f7cd143f"
#define LOCAL_FW_VERSION  "1.4.2"
#define FW_SERVER         "192.168.1.1"
#define FW_MANIFEST_PATH  "/firmware/manifest.txt"
#define TELEMETRY_PORT    "5140"
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_OLD_PATH      "/tmp/iot_telemetry.log.1"
#define STATE_PATH        "/tmp/iot_state.dat"
#define MANIFEST_TMP      "/tmp/iot_fw_manifest.tmp"
#define LOG_ROTATE_BYTES  4096L
#define RESP_BUF_SIZE     1024

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

static uint64_t rng_state;

static uint64_t rng_next(void)
{
    uint64_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    rng_state = x;
    return x;
}

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

/* Non-blocking connect with a bounded wait. Returns 0 on success. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t el = sizeof(err);

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc > 0) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return rc;
}

static int tcp_open_host(const char *host, const char *port)
{
    struct addrinfo hints, *res = NULL, *ai;
    struct timeval tv;
    int fd = -1;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0 || !res)
        return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        if (connect_timeout(fd, ai->ai_addr, ai->ai_addrlen, IO_TIMEOUT_SEC) == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);

    if (fd >= 0) {
        tv.tv_sec = IO_TIMEOUT_SEC;
        tv.tv_usec = 0;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    }
    return fd;
}

/* Minimal HTTP/1.0 GET. Response is stored NUL-terminated in buf. */
static int http_get(const char *host, const char *path, char *buf, size_t cap)
{
    char req[384];
    size_t total = 0;
    ssize_t r;
    int n, fd;

    if (cap == 0)
        return -1;

    fd = tcp_open_host(host, "80");
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof(req),
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/1.4\r\nConnection: close\r\n\r\n",
                 path, host);
    if (n <= 0 || (size_t)n >= sizeof(req) || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    while (total + 1 < cap && (r = recv(fd, buf + total, cap - 1 - total, 0)) > 0)
        total += (size_t)r;

    buf[total] = '\0';
    close(fd);
    return (int)total;
}

static void udp_telemetry(const char *ip, const char *payload)
{
    struct addrinfo hints, *res = NULL;
    int fd;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(ip, TELEMETRY_PORT, &hints, &res) != 0 || !res)
        return;

    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0) {
        sendto(fd, payload, strlen(payload), 0, res->ai_addr, res->ai_addrlen);
        close(fd);
    }
    freeaddrinfo(res);
}

static int dns_resolve(const char *host, char *out, size_t outlen)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res)
        return -1;

    sin = (struct sockaddr_in *)res->ai_addr;
    if (!inet_ntop(AF_INET, &sin->sin_addr, out, outlen)) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

static void append_log(const char *line)
{
    struct stat st;
    int fd;
    ssize_t w;

    if (stat(LOG_PATH, &st) == 0 && st.st_size >= LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_OLD_PATH);

    fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0)
        return;
    w = write(fd, line, strlen(line));
    (void)w;
    close(fd);
}

static int version_newer(const char *a, const char *b)
{
    int a1 = 0, a2 = 0, a3 = 0, b1 = 0, b2 = 0, b3 = 0;

    sscanf(a, "%d.%d.%d", &a1, &a2, &a3);
    sscanf(b, "%d.%d.%d", &b1, &b2, &b3);
    if (a1 != b1)
        return a1 > b1;
    if (a2 != b2)
        return a2 > b2;
    return a3 > b3;
}

/* Downloads only the manifest text; never fetches or writes a firmware image. */
static void check_firmware_manifest(void)
{
    char resp[RESP_BUF_SIZE];
    char line[128];
    char remote[32] = "";
    char msg[192];
    char *body;
    FILE *f;

    if (http_get(FW_SERVER, FW_MANIFEST_PATH, resp, sizeof(resp)) <= 0) {
        append_log("fw_check,status=unreachable\n");
        return;
    }

    body = strstr(resp, "\r\n\r\n");
    if (!body)
        return;
    body += 4;

    f = fopen(MANIFEST_TMP, "w");
    if (!f)
        return;
    fputs(body, f);
    fclose(f);

    f = fopen(MANIFEST_TMP, "r");
    if (f) {
        while (fgets(line, sizeof(line), f)) {
            if (strncmp(line, "version=", 8) == 0)
                sscanf(line + 8, "%31s", remote);
        }
        fclose(f);
    }
    unlink(MANIFEST_TMP);

    if (remote[0]) {
        snprintf(msg, sizeof(msg),
                 "fw_check,local=%s,remote=%s,update_available=%d\n",
                 LOCAL_FW_VERSION, remote, version_newer(remote, LOCAL_FW_VERSION));
        append_log(msg);
    }
}

static void sample_sensors(unsigned iter)
{
    char line[160];
    unsigned s;
    double val;

    for (s = 0; s < 4; s++) {
        val = 20.0 + (double)(rng_next() % 1000) / 100.0;
        snprintf(line, sizeof(line), "%ld,sensor=%u,iter=%u,val=%.2f\n",
                 (long)time(NULL), s, iter, val);
        append_log(line);
    }
}

/* Reads the log back, computes simple statistics and a checksum. */
static void analyze_log(uint32_t *crc_out, double *mean_out, double *var_out, unsigned *count_out)
{
    char line[256];
    char stats[160];
    double sum = 0.0, sumsq = 0.0, mean = 0.0, var = 0.0;
    unsigned n = 0;
    uint32_t crc = 0;
    FILE *f;
    char *p;
    double v;

    *crc_out = 0;
    *mean_out = 0.0;
    *var_out = 0.0;
    *count_out = 0;

    f = fopen(LOG_PATH, "r");
    if (!f)
        return;

    while (fgets(line, sizeof(line), f)) {
        p = strstr(line, "val=");
        if (!p)
            continue;
        v = strtod(p + 4, NULL);
        sum += v;
        sumsq += v * v;
        n++;
        crc ^= crc32_buf((const unsigned char *)line, strlen(line));
    }
    fclose(f);

    if (n) {
        mean = sum / n;
        var = sumsq / n - mean * mean;
        if (var < 0.0)
            var = 0.0;
    }

    snprintf(stats, sizeof(stats), "stats,n=%u,mean=%.3f,var=%.3f,crc=%08x\n",
             n, mean, var, crc);
    append_log(stats);

    *crc_out = crc;
    *mean_out = mean;
    *var_out = var;
    *count_out = n;
}

static void save_state(unsigned iter, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "iter=%u\ncrc=%08x\nseed=%s\n", iter, crc, SEED_HEX);
    fclose(f);
}

static void load_state(unsigned *iter)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned v = 0;

    if (!f)
        return;
    if (fscanf(f, "iter=%u", &v) == 1)
        *iter = v;
    fclose(f);
}

static void rotate_cleanup(unsigned iter)
{
    if (iter % 5 == 0)
        unlink(LOG_OLD_PATH);
}

static void network_round(unsigned iter)
{
    char payload[128];
    char line[256];
    char ip[64];
    char buf[256];
    size_t ii, ei, i;
    int fd, n;

    ii = (size_t)(rng_next() % N_INTERNAL);
    ei = (size_t)(rng_next() % N_EXTERNAL);

    /* UDP telemetry to every internal device. */
    for (i = 0; i < N_INTERNAL; i++) {
        snprintf(payload, sizeof(payload),
                 "{\"dev\":\"gw-01\",\"seq\":%u,\"t\":%ld}", iter, (long)time(NULL));
        udp_telemetry(internal_hosts[i], payload);
    }

    /* TCP connection attempt and HTTP request to one internal device. */
    fd = tcp_open_host(internal_hosts[ii], "80");
    snprintf(line, sizeof(line), "tcp,%s,%s\n", internal_hosts[ii],
             fd >= 0 ? "open" : "closed");
    append_log(line);
    if (fd >= 0)
        close(fd);

    n = http_get(internal_hosts[ii], "/status", buf, sizeof(buf));
    snprintf(line, sizeof(line), "http,%s,%d\n", internal_hosts[ii], n);
    append_log(line);

    /* DNS lookup and HTTP GET for one external host. */
    if (dns_resolve(external_hosts[ei], ip, sizeof(ip)) == 0) {
        snprintf(line, sizeof(line), "dns,%s,%s\n", external_hosts[ei], ip);
        append_log(line);

        n = http_get(external_hosts[ei], "/", buf, sizeof(buf));
        snprintf(line, sizeof(line), "http,%s,%d\n", external_hosts[ei], n);
        append_log(line);
    } else {
        snprintf(line, sizeof(line), "dns,%s,fail\n", external_hosts[ei]);
        append_log(line);
    }
}

int main(void)
{
    unsigned iter = 0;
    time_t start = time(NULL);
    double elapsed, remaining;
    unsigned pause;
    uint32_t crc = 0;
    double mean = 0.0, var = 0.0;
    unsigned count = 0;

    signal(SIGPIPE, SIG_IGN);

    rng_state = strtoull(SEED_HEX, NULL, 16);
    if (rng_state == 0)
        rng_state = 1;

    load_state(&iter);

    for (;;) {
        elapsed = difftime(time(NULL), start);
        if (elapsed >= RUN_SECONDS)
            break;

        iter++;

        sample_sensors(iter);
        network_round(iter);
        if (iter % 3 == 1)
            check_firmware_manifest();

        analyze_log(&crc, &mean, &var, &count);
        rotate_cleanup(iter);
        save_state(iter, crc);

        elapsed = difftime(time(NULL), start);
        remaining = RUN_SECONDS - elapsed;
        if (remaining <= 0)
            break;

        pause = 2 + (unsigned)(rng_next() % 5);
        if ((double)pause > remaining)
            pause = (unsigned)remaining;
        if (pause)
            sleep(pause);
    }

    return 0;
}
