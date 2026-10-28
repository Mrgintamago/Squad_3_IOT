/* iot_telemetry.c - benign IoT telemetry agent for OpenWrt (musl), C99/POSIX */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS         120
#define LOOP_SLEEP_SEC      5
#define DEVICE_SEED         0x6307bfeb0913ULL
#define BATCH_MAX           16
#define MSG_TOPIC_MAX       32
#define MSG_PAYLOAD_MAX     128
#define BATCH_BUF_MAX       (BATCH_MAX * (MSG_TOPIC_MAX + MSG_PAYLOAD_MAX + 2) + 1)
#define READ_BUF            512
#define LOG_ROTATE_BYTES    4096
#define CONNECT_TIMEOUT     2
#define IO_TIMEOUT          3
#define MQTT_LIKE_PORT      1883
#define MQTT_LIKE_PORT_STR  "1883"
#define TELEMETRY_IP        "172.50.0.1"

#define READINGS_FILE       "/tmp/iot_readings.log"
#define READINGS_OLD        "/tmp/iot_readings.log.1"
#define BATCH_FILE          "/tmp/iot_batch.dat"
#define STATE_FILE          "/tmp/iot_state.cfg"

static const char *internal_ips[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL ((int)(sizeof internal_ips / sizeof internal_ips[0]))
#define N_EXTERNAL ((int)(sizeof external_hosts / sizeof external_hosts[0]))

static uint32_t crc_table[256];
static char batch_topic[BATCH_MAX][MSG_TOPIC_MAX];
static char batch_payload[BATCH_MAX][MSG_PAYLOAD_MAX];
static int batch_len = 0;

/* ---------- CPU helpers ---------- */

static void crc_init(void) {
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        crc_table[i] = c;
    }
}

static uint32_t crc32_update(uint32_t crc, const void *data, size_t n) {
    const unsigned char *p = data;
    crc ^= 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++)
        crc = crc_table[(crc ^ p[i]) & 0xFFu] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

static uint64_t xorshift64(uint64_t *s) {
    uint64_t x = *s;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    *s = x;
    return x;
}

static uint32_t cpu_work(uint64_t *rng, const char *payload) {
    unsigned char buf[256];
    for (size_t i = 0; i < sizeof buf; i++)
        buf[i] = (unsigned char)(xorshift64(rng) & 0xFFu);
    return crc32_update(0, buf, sizeof buf) ^ crc32_update(0, payload, strlen(payload));
}

static double elapsed_sec(const struct timespec *t0) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)(now.tv_sec - t0->tv_sec) +
           (double)(now.tv_nsec - t0->tv_nsec) / 1e9;
}

/* ---------- Network helpers ---------- */

static int resolve_host(const char *host) {
    struct addrinfo hints, *res = NULL;
    int rc;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    rc = getaddrinfo(host, NULL, &hints, &res);
    if (res)
        freeaddrinfo(res);
    return rc == 0;
}

/* Non-blocking connect bounded by timeout_sec; returns connected fd or -1. */
static int connect_with_timeout(const char *host, const char *port, int timeout_sec) {
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        int s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        int flags, rc;
        if (s < 0)
            continue;

        flags = fcntl(s, F_GETFL, 0);
        fcntl(s, F_SETFL, flags | O_NONBLOCK);

        rc = connect(s, ai->ai_addr, ai->ai_addrlen);
        if (rc < 0 && errno == EINPROGRESS) {
            fd_set wfds;
            struct timeval tv;
            tv.tv_sec = timeout_sec;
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
            struct timeval io;
            fcntl(s, F_SETFL, flags);  /* back to blocking, with I/O timeouts */
            io.tv_sec = IO_TIMEOUT;
            io.tv_usec = 0;
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
            setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
            fd = s;
            break;
        }
        close(s);
    }

    freeaddrinfo(res);
    return fd;
}

static void tcp_attempt(const char *host, const char *port) {
    int s = connect_with_timeout(host, port, CONNECT_TIMEOUT);
    if (s >= 0)
        close(s);
}

/* Returns HTTP status code, or -1 on any failure. */
static int http_get(const char *host, const char *path) {
    char req[256], buf[READ_BUF];
    int code = -1;
    int n, s;

    s = connect_with_timeout(host, "80", CONNECT_TIMEOUT);
    if (s < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n > 0 && (size_t)n < sizeof req && send(s, req, (size_t)n, 0) == (ssize_t)n) {
        ssize_t r = recv(s, buf, sizeof buf - 1, 0);
        if (r > 0) {
            int c = 0;
            buf[r] = '\0';
            if (sscanf(buf, "HTTP/%*d.%*d %d", &c) == 1)
                code = c;
        }
    }
    close(s);
    return code;
}

static void send_udp(const char *ip, uint16_t port, const void *data, size_t len) {
    struct sockaddr_in sa;
    struct timeval tv;
    int s;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0)
        return;

    tv.tv_sec = IO_TIMEOUT;
    tv.tv_usec = 0;
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    (void)sendto(s, data, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(s);
}

/* ---------- Batching ---------- */

static void batch_add(const char *topic, const char *payload) {
    if (batch_len >= BATCH_MAX)
        return;
    snprintf(batch_topic[batch_len], MSG_TOPIC_MAX, "%s", topic);
    snprintf(batch_payload[batch_len], MSG_PAYLOAD_MAX, "%s", payload);
    batch_len++;
}

