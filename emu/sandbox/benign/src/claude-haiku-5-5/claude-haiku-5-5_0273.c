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
#define LOOP_SLEEP_SEC    2
#define NET_TIMEOUT_SEC   2
#define BATCH_SIZE        8
#define QUEUE_CAP         32
#define ROTATE_BYTES      4096
#define TELEMETRY_PORT    8883
#define MQTT_PORT         1883
#define DATA_DIR          "/tmp/iot_telemetry"
#define LOG_PATH          "/tmp/iot_telemetry/readings.log"
#define LOG_ROTATED       "/tmp/iot_telemetry/readings.log.1"
#define STATE_PATH        "/tmp/iot_telemetry/state.dat"
#define SCRATCH_PATH      "/tmp/iot_telemetry/scratch.tmp"
#define DEVICE_SEED       "298fb4f1e77b"

static const char *INTERNAL_HOSTS[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
#define N_INTERNAL (sizeof(INTERNAL_HOSTS) / sizeof(INTERNAL_HOSTS[0]))

static const char *EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_EXTERNAL (sizeof(EXTERNAL_HOSTS) / sizeof(EXTERNAL_HOSTS[0]))

typedef struct {
    char topic[48];
    char payload[128];
} Message;

typedef struct {
    Message items[QUEUE_CAP];
    size_t count;
} MsgQueue;

typedef struct {
    double n;
    double mean;
    double m2;
    double min;
    double max;
} Stats;

typedef struct {
    unsigned long iter;
    unsigned long batches;
    unsigned int crc;
} State;

static uint64_t rng_state;

/* ---------- small utilities ---------- */

static uint64_t hash_seed(const char *s)
{
    uint64_t h = 1469598103934665603ULL;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 1099511628211ULL;
    }
    return h;
}

static uint64_t rng_next(void)
{
    rng_state ^= rng_state >> 12;
    rng_state ^= rng_state << 25;
    rng_state ^= rng_state >> 27;
    return rng_state * 2685821657736338717ULL;
}

static double read_sensor(void)
{
    return 20.0 + (double)(rng_next() % 10000) / 1000.0;
}

static void stats_add(Stats *s, double x)
{
    double delta;

    s->n += 1.0;
    if (s->n == 1.0) {
        s->min = x;
        s->max = x;
    }
    if (x < s->min) s->min = x;
    if (x > s->max) s->max = x;

    delta = x - s->mean;
    s->mean += delta / s->n;
    s->m2 += delta * (x - s->mean);
}

static double stats_variance(const Stats *s)
{
    return s->n > 1.0 ? s->m2 / (s->n - 1.0) : 0.0;
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

/* ---------- MQTT-like message queue ---------- */

static int queue_push(MsgQueue *q, const char *topic, const char *payload)
{
    if (q->count >= QUEUE_CAP)
        return -1;
    snprintf(q->items[q->count].topic, sizeof q->items[0].topic, "%s", topic);
    snprintf(q->items[q->count].payload, sizeof q->items[0].payload, "%s", payload);
    q->count++;
    return 0;
}

/* Frame layout: [0x30][remaining length][topic len hi][topic len lo][topic][payload] */
static size_t encode_frame(const Message *m, unsigned char *out, size_t cap)
{
    size_t tl = strlen(m->topic);
    size_t pl = strlen(m->payload);
    size_t rem = 2 + tl + pl;

    if (rem > 127 || 2 + rem > cap)
        return 0;

    out[0] = 0x30;
    out[1] = (unsigned char)rem;
    out[2] = (unsigned char)(tl >> 8);
    out[3] = (unsigned char)(tl & 0xFF);
    memcpy(out + 4, m->topic, tl);
    memcpy(out + 4 + tl, m->payload, pl);
    return 2 + rem;
}

/* ---------- filesystem (only under DATA_DIR) ---------- */

static void ensure_dir(void)
{
    mkdir(DATA_DIR, 0755); /* EEXIST is fine */
}

static void append_readings(const MsgQueue *q)
{
    size_t i;
    FILE *f = fopen(LOG_PATH, "a");

    if (!f)
        return;
    for (i = 0; i < q->count; i++)
        fprintf(f, "%s %s\n", q->items[i].topic, q->items[i].payload);
    fclose(f);
}

static void rotate_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > ROTATE_BYTES) {
        remove(LOG_ROTATED);
        rename(LOG_PATH, LOG_ROTATED);
    }
}

