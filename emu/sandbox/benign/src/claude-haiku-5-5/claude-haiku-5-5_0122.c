/*
 * iot_agent.c - periodic telemetry and firmware-manifest check for an OpenWrt device.
 * Build: $(CC) -std=c99 -Os -Wall -o iot_agent iot_agent.c
 */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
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

#define AGENT_VERSION       "1.4.2"
#define DEVICE_ID           "OWRT-45ee110b13d1"
#define RUN_SECONDS         120
#define CONNECT_TIMEOUT     2
#define IO_TIMEOUT          3
#define LOOP_SLEEP_MAX      8
#define READINGS_PER_ITER   256
#define LOG_MAX_BYTES       4096
#define RESP_MAX            2048

#define LOG_FILE            "/tmp/iot_telemetry.log"
#define LOG_OLD             "/tmp/iot_telemetry.log.1"
#define STATE_FILE          "/tmp/iot_state.dat"
#define STATE_TMP           "/tmp/iot_state.tmp"
#define FW_DIR              "/tmp/iot_fw_check"
#define FW_MANIFEST         "/tmp/iot_fw_check/manifest_last.txt"
#define FW_MANIFEST_TMP     "/tmp/iot_fw_check/manifest.tmp"

static const char *INTERNAL_HOSTS[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };

/* ---------- PRNG and CPU work ---------- */

static uint64_t rng_state = 0x45ee110b13d1ULL;

static uint32_t rng_next(void)
{
    rng_state ^= rng_state >> 12;
    rng_state ^= rng_state << 25;
    rng_state ^= rng_state >> 27;
    return (uint32_t)((rng_state * 0x2545F4914F6CDD1DULL) >> 32);
}

static uint32_t crc32_update(uint32_t crc, const unsigned char *p, size_t n)
{
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++) {
            if (crc & 1)
                crc = (crc >> 1) ^ 0xEDB88320u;
            else
                crc >>= 1;
        }
    }
    return ~crc;
}

typedef struct {
    double mean;
    double var;
    uint32_t crc;
} stats_t;

static void make_readings(int32_t *buf, int n, stats_t *out)
{
    double sum = 0.0, sq = 0.0;

    for (int i = 0; i < n; i++) {
        buf[i] = (int32_t)(rng_next() % 1000);  /* simulated sensor value */
        sum += buf[i];
    }

    double mean = sum / n;
    for (int i = 0; i < n; i++) {
        double d = buf[i] - mean;
        sq += d * d;
    }

    out->mean = mean;
    out->var = sq / n;
    out->crc = crc32_update(0, (const unsigned char *)buf, (size_t)n * sizeof(int32_t));
}

/* Moving average over a window; counts windows above a threshold. */
static int smooth_and_count(const int32_t *v, int n, int32_t threshold)
{
    const int W = 8;
    int above = 0;

    for (int i = 0; i + W <= n; i++) {
        int64_t acc = 0;
        for (int j = 0; j < W; j++)
            acc += v[i + j];
        if (acc / W > threshold)
            above++;
    }
    return above;
}

/* ---------- Disk: log, rotation, state file ---------- */

static int append_log(const char *line)
{
    FILE *f = fopen(LOG_FILE, "a");
    if (!f)
        return -1;
    fputs(line, f);
    fclose(f);
    return 0;
}

static long file_size(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0)
        return -1;
    return (long)st.st_size;
}

static void rotate_log_if_needed(void)
{
    if (file_size(LOG_FILE) > LOG_MAX_BYTES) {
        unlink(LOG_OLD);                /* only our own rotated copy */
        rename(LOG_FILE, LOG_OLD);
    }
}

static int count_log_lines(void)
{
    FILE *f = fopen(LOG_FILE, "r");
    if (!f)
        return -1;

    int lines = 0, c;
    while ((c = fgetc(f)) != EOF) {
        if (c == '\n')
            lines++;
    }
    fclose(f);
    return lines;
}

typedef struct {
    unsigned long iter;
    uint32_t last_crc;
    long log_lines;
} state_t;

