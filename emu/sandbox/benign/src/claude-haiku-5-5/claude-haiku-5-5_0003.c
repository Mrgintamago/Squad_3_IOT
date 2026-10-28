/*
 * iot_telemetry.c - benign IoT telemetry agent for OpenWrt (musl libc).
 *
 * Buffers MQTT-style messages and flushes them to a batch log in batches,
 * sends UDP telemetry and HTTP/TCP probes, keeps a readings CSV and a small
 * state file under /tmp, and performs some CPU work (checksums, statistics).
 * Runs for RUN_SECONDS and exits with status 0.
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
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    5
#define NET_TIMEOUT_SEC   2
#define MSG_BATCH_MAX     8
#define MSG_TOPIC_MAX     64
#define MSG_PAYLOAD_MAX   128
#define ROTATE_LIMIT      4096
#define DEVICE_SEED       0x3ee30a5eb50bULL

#define BATCH_FILE        "/tmp/iot_batch.log"
#define READINGS_FILE     "/tmp/iot_readings.csv"
#define READINGS_BACKUP   "/tmp/iot_readings.csv.1"
#define STATE_FILE        "/tmp/iot_state.cfg"

#define UDP_TELEMETRY_IP   "172.50.0.1"
#define UDP_TELEMETRY_PORT 5683
#define TCP_PROBE_IP       "172.50.0.2"
#define TCP_PROBE_PORT     1883
#define HTTP_LOCAL_IP      "192.168.1.1"

static const char *ext_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define EXT_HOST_COUNT (sizeof(ext_hosts) / sizeof(ext_hosts[0]))

typedef struct {
    char topic[MSG_TOPIC_MAX];
    char payload[MSG_PAYLOAD_MAX];
} mqtt_msg;

typedef struct {
    long n;
    double mean;
    double m2;
} stats_t;

static mqtt_msg batch[MSG_BATCH_MAX];
static int batch_len = 0;
static int batch_limit = 4;

/* ---------- CPU helpers ---------- */

static uint32_t crc32_update(uint32_t crc, const void *data, size_t len)
{
    const unsigned char *p = data;
    crc = ~crc;
    for (size_t i = 0; i < len; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

static void stats_add(stats_t *s, double x)
{
    double delta;
    s->n++;
    delta = x - s->mean;
    s->mean += delta / (double)s->n;
    s->m2 += delta * (x - s->mean);
}

static double stats_variance(const stats_t *s)
{
    return s->n > 1 ? s->m2 / (double)(s->n - 1) : 0.0;
}

static uint32_t cpu_work(void)
{
    unsigned char buf[1024];
    unsigned long total = 0;
    uint32_t crc;

    for (size_t i = 0; i < sizeof buf; i++) {
        buf[i] = (unsigned char)(rand() & 0xFF);
    }
    crc = crc32_update(0, buf, sizeof buf);

    /* Simple block-wise summation, as in a sensor-frame parser. */
    for (size_t i = 0; i < sizeof buf; i += 16) {
        for (size_t j = 0; j < 16; j++) {
            total += buf[i + j];
        }
    }
    return crc ^ (uint32_t)(total / 64);
}

/* ---------- Network helpers ---------- */

static int wait_fd(int fd, int for_write)
{
    fd_set set;
    struct timeval tv;
    int r;

    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    FD_ZERO(&set);
    FD_SET(fd, &set);
    if (for_write) {
        r = select(fd + 1, NULL, &set, NULL, &tv);
    } else {
        r = select(fd + 1, &set, NULL, NULL, &tv);
    }
    return r > 0 ? 0 : -1;
}

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;
    int err = 0;
    socklen_t err_len = sizeof err;

    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        return -1;
    }
    rc = connect(fd, sa, len);
    if (rc < 0) {
        if (errno != EINPROGRESS) {
            return -1;
        }
        if (wait_fd(fd, 1) < 0) {
            return -1;
        }
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &err_len) < 0 || err != 0) {
            return -1;
        }
    }
    return 0;
}