static size_t read_log_tail(unsigned char *buf, size_t cap)
{
    long sz, off;
    size_t n;
    FILE *f = fopen(LOG_PATH, "rb");

    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    off = sz > (long)cap ? sz - (long)cap : 0;
    fseek(f, off, SEEK_SET);
    n = fread(buf, 1, cap, f);
    fclose(f);
    return n;
}

static void scratch_roundtrip(void)
{
    FILE *f;
    char line[64];
    double sum = 0.0;
    int i;

    f = fopen(SCRATCH_PATH, "w");
    if (!f)
        return;
    for (i = 0; i < 4; i++)
        fprintf(f, "%.3f\n", read_sensor());
    fclose(f);

    f = fopen(SCRATCH_PATH, "r");
    if (f) {
        while (fgets(line, sizeof line, f))
            sum += strtod(line, NULL);
        fclose(f);
    }
    (void)sum;
    remove(SCRATCH_PATH);
}

static void save_state(const State *s)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "iter=%lu batches=%lu crc=%08x\n", s->iter, s->batches, s->crc);
    fclose(f);
}

static void load_state(State *s)
{
    FILE *f = fopen(STATE_PATH, "r");

    if (!f)
        return;
    if (fscanf(f, "iter=%lu batches=%lu crc=%x", &s->iter, &s->batches, &s->crc) != 3) {
        s->iter = 0;
        s->batches = 0;
        s->crc = 0;
    }
    fclose(f);
}

/* ---------- networking (IPv4, short timeouts) ---------- */

static int make_sockaddr(const char *ip, uint16_t port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static void set_io_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Non-blocking connect bounded by NET_TIMEOUT_SEC; restores blocking mode on success. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;
    int rc;

    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, len);
    if (rc != 0) {
        if (errno != EINPROGRESS)
            return -1;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = NET_TIMEOUT_SEC;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0)
            return -1;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) != 0 || err != 0)
            return -1;
    }

    fcntl(fd, F_SETFL, flags);
    return 0;
}

static int udp_send(const char *ip, uint16_t port, const unsigned char *buf, size_t len)
{
    struct sockaddr_in sa;
    ssize_t n;
    int fd;

    if (make_sockaddr(ip, port, &sa) != 0)
        return -1;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;

    set_io_timeouts(fd);
    n = sendto(fd, buf, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return n == (ssize_t)len ? 0 : -1;
}

/* Connects over TCP and sends buf (may be empty, in which case it only probes). */
static int tcp_send(const char *ip, uint16_t port, const unsigned char *buf, size_t len)
{
    struct sockaddr_in sa;
    int fd, rc = -1;

    if (make_sockaddr(ip, port, &sa) != 0)
        return -1;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    set_io_timeouts(fd);
    if (connect_timeout(fd, (const struct sockaddr *)&sa, sizeof sa) == 0) {
        if (len == 0 || send(fd, buf, len, 0) == (ssize_t)len)
            rc = 0;
    }
    close(fd);
    return rc;
}

static int http_get(const struct sockaddr_in *sa, const char *host, const char *path)
{
    char req[256];
    unsigned char buf[512];
    size_t total = 0;
    ssize_t n;
    int fd, rc = -1;

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    set_io_timeouts(fd);
    if (connect_timeout(fd, (const struct sockaddr *)sa, sizeof *sa) == 0 &&
        send(fd, req, strlen(req), 0) > 0) {
        while (total < 4096 && (n = recv(fd, buf, sizeof buf, 0)) > 0)
            total += (size_t)n;
        rc = total > 0 ? 0 : -1;
    }
    close(fd);
    return rc;
}

static int fetch_external(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct sockaddr_in sa;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, NULL, &hints, &res);
    if (rc != 0 || res == NULL) {
        if (res)
            freeaddrinfo(res);
        return -1;
    }

    memcpy(&sa, res->ai_addr, sizeof sa);
    freeaddrinfo(res);

    sa.sin_port = htons(80);
    return http_get(&sa, host, "/");
}

