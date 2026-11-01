#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS        120
#define NET_TIMEOUT_S     2
#define SEED_HEX          "0fae1f6db605"
#define FW_LOCAL_VERSION  "1.4.2"
#define FW_MANIFEST_HOST  "172.50.0.1"
#define FW_MANIFEST_PATH  "/firmware/manifest.json"
#define TELEMETRY_PORT    9000
#define PROBE_PORT        "8080"
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_ROTATED       "/tmp/iot_telemetry.log.1"
#define STATE_PATH        "/tmp/iot_state.dat"
#define READINGS_PATH     "/tmp/iot_readings.csv"
#define LOG_MAX_BYTES     16384L
#define READINGS_MAX      400L
#define HTTP_BUF          1024

static const char *const INTERNAL_HOSTS[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *const EXTERNAL_HOSTS[] = {"www.google.com", "www.bing.com", "example.com"};

typedef struct {
    long iteration;
    uint32_t last_crc;
} State;

/* ---------- CPU helpers ---------- */

static uint32_t lcg_next(uint32_t *s)
{
    *s = *s * 1664525u + 1013904223u;
    return *s;
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    return ~crc;
}

/* ---------- logging and files ---------- */

static void rotate_log_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_MAX_BYTES) {
        remove(LOG_ROTATED);
        rename(LOG_PATH, LOG_ROTATED);
    }
}

static void log_event(const char *msg)
{
    rotate_log_if_needed();
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%ld %s\n", (long)time(NULL), msg);
    fclose(f);
}

static void append_reading(long ts, double v)
{
    FILE *f = fopen(READINGS_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%ld,%.2f\n", ts, v);
    fclose(f);
}

/* Returns number of readings summarised, or -1 if none. */
static long compute_stats(double *mean, double *var)
{
    FILE *f = fopen(READINGS_PATH, "r");
    char line[64];
    double sum = 0.0, sumsq = 0.0;
    long n = 0;

    if (!f)
        return -1;
    while (n < READINGS_MAX && fgets(line, sizeof line, f)) {
        char *comma = strchr(line, ',');
        if (!comma)
            continue;
        double v = strtod(comma + 1, NULL);
        sum += v;
        sumsq += v * v;
        n++;
    }
    fclose(f);

    if (n == 0)
        return -1;
    *mean = sum / (double)n;
    *var = sumsq / (double)n - (*mean) * (*mean);
    if (*var < 0.0)
        *var = 0.0;
    return n;
}

static void load_state(State *st)
{
    FILE *f = fopen(STATE_PATH, "r");
    long it = 0;
    unsigned int crc = 0;

    if (!f)
        return;
    if (fscanf(f, "%ld %u", &it, &crc) == 2) {
        st->iteration = it;
        st->last_crc = (uint32_t)crc;
    }
    fclose(f);
}

static void save_state(const State *st)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "%ld %u\n", st->iteration, (unsigned int)st->last_crc);
    fclose(f);
}

/* ---------- networking helpers (all bounded by timeouts) ---------- */

static int connect_with_timeout(const char *host, const char *port, int timeout_s)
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
        int flags, rc;
        struct timeval tv;

        if (s < 0)
            continue;

        flags = fcntl(s, F_GETFL, 0);
        fcntl(s, F_SETFL, flags | O_NONBLOCK);

        rc = connect(s, ai->ai_addr, ai->ai_addrlen);
        if (rc < 0 && errno == EINPROGRESS) {
            fd_set wfds;
            tv.tv_sec = timeout_s;
            tv.tv_usec = 0;
            FD_ZERO(&wfds);
            FD_SET(s, &wfds);
            if (select(s + 1, NULL, &wfds, NULL, &tv) == 1) {
                int err = 0;
                socklen_t len = sizeof err;
                getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &len);
                rc = err ? -1 : 0;
            } else {
                rc = -1;
            }
        }

        if (rc == 0) {
            fcntl(s, F_SETFL, flags);
            tv.tv_sec = timeout_s;
            tv.tv_usec = 0;
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
            setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
            fd = s;
            break;
        }
        close(s);
    }

    freeaddrinfo(res);
    return fd;
}

/* Returns number of body+header bytes received, or -1 on failure. */
static long http_get(const char *host, const char *path, char *out, size_t outsz)
{
    char req[512];
    size_t total = 0;
    ssize_t r;
    int n, fd;

    fd = connect_with_timeout(host, "80", NET_TIMEOUT_S);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n < 0 || (size_t)n >= sizeof req || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    if (out && outsz > 0) {
        while (total < outsz - 1) {
            r = recv(fd, out + total, outsz - 1 - total, 0);
            if (r <= 0)
                break;
            total += (size_t)r;
        }
        out[total] = '\0';
    }

    close(fd);
    return (long)total;
}

