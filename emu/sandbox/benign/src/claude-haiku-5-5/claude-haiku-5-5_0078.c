/*
 * iot_telemetry.c - benign IoT telemetry agent for OpenWrt (musl libc).
 * Sends heartbeats to a controller, tracks missed replies, performs short
 * connectivity checks with strict timeouts, keeps log/state files under /tmp,
 * and does light local computation. Runs for about RUN_SECONDS, then exits 0.
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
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

#define RUN_SECONDS        120
#define LOOP_SLEEP_MS      5000
#define NET_TIMEOUT_MS     1000
#define HTTP_TIMEOUT_MS    2000
#define MAX_MISSED         3
#define HISTORY_LEN        32
#define HTTP_BUF           512
#define LOG_ROTATE_BYTES   4096

#define LOG_DIR            "/tmp/iot_telemetry"
#define READINGS_FILE      LOG_DIR "/readings.log"
#define EVENTS_FILE        LOG_DIR "/events.log"
#define STATE_FILE         LOG_DIR "/state.txt"
#define STATE_TMP          LOG_DIR "/state.tmp"

#define CONTROLLER_IP      "172.50.0.1"
#define CONTROLLER_PORT    9000
#define PEER_IP            "172.50.0.2"
#define PEER_PORT          "8080"
#define GATEWAY_IP         "192.168.1.1"
#define GATEWAY_PORT       "80"

static const char *external_hosts[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

static const char VARIATION_SEED[] = "c6f4f261af4d";

static int64_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    if (ms <= 0)
        return;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static uint32_t seed_from_string(const char *s)
{
    uint32_t h = 2166136261u;
    for (; *s; s++) {
        h ^= (unsigned char)*s;
        h *= 16777619u;
    }
    return h;
}

static uint32_t lcg_next(uint32_t *state)
{
    *state = *state * 1103515245u + 12345u;
    return (*state >> 16) & 0x7fffu;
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

static void set_socket_timeout(int fd, int ms)
{
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* ---- Disk helpers (all paths are under /tmp) ---------------------------- */

static void ensure_dir(void)
{
    mkdir(LOG_DIR, 0755);   /* EEXIST is fine */
}

static void append_event(const char *fmt, ...)
{
    FILE *f = fopen(EVENTS_FILE, "a");
    if (!f)
        return;
    fprintf(f, "%lld ", (long long)time(NULL));
    /* simple pass-through of pre-formatted text */
    fprintf(f, "%s\n", fmt);
    fclose(f);
}

static void append_reading(uint32_t seq, double temp, double hum, uint32_t crc)
{
    FILE *f = fopen(READINGS_FILE, "a");
    if (!f)
        return;
    fprintf(f, "%u,%lld,%.2f,%.2f,%08x\n",
            seq, (long long)time(NULL), temp, hum, (unsigned int)crc);
    fclose(f);
}

static void rotate_log_if_large(void)
{
    struct stat st;
    if (stat(READINGS_FILE, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        remove(READINGS_FILE ".1");
        rename(READINGS_FILE, READINGS_FILE ".1");
    }
}

static int summarize_readings(double *mean, double *variance, long *count)
{
    FILE *f = fopen(READINGS_FILE, "r");
    char line[128];
    double sum = 0.0, sumsq = 0.0, t;
    long n = 0;

    if (!f)
        return -1;

    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "%*u,%*lld,%lf", &t) == 1) {
            sum += t;
            sumsq += t * t;
            n++;
        }
    }
    fclose(f);

    if (n == 0)
        return -1;

    *mean = sum / (double)n;
    *variance = sumsq / (double)n - (*mean) * (*mean);
    if (*variance < 0.0)
        *variance = 0.0;
    *count = n;
    return 0;
}

static void read_state(uint32_t *seq, int *missed)
{
    FILE *f = fopen(STATE_FILE, "r");
    char line[64];

    if (!f)
        return;

    while (fgets(line, sizeof line, f)) {
        unsigned int s;
        int m;
        if (sscanf(line, "seq=%u", &s) == 1)
            *seq = s;
        else if (sscanf(line, "missed=%d", &m) == 1)
            *missed = m;
    }
    fclose(f);
}

static void write_state(uint32_t seq, int missed, int iter)
{
    FILE *f = fopen(STATE_TMP, "w");
    if (!f)
        return;
    fprintf(f, "seq=%u\nmissed=%d\niterations=%d\n", seq, missed, iter);
    fclose(f);
    rename(STATE_TMP, STATE_FILE);   /* atomic replace within /tmp */
}

/* ---- Network helpers ----------------------------------------------------- */

/* Sends one heartbeat and waits briefly for a reply.
 * Returns 1 if a reply arrived, 0 if not, -1 on local error. */
static int udp_heartbeat(const char *ip, int port,
                         const char *payload, char *reply, size_t reply_len)
{
    struct sockaddr_in addr;
    ssize_t n;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return -1;

    set_socket_timeout(fd, NET_TIMEOUT_MS);

    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);

    if (inet_pton(AF_INET, ip, &addr.sin_addr) != 1 ||
        connect(fd, (struct sockaddr *)&addr, sizeof addr) < 0 ||
        send(fd, payload, strlen(payload), 0) < 0) {
        close(fd);
        return -1;
    }

    n = recv(fd, reply, reply_len - 1, 0);
    close(fd);

    if (n <= 0)
        return 0;

    reply[n] = '\0';
    return 1;
}