static void network_round(unsigned long iter, size_t *idx)
{
    unsigned char dgram[64];
    struct sockaddr_in sa;
    int len;

    len = snprintf((char *)dgram, sizeof dgram, "HB seq=%lu dev=%s", iter, DEVICE_SEED);

    /* UDP telemetry to one internal host, round robin */
    udp_send(INTERNAL_HOSTS[*idx % N_INTERNAL], TELEMETRY_PORT, dgram, (size_t)len);
    (*idx)++;

    /* TCP connection attempt to the internal broker */
    tcp_send("172.50.0.1", MQTT_PORT, NULL, 0);

    /* Simple HTTP request to the gateway */
    if (make_sockaddr("192.168.1.1", 80, &sa) == 0)
        http_get(&sa, "192.168.1.1", "/status");

    /* DNS lookup then HTTP GET for an external host, round robin */
    fetch_external(EXTERNAL_HOSTS[iter % N_EXTERNAL]);
}

/* ---------- batching ---------- */

static void flush_batch(MsgQueue *q, State *s)
{
    unsigned char frames[QUEUE_CAP * 140];
    size_t total = 0, n, i;

    for (i = 0; i < q->count; i++) {
        n = encode_frame(&q->items[i], frames + total, sizeof frames - total);
        total += n;
    }
    if (total == 0) {
        q->count = 0;
        return;
    }

    append_readings(q);
    s->crc = crc32_buf(frames, total);
    s->batches++;

    udp_send(INTERNAL_HOSTS[0], TELEMETRY_PORT, frames, total);
    udp_send(INTERNAL_HOSTS[1], TELEMETRY_PORT, frames, total);
    tcp_send("192.168.1.1", MQTT_PORT, frames, total);

    q->count = 0;
}

/* ---------- main ---------- */

int main(void)
{
    MsgQueue q;
    Stats st;
    State state;
    unsigned char tail[2048];
    char topic[48];
    char payload[128];
    time_t start;
    unsigned long iter = 0;
    size_t net_idx = 0;
    size_t n;
    double temp;

    memset(&q, 0, sizeof q);
    memset(&st, 0, sizeof st);
    memset(&state, 0, sizeof state);

    signal(SIGPIPE, SIG_IGN);

    ensure_dir();
    rng_state = hash_seed(DEVICE_SEED);
    if (rng_state == 0)
        rng_state = 1;

    load_state(&state);
    start = time(NULL);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        temp = read_sensor();
        stats_add(&st, temp);

        snprintf(topic, sizeof topic, "devices/%s/temperature", DEVICE_SEED);
        snprintf(payload, sizeof payload, "%.2f;min=%.2f;max=%.2f;mean=%.3f;var=%.3f",
                 temp, st.min, st.max, st.mean, stats_variance(&st));
        queue_push(&q, topic, payload);

        if (q.count >= BATCH_SIZE)
            flush_batch(&q, &state);

        network_round(iter, &net_idx);

        if (iter % 5 == 0)
            rotate_if_needed();
        if (iter % 10 == 9)
            scratch_roundtrip();

        /* CPU work: checksum over the tail of the readings log */
        n = read_log_tail(tail, sizeof tail);
        state.crc = crc32_buf(tail, n);
        state.iter = iter;
        save_state(&state);

        sleep(LOOP_SLEEP_SEC);
        iter++;
    }

    if (q.count > 0)
        flush_batch(&q, &state);
    save_state(&state);

    return 0;
}