static void send_udp_telemetry(const char *ip, uint16_t port, const char *payload)
{
    struct sockaddr_in sa;
    int s = socket(AF_INET, SOCK_DGRAM, 0);

    if (s < 0)
        return;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(s, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(s);
}

/* ---------- application tasks ---------- */

static void check_firmware_manifest(void)
{
    char body[HTTP_BUF];
    char remote[32] = "unknown";
    char msg[192];
    const char *k, *q1, *q2;
    long n;

    n = http_get(FW_MANIFEST_HOST, FW_MANIFEST_PATH, body, sizeof body);
    if (n <= 0) {
        log_event("fw-check: manifest unavailable");
        return;
    }

    k = strstr(body, "\"version\"");
    if (k) {
        q1 = strchr(k + 9, '"');
        if (q1) {
            q2 = strchr(q1 + 1, '"');
            if (q2 && (size_t)(q2 - q1 - 1) < sizeof remote) {
                memcpy(remote, q1 + 1, (size_t)(q2 - q1 - 1));
                remote[q2 - q1 - 1] = '\0';
            }
        }
    }

    snprintf(msg, sizeof msg, "fw-check: remote=%s local=%s status=%s",
             remote, FW_LOCAL_VERSION,
             strcmp(remote, FW_LOCAL_VERSION) == 0 ? "current" : "update-available");
    log_event(msg);
}

static void check_internal(const char *ip, long it)
{
    char payload[128], msg[160], body[256];
    int fd;
    long http_bytes;

    snprintf(payload, sizeof payload, "{\"it\":%ld,\"ip\":\"%s\",\"ok\":1}", it, ip);
    send_udp_telemetry(ip, TELEMETRY_PORT, payload);

    fd = connect_with_timeout(ip, PROBE_PORT, NET_TIMEOUT_S);
    if (fd >= 0)
        close(fd);

    http_bytes = http_get(ip, "/status", body, sizeof body);

    snprintf(msg, sizeof msg, "internal: %s tcp=%s http=%ld",
             ip, fd >= 0 ? "open" : "closed", http_bytes);
    log_event(msg);
}

static void check_external(const char *host)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;
    char ip[INET_ADDRSTRLEN] = "?";
    char msg[192], buf[512];
    long n;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res) {
        snprintf(msg, sizeof msg, "dns: %s unresolved", host);
        log_event(msg);
        if (res)
            freeaddrinfo(res);
        return;
    }

    sin = (struct sockaddr_in *)res->ai_addr;
    inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof ip);
    freeaddrinfo(res);

    n = http_get(host, "/", buf, sizeof buf);
    snprintf(msg, sizeof msg, "http: %s (%s) bytes=%ld", host, ip, n);
    log_event(msg);
}

/* ---------- main loop ---------- */

int main(void)
{
    State st = {0, 0};
    uint32_t rng = (uint32_t)strtoull(SEED_HEX, NULL, 16);
    unsigned char block[4096];
    time_t start = time(NULL);
    char msg[200];

    signal(SIGPIPE, SIG_IGN);
    load_state(&st);
    log_event("agent: start");

    while (time(NULL) - start < RUN_SECONDS) {
        long it, count = -1;
        double mean = 0.0, var = 0.0;
        time_t remaining;
        size_t i;

        st.iteration++;
        it = st.iteration;

        /* Sensor readings: generate, append, summarise, occasionally delete. */
        for (int j = 0; j < 8; j++) {
            double v = 20.0 + (double)(lcg_next(&rng) % 1500u) / 100.0;
            append_reading((long)time(NULL), v);
        }
        count = compute_stats(&mean, &var);
        if (count >= READINGS_MAX)
            remove(READINGS_PATH);

        /* CPU work: checksum over a pseudo-random block. */
        for (i = 0; i < sizeof block; i++)
            block[i] = (unsigned char)(lcg_next(&rng) >> 24);
        st.last_crc = crc32_buf(block, sizeof block);

        snprintf(msg, sizeof msg, "stats it=%ld n=%ld mean=%.2f var=%.3f crc=%08lx",
                 it, count, mean, var, (unsigned long)st.last_crc);
        log_event(msg);

        /* Internal endpoints: UDP telemetry, TCP probe, HTTP request. */
        for (i = 0; i < sizeof INTERNAL_HOSTS / sizeof INTERNAL_HOSTS[0]; i++)
            check_internal(INTERNAL_HOSTS[i], it);

        /* Firmware manifest check: read-only, nothing is written from it. */
        if (it % 6 == 1)
            check_firmware_manifest();

        /* External hosts: DNS lookup then HTTP GET on port 80. */
        if (it % 4 == 2) {
            for (i = 0; i < sizeof EXTERNAL_HOSTS / sizeof EXTERNAL_HOSTS[0]; i++)
                check_external(EXTERNAL_HOSTS[i]);
        }

        save_state(&st);

        remaining = (time_t)RUN_SECONDS - (time(NULL) - start);
        if (remaining <= 0)
            break;
        sleep(remaining < 5 ? (unsigned int)remaining : 5u);
    }

    log_event("agent: stop");
    return 0;
}