/* Non-blocking connect with a hard timeout. Returns fd or -1. */
static int tcp_connect_timeout(const char *host, const char *port, int timeout_ms)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        int flags, rc;

        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;

        flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);

        rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
        if (rc < 0 && errno == EINPROGRESS) {
            fd_set wfds;
            struct timeval tv;
            int err = 0;
            socklen_t elen = sizeof err;

            FD_ZERO(&wfds);
            FD_SET(fd, &wfds);
            tv.tv_sec = timeout_ms / 1000;
            tv.tv_usec = (timeout_ms % 1000) * 1000;

            if (select(fd + 1, NULL, &wfds, NULL, &tv) == 1) {
                getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
                rc = (err == 0) ? 0 : -1;
            } else {
                rc = -1;
            }
        }

        if (rc == 0) {
            fcntl(fd, F_SETFL, flags);      /* back to blocking, with timeouts */
            set_socket_timeout(fd, timeout_ms);
            break;
        }

        close(fd);
        fd = -1;
    }

    freeaddrinfo(res);
    return fd;
}

/* Simple HTTP/1.0 GET. Returns 0 if any response bytes arrived. */
static int http_get(const char *host, const char *port, const char *path, int *status)
{
    char req[256];
    char buf[HTTP_BUF];
    size_t total = 0;
    ssize_t r;
    int n, fd;

    *status = 0;

    fd = tcp_connect_timeout(host, port, HTTP_TIMEOUT_MS);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\n"
                 "Host: %s\r\n"
                 "User-Agent: iot-telemetry/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);

    if (n < 0 || (size_t)n >= sizeof req || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    while (total < sizeof buf - 1 &&
           (r = recv(fd, buf + total, sizeof buf - 1 - total, 0)) > 0)
        total += (size_t)r;

    close(fd);
    buf[total] = '\0';

    if (total >= 12 && strncmp(buf, "HTTP/1.", 7) == 0)
        *status = atoi(buf + 9);

    return total > 0 ? 0 : -1;
}

/* Resolves and fetches each external host. Returns how many responded. */
static int external_checks(void)
{
    int ok = 0;
    size_t i;

    for (i = 0; i < N_EXTERNAL; i++) {
        struct addrinfo hints, *res = NULL;
        int status = 0;

        memset(&hints, 0, sizeof hints);
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;

        if (getaddrinfo(external_hosts[i], "80", &hints, &res) != 0)
            continue;
        freeaddrinfo(res);

        if (http_get(external_hosts[i], "80", "/", &status) == 0)
            ok++;
    }
    return ok;
}

/* ---- Main loop ----------------------------------------------------------- */

int main(void)
{
    static double history[HISTORY_LEN];
    uint32_t rng = seed_from_string(VARIATION_SEED);
    uint32_t seq = 0;
    int missed = 0;
    int iter = 0;
    int64_t start = mono_ms();
    char payload[256];
    char reply[128];

    ensure_dir();
    read_state(&seq, &missed);

    while (mono_ms() - start < (int64_t)RUN_SECONDS * 1000) {
        double temp, hum, mean = 0.0, var = 0.0;
        long count = 0;
        unsigned char blob[64];
        uint32_t crc;
        int hb, len, fd, status = 0, reachable;
        int64_t elapsed;
        long remaining;

        iter++;
        seq++;

        /* 1. Heartbeat to the controller and missed-reply tracking. */
        snprintf(payload, sizeof payload, "HB seq=%u uptime_ms=%lld",
                 seq, (long long)(mono_ms() - start));
        hb = udp_heartbeat(CONTROLLER_IP, CONTROLLER_PORT, payload,
                           reply, sizeof reply);
        if (hb == 1) {
            missed = 0;
        } else {
            missed++;
            if (missed >= MAX_MISSED) {
                append_event("controller unreachable");
            }
        }

        /* 2. Local network activity, skipped while the controller is down. */
        if (missed < MAX_MISSED) {
            /* TCP connection attempt to internal peer. */
            fd = tcp_connect_timeout(PEER_IP, PEER_PORT, NET_TIMEOUT_MS);
            if (fd >= 0) {
                send(fd, "PING\n", 5, 0);
                close(fd);
            }

            /* Simple HTTP request to the gateway. */
            http_get(GATEWAY_IP, GATEWAY_PORT, "/status", &status);

            /* External DNS lookups followed by HTTP GET on port 80. */
            reachable = external_checks();
            {
                char ev[64];
                snprintf(ev, sizeof ev, "external reachable=%d/%d",
                         reachable, (int)N_EXTERNAL);
                append_event(ev);
            }
        }

        /* 3. Sensor simulation and light CPU work. */
        temp = 20.0 + (double)(lcg_next(&rng) % 1000) / 100.0;
        hum = 40.0 + (double)(lcg_next(&rng) % 2000) / 100.0;

        len = snprintf((char *)blob, sizeof blob, "%.2f,%.2f", temp, hum);
        crc = crc32_buf(blob, (size_t)(len > 0 ? len : 0));

        history[(iter - 1) % HISTORY_LEN] = temp;

        /* 4. Disk activity: append, rotate, read back, persist state. */
        append_reading(seq, temp, hum, crc);
        rotate_log_if_large();

        if (summarize_readings(&mean, &var, &count) == 0) {
            char ev[96];
            snprintf(ev, sizeof ev, "stats n=%ld mean=%.2f var=%.2f",
                     count, mean, var);
            append_event(ev);
        }

        write_state(seq, missed, iter);

        /* 5. Sleep until the next iteration, bounded by the run budget. */
        elapsed = mono_ms() - start;
        remaining = (long)((int64_t)RUN_SECONDS * 1000 - elapsed);
        if (remaining > 0)
            sleep_ms(remaining < LOOP_SLEEP_MS ? remaining : LOOP_SLEEP_MS);
    }

    write_state(seq, missed, iter);
    return 0;
}
