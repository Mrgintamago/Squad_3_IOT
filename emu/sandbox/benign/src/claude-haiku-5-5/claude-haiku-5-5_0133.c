/* Telemetry batching and sensor logging task for an OpenWrt device. */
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

#define RUN_SECONDS      120
#define SLEEP_MAX        10
#define MAX_BATCH        16
#define MSG_TOPIC_LEN    32
#define MSG_PAYLOAD_LEN  128
#define NET_TIMEOUT_SEC  2
#define TELEMETRY_PORT   5683
#define MQTT_PORT        1883
#define LOG_PATH         "/tmp/iot_telemetry.log"
#define LOG_PATH_OLD     "/tmp/iot_telemetry.log.1"
#define STATE_PATH       "/tmp/iot_state.dat"
#define ROTATE_BYTES     4096
#define SAMPLES_PER_TICK 8
#define DEVICE_SEED      0xb8d42cdc940cULL

typedef struct {
    char topic[MSG_TOPIC_LEN];
    char payload[MSG_PAYLOAD_LEN];
} mqtt_msg;

typedef struct {
    double mean;
    double variance;
    double min;
    double max;
} stats_t;

static mqtt_msg batch[MAX_BATCH];
static int batch_len = 0;
static uint64_t rng_state = DEVICE_SEED;

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

/* ---------- pseudo-random sensor source (xorshift64) ---------- */

static uint64_t prng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static double prng_unit(void)
{
    return (double)(prng_next() % 1000000ULL) / 1000000.0;
}

static void sample_sensors(double *buf, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++)
        buf[i] = 18.0 + 10.0 * prng_unit();
}

/* ---------- CPU work: checksum and statistics ---------- */

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
    }
    return ~crc;
}

static void compute_stats(const double *v, size_t n, stats_t *s)
{
    double sum = 0.0, var = 0.0, d;
    size_t i;

    s->min = s->max = v[0];
    for (i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < s->min) s->min = v[i];
        if (v[i] > s->max) s->max = v[i];
    }
    s->mean = sum / (double)n;
    for (i = 0; i < n; i++) {
        d = v[i] - s->mean;
        var += d * d;
    }
    s->variance = var / (double)n;
}

/* ---------- networking helpers (short timeouts, quiet failures) ---------- */

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t salen)
{
    int flags, ret = -1, err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    if (connect(fd, sa, salen) == 0) {
        ret = 0;
    } else if (errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = NET_TIMEOUT_SEC;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0 &&
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) == 0 &&
            err == 0)
            ret = 0;
    }

    fcntl(fd, F_SETFL, flags);
    return ret;
}

static void udp_send(const char *ip, unsigned short port, const char *data, size_t len)
{
    struct sockaddr_in sa;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, data, len, 0, (struct sockaddr *)&sa, sizeof sa);

    close(fd);
}

static int tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    int fd, ret;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    ret = connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return ret;
}

static int http_get(const char *host, const char *path, char *resp, size_t resp_len)
{
    struct addrinfo hints, *res = NULL, *ai;
    struct timeval tv;
    char req[512];
    size_t total = 0;
    ssize_t n;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return -1;

    for (ai = res; ai != NULL && fd < 0; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        if (connect_timeout(fd, ai->ai_addr, ai->ai_addrlen) < 0) {
            close(fd);
            fd = -1;
        }
    }
    freeaddrinfo(res);
    if (fd < 0)
        return -1;

    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
             "Connection: close\r\n\r\n", path, host);

    if (send(fd, req, strlen(req), 0) > 0 && resp != NULL && resp_len > 1) {
        while (total + 1 < resp_len) {
            n = recv(fd, resp + total, resp_len - total - 1, 0);
            if (n <= 0)
                break;
            total += (size_t)n;
        }
        resp[total] = '\0';
    }

    close(fd);
    return (int)total;
}

/* ---------- local log handling under /tmp ---------- */

static void rotate_log_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) != 0 || st.st_size < ROTATE_BYTES)
        return;

    unlink(LOG_PATH_OLD);
    rename(LOG_PATH, LOG_PATH_OLD);
}

static long count_log_lines(void)
{
    FILE *fp;
    char line[256];
    long n = 0;

    fp = fopen(LOG_PATH, "r");
    if (fp == NULL)
        return 0;
    while (fgets(line, sizeof line, fp) != NULL)
        n++;
    fclose(fp);
    return n;
}