static int save_state(const state_t *s)
{
    FILE *f = fopen(STATE_TMP, "w");
    if (!f)
        return -1;

    fprintf(f, "iter=%lu\ncrc=%08lx\nlines=%ld\n",
            s->iter, (unsigned long)s->last_crc, s->log_lines);
    if (fclose(f) != 0)
        return -1;

    return rename(STATE_TMP, STATE_FILE);
}

static int load_state(state_t *s)
{
    FILE *f = fopen(STATE_FILE, "r");
    if (!f)
        return -1;

    unsigned long crc = 0;
    int ok = fscanf(f, "iter=%lu\ncrc=%lx\nlines=%ld\n",
                    &s->iter, &crc, &s->log_lines);
    fclose(f);

    s->last_crc = (uint32_t)crc;
    return ok == 3 ? 0 : -1;
}

/* ---------- Network helpers (IPv4, bounded timeouts) ---------- */

static int set_nonblock(int fd, int on)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    return fcntl(fd, F_SETFL, on ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK));
}

static int connect_with_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    set_nonblock(fd, 1);

    int rc = connect(fd, sa, len);
    if (rc != 0) {
        if (errno != EINPROGRESS)
            return -1;

        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { secs, 0 };

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0)
            return -1;

        int err = 0;
        socklen_t el = sizeof(err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) != 0 || err != 0)
            return -1;
    }

    set_nonblock(fd, 0);
    return 0;
}

static int tcp_connect_host(const char *host, const char *port)
{
    struct addrinfo hints, *res = NULL, *ai;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    int fd = -1;
    for (ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;

        struct timeval tv = { IO_TIMEOUT, 0 };
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

        if (connect_with_timeout(fd, ai->ai_addr, ai->ai_addrlen, CONNECT_TIMEOUT) == 0)
            break;

        close(fd);
        fd = -1;
    }

    freeaddrinfo(res);
    return fd;
}

static int resolve_host(const char *host, char *ip_out, size_t ip_len)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res)
        return -1;

    const struct sockaddr_in *sin = (const struct sockaddr_in *)res->ai_addr;
    inet_ntop(AF_INET, &sin->sin_addr, ip_out, (socklen_t)ip_len);
    freeaddrinfo(res);
    return 0;
}

static int http_get(const char *host, const char *path, char *body, size_t body_len)
{
    int fd = tcp_connect_host(host, "80");
    if (fd < 0)
        return -1;

    char req[512];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/%s\r\n"
                     "Connection: close\r\n\r\n",
                     path, host, AGENT_VERSION);
    if (n < 0 || (size_t)n >= sizeof req) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)n, 0) != (ssize_t)n) {
        close(fd);
        return -1;
    }

    size_t total = 0;
    while (total + 1 < body_len) {
        ssize_t r = recv(fd, body + total, body_len - 1 - total, 0);
        if (r <= 0)
            break;
        total += (size_t)r;
    }

    body[total] = '\0';
    close(fd);
    return (int)total;
}

static int udp_send(const char *host, const char *port, const void *data, size_t len)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;

    if (getaddrinfo(host, port, &hints, &res) != 0 || !res)
        return -1;

    int rc = -1;
    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0) {
        struct timeval tv = { IO_TIMEOUT, 0 };
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        rc = sendto(fd, data, len, 0, res->ai_addr, res->ai_addrlen) == (ssize_t)len ? 0 : -1;
        close(fd);
    }

    freeaddrinfo(res);
    return rc;
}

/* ---------- Firmware manifest check (manifest only, never firmware) ---------- */