static int make_addr(const char *ip, unsigned short port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static int resolve_ipv4(const char *name, struct sockaddr_in *out)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    int rc;

    /* Bounded by the resolver's own timeout settings (resolv.conf). */
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    rc = getaddrinfo(name, "80", &hints, &res);
    if (rc != 0 || res == NULL) {
        return -1;
    }
    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

static void udp_telemetry(const char *ip, unsigned short port, const char *msg)
{
    struct sockaddr_in sa;
    int fd;

    if (make_addr(ip, port, &sa) < 0) {
        return;
    }
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return;
    }
    sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static int tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    int fd;
    int rc;

    if (make_addr(ip, port, &sa) < 0) {
        return -1;
    }
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    rc = connect_timeout(fd, (const struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return rc;
}

/* Sends a minimal HTTP/1.1 GET and reads back up to 4 KiB. Returns bytes read or -1. */
static int http_get(const struct sockaddr_in *sa, const char *host, const char *path)
{
    char req[256];
    char buf[512];
    size_t total = 0;
    size_t sent = 0;
    int n;
    int fd;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n < 0 || (size_t)n >= sizeof req) {
        return -1;
    }

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    if (connect_timeout(fd, (const struct sockaddr *)sa, sizeof *sa) < 0) {
        goto fail;
    }

    while (sent < (size_t)n) {
        ssize_t w;
        if (wait_fd(fd, 1) < 0) {
            goto fail;
        }
        w = send(fd, req + sent, (size_t)n - sent, 0);
        if (w < 0) {
            goto fail;
        }
        sent += (size_t)w;
    }

    while (total < 4096) {
        ssize_t r;
        if (wait_fd(fd, 0) < 0) {
            break;
        }
        r = recv(fd, buf, sizeof buf, 0);
        if (r <= 0) {
            break;
        }
        total += (size_t)r;
    }

    close(fd);
    return total > 0 ? (int)total : -1;

fail:
    close(fd);
    return -1;
}

/* ---------- MQTT-style batching ---------- */

static void flush_batch(void)
{
    FILE *f;
    uint32_t crc = 0;
    int i;

    if (batch_len == 0) {
        return;
    }
    f = fopen(BATCH_FILE, "a");
    if (f == NULL) {
        batch_len = 0;
        return;
    }
    for (i = 0; i < batch_len; i++) {
        char line[MSG_TOPIC_MAX + MSG_PAYLOAD_MAX + 4];
        snprintf(line, sizeof line, "%s|%s\n", batch[i].topic, batch[i].payload);
        crc = crc32_update(crc, line, strlen(line));
        fputs(line, f);
    }
    fprintf(f, "#batch count=%d crc=%08x\n", batch_len, (unsigned int)crc);
    fclose(f);
    batch_len = 0;
}

static void enqueue_msg(const char *topic, const char *payload)
{
    if (batch_len >= batch_limit) {
        flush_batch();
    }
    snprintf(batch[batch_len].topic, MSG_TOPIC_MAX, "%s", topic);
    snprintf(batch[batch_len].payload, MSG_PAYLOAD_MAX, "%s", payload);
    batch_len++;
}

/* ---------- Disk helpers (all paths under /tmp) ---------- */

static void append_reading(long cycle, double value)
{
    FILE *f = fopen(READINGS_FILE, "a");
    if (f == NULL) {
        return;
    }
    fprintf(f, "%ld,%.3f\n", cycle, value);
    fclose(f);
}

static long read_back_readings(stats_t *st, uint32_t *crc_out)
{
    FILE *f = fopen(READINGS_FILE, "r");
    char line[64];
    long count = 0;
    uint32_t crc = 0;

    if (f == NULL) {
        *crc_out = 0;
        return 0;
    }
    while (fgets(line, sizeof line, f) != NULL) {
        long cyc;
        double val;
        crc = crc32_update(crc, line, strlen(line));
        if (sscanf(line, "%ld,%lf", &cyc, &val) == 2) {
            stats_add(st, val);
            count++;
        }
    }
    fclose(f);
    *crc_out = crc;
    return count;
}

static void rotate_if_needed(void)
{
    struct stat st;

    if (stat(READINGS_FILE, &st) != 0) {
        return;
    }
    if (st.st_size < ROTATE_LIMIT) {
        return;
    }
    rename(READINGS_FILE, READINGS_BACKUP);
}

static void write_state(long cycle, const stats_t *s)
{
    FILE *f = fopen(STATE_FILE, "w");
    if (f == NULL) {
        return;
    }
    fprintf(f, "cycle=%ld\nmean=%.3f\nvariance=%.5f\nseed=%llx\n",
            cycle, s->mean, stats_variance(s), (unsigned long long)DEVICE_SEED);
    fclose(f);
}

static long read_state_cycle(void)
{
    FILE *f = fopen(STATE_FILE, "r");
    char line[96];
    long cycle = 0;

    if (f == NULL) {
        return 0;
    }
    while (fgets(line, sizeof line, f) != NULL) {
        sscanf(line, "cycle=%ld", &cycle);
    }
    fclose(f);
    return cycle;
}

/* ---------- Main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    long cycle;
    stats_t stats = { 0, 0.0, 0.0 };

    srand((unsigned int)(DEVICE_SEED ^ (DEVICE_SEED >> 32)));
    batch_limit = 4 + (int)(DEVICE_SEED % 5);
    cycle = read_state_cycle();

    for (;;) {
        char payload[MSG_PAYLOAD_MAX];
        double value;
        double remaining;
        unsigned int nap;

        if (difftime(time(NULL), start) >= RUN_SECONDS) {
            break;
        }
        cycle++;

        /* Simulated temperature sensor reading, 21.5 +/- 2.0. */
        value = 21.5 + ((rand() % 2000) - 1000) / 500.0;
        stats_add(&stats, value);
        append_reading(cycle, value);

        snprintf(payload, sizeof payload, "%.3f", value);
        enqueue_msg("sensor/temperature", payload);

        if (cycle % 2 == 0) {
            snprintf(payload, sizeof payload, "%08x", (unsigned int)cpu_work());
            enqueue_msg("sensor/checksum", payload);
        }

        if (cycle % 3 == 0) {
            char msg[MSG_PAYLOAD_MAX];
            snprintf(msg, sizeof msg, "{\"seed\":\"%llx\",\"t\":%ld,\"v\":%.3f}",
                     (unsigned long long)DEVICE_SEED, cycle, value);
            udp_telemetry(UDP_TELEMETRY_IP, UDP_TELEMETRY_PORT, msg);
        }

        if (cycle % 4 == 0) {
            if (tcp_probe(TCP_PROBE_IP, TCP_PROBE_PORT) == 0) {
                enqueue_msg("net/broker", "probe-ok");
            } else {
                enqueue_msg("net/broker", "probe-failed");
            }
        }

        if (cycle % 5 == 0) {
            struct sockaddr_in sa;
            if (make_addr(HTTP_LOCAL_IP, 80, &sa) == 0) {
                http_get(&sa, HTTP_LOCAL_IP, "/api/status");
            }

            {
                stats_t rb = { 0, 0.0, 0.0 };
                uint32_t crc = 0;
                long n = read_back_readings(&rb, &crc);
                snprintf(payload, sizeof payload, "%ld:%08x", n, (unsigned int)crc);
                enqueue_msg("store/readback", payload);
            }
        }

        if (cycle % 6 == 0) {
            size_t i;
            for (i = 0; i < EXT_HOST_COUNT; i++) {
                struct sockaddr_in sa;
                if (resolve_ipv4(ext_hosts[i], &sa) == 0) {
                    http_get(&sa, ext_hosts[i], "/");
                }
            }
        }

        rotate_if_needed();
        if (cycle % 10 == 0) {
            remove(READINGS_BACKUP);
        }
        write_state(cycle, &stats);

        remaining = RUN_SECONDS - difftime(time(NULL), start);
        if (remaining <= 0) {
            break;
        }
        nap = LOOP_SLEEP_SEC;
        if (remaining < (double)nap) {
            nap = (unsigned int)remaining;
        }
        if (nap == 0) {
            nap = 1;
        }
        sleep(nap);
    }

    flush_batch();
    write_state(cycle, &stats);
    return 0;
}