static void flush_batch(void)
{
    static char wire[MAX_BATCH * (MSG_TOPIC_LEN + MSG_PAYLOAD_LEN + 2)];
    size_t off = 0, i;
    int w;
    FILE *fp;

    if (batch_len == 0)
        return;

    for (i = 0; i < (size_t)batch_len; i++) {
        w = snprintf(wire + off, sizeof wire - off, "%s|%s\n",
                     batch[i].topic, batch[i].payload);
        if (w < 0 || (size_t)w >= sizeof wire - off)
            break;
        off += (size_t)w;
    }

    fp = fopen(LOG_PATH, "a");
    if (fp != NULL) {
        fwrite(wire, 1, off, fp);
        fclose(fp);
    }

    for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++)
        udp_send(internal_hosts[i], TELEMETRY_PORT, wire, off);

    rotate_log_if_needed();
    batch_len = 0;
}

static void queue_msg(const char *topic, const char *payload)
{
    if (batch_len >= MAX_BATCH)
        flush_batch();

    snprintf(batch[batch_len].topic, MSG_TOPIC_LEN, "%s", topic);
    snprintf(batch[batch_len].payload, MSG_PAYLOAD_LEN, "%s", payload);
    batch_len++;
}

static unsigned long load_state(void)
{
    FILE *fp;
    unsigned long it = 0;

    fp = fopen(STATE_PATH, "r");
    if (fp == NULL)
        return 0;
    if (fscanf(fp, "iter=%lu", &it) != 1)
        it = 0;
    fclose(fp);
    return it;
}

static void save_state(unsigned long iter, uint32_t crc, long lines)
{
    FILE *fp = fopen(STATE_PATH, "w");

    if (fp == NULL)
        return;
    fprintf(fp, "iter=%lu\ncrc=%08lx\nlines=%ld\nseed=%012llx\n",
            iter, (unsigned long)crc, lines, (unsigned long long)DEVICE_SEED);
    fclose(fp);
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    unsigned long iter = load_state();
    char resp[512];
    char payload[MSG_PAYLOAD_LEN];
    double samples[SAMPLES_PER_TICK];
    stats_t st;
    uint32_t crc = 0;
    size_t i;
    int rc;
    long elapsed;
    unsigned int nap;

    for (;;) {
        iter++;

        /* Sensor readings and statistics */
        sample_sensors(samples, SAMPLES_PER_TICK);
        compute_stats(samples, SAMPLES_PER_TICK, &st);
        snprintf(payload, sizeof payload,
                 "mean=%.2f var=%.2f min=%.2f max=%.2f",
                 st.mean, st.variance, st.min, st.max);
        queue_msg("sensor/temp", payload);

        /* Checksum of the status record */
        crc = crc32_buf((const unsigned char *)payload, strlen(payload));
        snprintf(payload, sizeof payload, "iter=%lu crc=%08lx",
                 iter, (unsigned long)crc);
        queue_msg("device/status", payload);

        /* Internal network: TCP connection attempt to each host */
        for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
            rc = tcp_probe(internal_hosts[i], MQTT_PORT);
            snprintf(payload, sizeof payload, "host=%s port=%d rc=%d",
                     internal_hosts[i], MQTT_PORT, rc);
            queue_msg("net/internal/tcp", payload);
        }

        /* Internal network: simple HTTP request */
        rc = http_get("192.168.1.1", "/", resp, sizeof resp);
        snprintf(payload, sizeof payload, "host=192.168.1.1 bytes=%d", rc);
        queue_msg("net/internal/http", payload);

        /* External: DNS lookup followed by HTTP GET on port 80 */
        for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
            rc = http_get(external_hosts[i], "/", resp, sizeof resp);
            snprintf(payload, sizeof payload, "host=%s bytes=%d",
                     external_hosts[i], rc);
            queue_msg("net/external/http", payload);
        }

        if (batch_len >= MAX_BATCH || iter % 3 == 0)
            flush_batch();

        save_state(iter, crc, count_log_lines());

        elapsed = (long)(time(NULL) - start);
        if (elapsed >= RUN_SECONDS)
            break;

        nap = (unsigned int)(RUN_SECONDS - elapsed);
        if (nap > SLEEP_MAX)
            nap = SLEEP_MAX;
        sleep(nap);
    }

    flush_batch();
    save_state(iter, crc, count_log_lines());
    return 0;
}