static void check_firmware_manifest(unsigned long iter)
{
    char body[RESP_MAX];
    int n = http_get("172.50.0.1", "/firmware/manifest.json", body, sizeof body);
    if (n <= 0)
        return;

    const char *payload = strstr(body, "\r\n\r\n");
    payload = payload ? payload + 4 : body;

    /* Cache the manifest in our own directory under /tmp. */
    FILE *f = fopen(FW_MANIFEST_TMP, "w");
    if (f) {
        fputs(payload, f);
        fclose(f);
        rename(FW_MANIFEST_TMP, FW_MANIFEST);
    }

    char remote[32] = "";
    const char *v = strstr(payload, "\"version\"");
    if (v) {
        const char *q = strchr(v + 9, '"');
        if (q)
            sscanf(q, "\"%31[^\"]", remote);
    }

    if (remote[0] != '\0') {
        char line[192];
        snprintf(line, sizeof line, "fw_check iter=%lu remote=%s local=%s status=%s\n",
                 iter, remote, AGENT_VERSION,
                 strcmp(remote, AGENT_VERSION) == 0 ? "current" : "update_available");
        append_log(line);
    }
}

/* ---------- One round of network activity ---------- */

static void network_round(unsigned long iter)
{
    char pkt[256];
    snprintf(pkt, sizeof pkt, "dev=%s ver=%s iter=%lu\n", DEVICE_ID, AGENT_VERSION, iter);

    /* UDP telemetry to internal collectors */
    for (size_t i = 0; i < sizeof INTERNAL_HOSTS / sizeof *INTERNAL_HOSTS; i++)
        udp_send(INTERNAL_HOSTS[i], "5005", pkt, strlen(pkt));

    /* TCP connection attempt to an internal service */
    int fd = tcp_connect_host("172.50.0.2", "8080");
    if (fd >= 0)
        close(fd);

    /* Simple HTTP request to the gateway */
    char body[RESP_MAX];
    http_get("192.168.1.1", "/", body, sizeof body);

    /* External hosts: DNS lookup, then HTTP GET on port 80, every other iteration */
    if (iter % 2 == 0) {
        for (size_t i = 0; i < sizeof EXTERNAL_HOSTS / sizeof *EXTERNAL_HOSTS; i++) {
            char ip[INET_ADDRSTRLEN];
            if (resolve_host(EXTERNAL_HOSTS[i], ip, sizeof ip) == 0)
                http_get(EXTERNAL_HOSTS[i], "/", body, sizeof body);
        }
    }
}

/* ---------- Main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    rng_state ^= (uint64_t)start;
    if (rng_state == 0)
        rng_state = 0x45ee110b13d1ULL;

    mkdir(FW_DIR, 0700);                /* ignore EEXIST */

    state_t st = { 0, 0, 0 };
    load_state(&st);                    /* resume if a previous run left state */

    static int32_t readings[READINGS_PER_ITER];

    for (;;) {
        time_t now = time(NULL);
        if ((long)(now - start) >= RUN_SECONDS)
            break;

        st.iter++;

        /* CPU work: synthetic readings, statistics, checksum, filtering */
        stats_t s;
        make_readings(readings, READINGS_PER_ITER, &s);
        int above = smooth_and_count(readings, READINGS_PER_ITER, 500);

        /* Disk: rotate if needed, append a reading line, persist state */
        rotate_log_if_needed();

        char line[256];
        snprintf(line, sizeof line,
                 "ts=%ld iter=%lu mean=%.2f var=%.2f crc=%08lx above=%d\n",
                 (long)now, st.iter, s.mean, s.var, (unsigned long)s.crc, above);
        append_log(line);

        st.last_crc = s.crc;
        st.log_lines = count_log_lines();
        save_state(&st);

        /* Read the state back and verify it matches what was written */
        state_t check;
        if (load_state(&check) == 0 && check.iter == st.iter && check.last_crc == st.last_crc) {
            /* state verified */
        }

        /* Occasionally delete the rotated copy */
        if (st.iter % 10 == 0)
            unlink(LOG_OLD);

        /* Network activity */
        network_round(st.iter);

        /* Firmware manifest check every third iteration */
        if (st.iter % 3 == 0)
            check_firmware_manifest(st.iter);

        /* Sleep between iterations, never past the run budget */
        long remaining = RUN_SECONDS - (long)(time(NULL) - start);
        if (remaining <= 0)
            break;

        long nap = remaining < LOOP_SLEEP_MAX ? remaining : LOOP_SLEEP_MAX;
        sleep((unsigned int)nap);
    }

    return 0;
}