static void batch_flush(void) {
    static char wire[BATCH_BUF_MAX];
    size_t off = 0;
    uint32_t crc;
    FILE *f;

    if (batch_len == 0)
        return;

    for (int i = 0; i < batch_len; i++) {
        int w = snprintf(wire + off, sizeof wire - off, "%s|%s\n",
                         batch_topic[i], batch_payload[i]);
        if (w > 0 && (size_t)w < sizeof wire - off)
            off += (size_t)w;
    }

    crc = crc32_update(0, wire, off);

    f = fopen(BATCH_FILE, "w");
    if (f) {
        fwrite(wire, 1, off, f);
        fprintf(f, "#crc=%08lx\n", (unsigned long)crc);
        fclose(f);
    }

    send_udp(TELEMETRY_IP, MQTT_LIKE_PORT, wire, off);
    batch_len = 0;
}

/* ---------- Disk helpers (all paths under /tmp) ---------- */

static void append_reading(double v) {
    FILE *f = fopen(READINGS_FILE, "a");
    if (!f)
        return;
    fprintf(f, "%ld,%.3f\n", (long)time(NULL), v);
    fclose(f);
}

static void rotate_readings(void) {
    struct stat st;
    if (stat(READINGS_FILE, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        remove(READINGS_OLD);
        rename(READINGS_FILE, READINGS_OLD);
    }
}

static int summarize_readings(double *mean, double *lo, double *hi, uint32_t *crc) {
    FILE *f = fopen(READINGS_FILE, "r");
    char line[64];
    double sum = 0.0;
    uint32_t c = 0;
    int n = 0;

    if (!f)
        return 0;

    *lo = *hi = 0.0;
    while (fgets(line, sizeof line, f)) {
        long ts = 0;
        double v = 0.0;
        c = crc32_update(c, line, strlen(line));
        if (sscanf(line, "%ld,%lf", &ts, &v) == 2) {
            if (n == 0)
                *lo = *hi = v;
            if (v < *lo)
                *lo = v;
            if (v > *hi)
                *hi = v;
            sum += v;
            n++;
        }
    }
    fclose(f);

    *crc = c;
    *mean = n ? sum / n : 0.0;
    return n;
}

static uint32_t load_seq(void) {
    FILE *f = fopen(STATE_FILE, "r");
    char line[64];
    unsigned v = 0;

    if (!f)
        return 0;
    while (fgets(line, sizeof line, f))
        (void)sscanf(line, "seq=%u", &v);
    fclose(f);
    return v;
}

static void write_state(unsigned iter, uint32_t seq, double mean, uint32_t chk) {
    FILE *f = fopen(STATE_FILE, "w");
    if (!f)
        return;
    fprintf(f, "iter=%u\nseq=%u\nmean=%.3f\nchk=%08lx\n",
            iter, seq, mean, (unsigned long)chk);
    fclose(f);
}

/* ---------- Main loop ---------- */

int main(void) {
    struct timespec t0;
    uint64_t rng = DEVICE_SEED ^ 0x9E3779B97F4A7C15ULL;
    unsigned iter = 0;
    uint32_t seq = load_seq();
    uint32_t chk = 0;
    double mean = 0.0, lo = 0.0, hi = 0.0;
    uint32_t crc = 0;
    char payload[MSG_PAYLOAD_MAX];

    crc_init();
    clock_gettime(CLOCK_MONOTONIC, &t0);

    while (elapsed_sec(&t0) < RUN_SECONDS) {
        double reading, remaining;
        unsigned long long dev_id = DEVICE_SEED & 0xFFFFFFFFFFFFULL;

        iter++;
        seq++;

        /* Sensor reading to disk, rotate when large, read back and summarize */
        reading = 20.0 + (double)(xorshift64(&rng) % 1000) / 100.0;
        append_reading(reading);
        rotate_readings();
        summarize_readings(&mean, &lo, &hi, &crc);

        /* MQTT-like message, buffered and flushed in batches */
        snprintf(payload, sizeof payload,
                 "{\"dev\":\"%012llx\",\"seq\":%u,\"t\":%.2f,\"mean\":%.2f,\"min\":%.2f,\"max\":%.2f}",
                 dev_id, seq, reading, mean, lo, hi);
        batch_add("telemetry/temp", payload);
        chk = cpu_work(&rng, payload);

        if (batch_len >= BATCH_MAX || iter % 4 == 0)
            batch_flush();

        /* Internal network: UDP telemetry, TCP attempt, HTTP GET */
        send_udp(internal_ips[0], MQTT_LIKE_PORT, payload, strlen(payload));
        tcp_attempt(internal_ips[1], MQTT_LIKE_PORT_STR);
        (void)http_get(internal_ips[2], "/");

        /* External hosts: DNS lookup then HTTP GET, every third iteration */
        if (iter % 3 == 1) {
            for (int i = 0; i < N_EXTERNAL; i++) {
                if (resolve_host(external_hosts[i]))
                    (void)http_get(external_hosts[i], "/");
            }
        }

        write_state(iter, seq, mean, chk);

        /* Sleep between iterations, never past the run budget */
        remaining = RUN_SECONDS - elapsed_sec(&t0);
        if (remaining > 0) {
            unsigned nap = remaining < LOOP_SLEEP_SEC ? (unsigned)remaining + 1
                                                      : LOOP_SLEEP_SEC;
            sleep(nap);
        }
    }

    batch_flush();
    write_state(iter, seq, mean, chk);
    return 0;
}
