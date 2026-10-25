/* iot_telemetry.c - batched telemetry agent for an OpenWrt sensor node */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stdint.h>
#include <stddef.h>
#include <math.h>
#include <time.h>
#include <signal.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS        120
#define ITER_SLEEP_SEC     3
#define CONNECT_TIMEOUT_MS 800
#define IO_TIMEOUT_SEC     1
#define BATCH_MAX          16
#define MSG_TOPIC_MAX      32
#define MSG_PAYLOAD_MAX    128
#define SAMPLES_PER_ITER   8
#define LOG_ROTATE_BYTES   4096
#define WIRE_BUF_MAX       2048

#define LOG_PATH       "/tmp/iot_telemetry.log"
#define READINGS_PATH  "/tmp/iot_readings.dat"
#define STATE_PATH     "/tmp/iot_state.cfg"

#define UDP_PORT_STR   "8125"
#define MQTT_PORT_STR  "1883"

static const char *INTERNAL_HOSTS[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };

#define NUM_INTERNAL (sizeof(INTERNAL_HOSTS) / sizeof(INTERNAL_HOSTS[0]))
#define NUM_EXTERNAL (sizeof(EXTERNAL_HOSTS) / sizeof(EXTERNAL_HOSTS[0]))

typedef struct {
    char topic[MSG_TOPIC_MAX];
    char payload[MSG_PAYLOAD_MAX];
} Message;

typedef struct {
    Message items[BATCH_MAX];
    int count;
} Batch;

typedef struct {
    unsigned long iterations;
    unsigned long batches_sent;
    uint32_t last_crc;
} AgentState;

static uint64_t rng_state = 0x552c808b5e21ULL;

static uint32_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (k = 0; k < 8; k++) {
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
        }
    }
    return ~crc;
}

static void set_io_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Non-blocking connect with a bounded wait. Returns 0 on success, -1 on failure. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t salen, int timeout_ms)
{
    int flags, rc, err;
    socklen_t errlen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
        return -1;
    }
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        return -1;
    }

    rc = connect(fd, sa, salen);
    if (rc < 0 && errno != EINPROGRESS) {
        fcntl(fd, F_SETFL, flags);
        return -1;
    }

    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }

        err = 0;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &errlen);
        if (err != 0) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return 0;
}

/* Resolve host (name or dotted IPv4) and open a socket. Returns fd or -1. */
static int open_conn(const char *host, const char *port, int socktype)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = socktype;

    if (getaddrinfo(host, port, &hints, &res) != 0) {
        return -1;
    }

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) {
            continue;
        }
        set_io_timeouts(fd);

        if (socktype == SOCK_DGRAM) {
            if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) {
                break;
            }
        } else {
            if (connect_timeout(fd, ai->ai_addr, ai->ai_addrlen, CONNECT_TIMEOUT_MS) == 0) {
                break;
            }
        }

        close(fd);
        fd = -1;
    }

    freeaddrinfo(res);
    return fd;
}

static void send_udp_telemetry(const char *host, const char *data, size_t len)
{
    int fd = open_conn(host, UDP_PORT_STR, SOCK_DGRAM);

    if (fd < 0) {
        return;
    }
    send(fd, data, len, 0);
    close(fd);
}

static int tcp_publish(const char *host, const char *port, const char *data, size_t len)
{
    int fd = open_conn(host, port, SOCK_STREAM);
    ssize_t n;

    if (fd < 0) {
        return -1;
    }
    n = send(fd, data, len, 0);
    close(fd);
    return (n < 0) ? -1 : 0;
}

/* Simple HTTP/1.0 GET. Returns the HTTP status code, or -1 on failure. */
static int http_get(const char *host, const char *path)
{
    char req[256];
    char resp[64];
    int rl, fd, status = -1;
    ssize_t n;

    fd = open_conn(host, "80", SOCK_STREAM);
    if (fd < 0) {
        return -1;
    }

    rl = snprintf(req, sizeof req,
                  "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.2\r\nConnection: close\r\n\r\n",
                  path, host);
    if (rl < 0 || (size_t)rl >= sizeof req) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)rl, 0) != rl) {
        close(fd);
        return -1;
    }

    n = recv(fd, resp, sizeof resp - 1, 0);
    close(fd);

    if (n < 12) {
        return -1;
    }
    resp[n] = '\0';

    if (sscanf(resp, "HTTP/%*d.%*d %d", &status) != 1) {
        return -1;
    }
    return status;
}

static void batch_add(Batch *b, const char *topic, const char *payload)
{
    Message *m;

    if (b->count >= BATCH_MAX) {
        return;
    }
    m = &b->items[b->count];
    snprintf(m->topic, sizeof m->topic, "%s", topic);
    snprintf(m->payload, sizeof m->payload, "%s", payload);
    b->count++;
}

/* Serialize as "topic|payload\n" lines. Returns the number of bytes written. */
static size_t batch_serialize(const Batch *b, char *out, size_t cap)
{
    size_t len = 0;
    int i, n;

    for (i = 0; i < b->count; i++) {
        n = snprintf(out + len, cap - len, "%s|%s\n", b->items[i].topic, b->items[i].payload);
        if (n < 0 || (size_t)n >= cap - len) {
            break;
        }
        len += (size_t)n;
    }
    return len;
}

/* Generate synthetic sensor samples and append them to the readings file. */
static int sample_and_store(Batch *batch, time_t now)
{
    FILE *fp;
    int i, written = 0;
    double temp, hum;

    fp = fopen(READINGS_PATH, "a");
    if (fp == NULL) {
        return 0;
    }

    for (i = 0; i < SAMPLES_PER_ITER; i++) {
        char payload[MSG_PAYLOAD_MAX];

        temp = 18.0 + (double)(rng_next() % 1500) / 100.0;
        hum = 30.0 + (double)(rng_next() % 4000) / 100.0;

        fprintf(fp, "%ld,%.2f,%.2f\n", (long)now, temp, hum);
        written++;

        snprintf(payload, sizeof payload, "{\"ts\":%ld,\"temp\":%.2f,\"hum\":%.2f}",
                 (long)now, temp, hum);
        batch_add(batch, "sensors/env", payload);
    }

    fclose(fp);
    return written;
}

/* Read the readings file back and compute simple statistics. */
static void read_back_stats(void)
{
    FILE *fp;
    char line[128];
    long ts;
    double temp, hum;
    double sum = 0.0, sumsq = 0.0, tmin = 1e9, tmax = -1e9;
    double hsum = 0.0;
    unsigned long count = 0;
    double mean, var;

    fp = fopen(READINGS_PATH, "r");
    if (fp == NULL) {
        return;
    }

    while (fgets(line, sizeof line, fp) != NULL) {
        if (sscanf(line, "%ld,%lf,%lf", &ts, &temp, &hum) != 3) {
            continue;
        }
        sum += temp;
        sumsq += temp * temp;
        hsum += hum;
        if (temp < tmin) tmin = temp;
        if (temp > tmax) tmax = temp;
        count++;
    }
    fclose(fp);

    if (count == 0) {
        return;
    }

    mean = sum / (double)count;
    var = sumsq / (double)count - mean * mean;
    if (var < 0.0) {
        var = 0.0;
    }

    (void)hsum;
    (void)sqrt(var); /* stddev available for diagnostics; kept as light CPU work */
}

static void append_log(unsigned long iter, time_t now, uint32_t crc, size_t wire_len)
{
    struct stat st;
    FILE *fp;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        rename(LOG_PATH, LOG_PATH ".1");
    }

    fp = fopen(LOG_PATH, "a");
    if (fp == NULL) {
        return;
    }
    fprintf(fp, "iter=%lu ts=%ld batch_crc=%08lx bytes=%lu\n",
            iter, (long)now, (unsigned long)crc, (unsigned long)wire_len);
    fclose(fp);
}

static void load_state(AgentState *st)
{
    FILE *fp;
    unsigned long it = 0, bs = 0, crc = 0;

    st->iterations = 0;
    st->batches_sent = 0;
    st->last_crc = 0;

    fp = fopen(STATE_PATH, "r");
    if (fp == NULL) {
        return;
    }
    if (fscanf(fp, "%lu %lu %lx", &it, &bs, &crc) == 3) {
        st->iterations = it;
        st->batches_sent = bs;
        st->last_crc = (uint32_t)crc;
    }
    fclose(fp);
}

static void save_state(const AgentState *st)
{
    FILE *fp = fopen(STATE_PATH, "w");

    if (fp == NULL) {
        return;
    }
    fprintf(fp, "%lu %lu %08lx\n",
            st->iterations, st->batches_sent, (unsigned long)st->last_crc);
    fclose(fp);
}

static void flush_batch(Batch *batch, AgentState *st)
{
    static char wire[WIRE_BUF_MAX];
    size_t len, i;
    uint32_t crc;

    if (batch->count == 0) {
        return;
    }

    len = batch_serialize(batch, wire, sizeof wire);
    crc = crc32_buf((const unsigned char *)wire, len);

    for (i = 0; i < NUM_INTERNAL; i++) {
        send_udp_telemetry(INTERNAL_HOSTS[i], wire, len);
    }

    tcp_publish("172.50.0.2", MQTT_PORT_STR, wire, len);
    http_get("192.168.1.1", "/");

    st->batches_sent++;
    st->last_crc = crc;
    batch->count = 0;
}

int main(void)
{
    time_t start, now;
    unsigned long iter = 0;
    AgentState state;
    static Batch pending;
    size_t i;

    signal(SIGPIPE, SIG_IGN);

    load_state(&state);
    start = time(NULL);
    pending.count = 0;

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        size_t wire_len = 0;
        uint32_t crc = 0;

        iter++;
        now = time(NULL);

        sample_and_store(&pending, now);
        read_back_stats();

        if (iter % 2 == 0) {
            for (i = 0; i < NUM_EXTERNAL; i++) {
                http_get(EXTERNAL_HOSTS[i], "/");
            }
        }

        if (pending.count >= BATCH_MAX || iter % 4 == 0) {
            char tmp[WIRE_BUF_MAX];

            wire_len = batch_serialize(&pending, tmp, sizeof tmp);
            crc = crc32_buf((const unsigned char *)tmp, wire_len);
            flush_batch(&pending, &state);
        }

        if (iter % 5 == 0) {
            remove(READINGS_PATH);
        }

        append_log(iter, now, crc, wire_len);

        state.iterations = iter;
        save_state(&state);

        sleep(ITER_SLEEP_SEC);
    }

    flush_batch(&pending, &state);
    save_state(&state);

    return 0;
}
