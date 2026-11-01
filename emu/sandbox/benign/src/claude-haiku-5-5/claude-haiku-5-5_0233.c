/*
 * telemetry_agent.c
 *
 * Buffers MQTT-style sensor messages and sends them in batches, appends
 * readings to rotating logs under /tmp, does light CPU work (CRC32 and
 * statistics), and exchanges a little traffic with the configured internal
 * and external endpoints. Runs for about RUN_SECONDS, then exits with 0.
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS         120
#define LOOP_INTERVAL_SEC   4
#define LOG_DIR             "/tmp/telemetry"
#define READINGS_PATH       "/tmp/telemetry/readings.log"
#define NET_LOG_PATH        "/tmp/telemetry/net.log"
#define BATCH_LOG_PATH      "/tmp/telemetry/batches.log"
#define STATE_PATH          "/tmp/telemetry/state.dat"
#define STATE_TMP_PATH      "/tmp/telemetry/state.dat.tmp"
#define ROTATE_BYTES        4096L
#define BATCH_MAX           16
#define TOPIC_LEN           48
#define PAYLOAD_LEN         128
#define BATCH_TEXT_LEN      4096
#define NET_TIMEOUT_MS      800
#define RESP_LEN            512
#define RNG_SEED            0x6E08FB6Cu
#define UDP_TELEMETRY_PORT  "5140"
#define MQTT_PORT           "1883"
#define HTTP_PORT           "80"

typedef struct {
    char topic[TOPIC_LEN];
    char payload[PAYLOAD_LEN];
    long ts;
} message_t;

typedef struct {
    message_t items[BATCH_MAX];
    size_t count;
} batch_t;

typedef struct {
    unsigned long generated;
    unsigned long samples;
    unsigned long batches_sent;
    unsigned long batches_dropped;
    unsigned long net_ok;
    unsigned long net_fail;
    unsigned long rotations;
    double mean;
    double variance;
    double min;
    double max;
    uint32_t last_crc;
} stats_t;

static uint32_t rng_state = RNG_SEED;

static uint32_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}

static double rng_unit(void)
{
    return (double)(rng_next() % 10000u) / 10000.0;
}

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (k = 0; k < 8; k++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

static void tally(stats_t *st, int ok)
{
    if (ok) {
        st->net_ok++;
    } else {
        st->net_fail++;
    }
}

static void ensure_log_dir(void)
{
    (void)mkdir(LOG_DIR, 0700);
}

static void append_line(const char *path, const char *line)
{
    FILE *fp = fopen(path, "a");

    if (!fp) {
        return;
    }
    fputs(line, fp);
    fclose(fp);
}

static void rotate_if_needed(const char *path, unsigned iteration, stats_t *st)
{
    char rotated[160];
    struct stat sb;

    snprintf(rotated, sizeof rotated, "%s.1", path);
    if (stat(path, &sb) == 0 && sb.st_size > ROTATE_BYTES) {
        remove(rotated);
        if (rename(path, rotated) == 0) {
            st->rotations++;
        }
    }
    if (iteration % 10u == 0u) {
        remove(rotated);
    }
}

/* Connect with a bounded wait; returns a blocking socket with timeouts set. */
static int connect_with_timeout(const struct sockaddr *addr, socklen_t alen, int timeout_ms)
{
    struct timeval tv;
    struct pollfd pfd;
    int fd, flags, err = 0;
    socklen_t elen = sizeof err;

    fd = socket(addr->sa_family, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }

    flags = fcntl(fd, F_GETFL, 0);
    (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, addr, alen) != 0) {
        if (errno != EINPROGRESS) {
            goto fail;
        }
        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;
        if (poll(&pfd, 1, timeout_ms) <= 0) {
            goto fail;
        }
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) != 0 || err != 0) {
            goto fail;
        }
    }

    (void)fcntl(fd, F_SETFL, flags);
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;

fail:
    close(fd);
    return -1;
}

/* getaddrinfo is bounded by the resolver's own timeout settings. */
static int open_tcp(const char *host, const char *port)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0) {
        return -1;
    }
    for (ai = res; ai != NULL && fd < 0; ai = ai->ai_next) {
        fd = connect_with_timeout(ai->ai_addr, ai->ai_addrlen, NET_TIMEOUT_MS);
    }
    freeaddrinfo(res);
    return fd;
}

static int send_all(int fd, const char *buf, size_t len)
{
    size_t off = 0;

    while (off < len) {
        ssize_t n = send(fd, buf + off, len - off, 0);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return -1;
        }
        off += (size_t)n;
    }
    return 0;
}

static int udp_send(const char *host, const char *port, const char *msg)
{
    struct addrinfo hints, *res = NULL;
    int fd, ok = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;

    if (getaddrinfo(host, port, &hints, &res) != 0) {
        return -1;
    }
    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0) {
        if (sendto(fd, msg, strlen(msg), 0, res->ai_addr, res->ai_addrlen) >= 0) {
            ok = 0;
        }
        close(fd);
    }
    freeaddrinfo(res);
    return ok;
}

static int tcp_probe(const char *host, const char *port)
{
    int fd = open_tcp(host, port);

    if (fd < 0) {
        return -1;
    }
    close(fd);
    return 0;
}

static int http_get(const char *host, const char *path, char *status, size_t status_len)
{
    char req[256], resp[RESP_LEN], *eol;
    ssize_t n;
    int fd, len;

    fd = open_tcp(host, HTTP_PORT);
    if (fd < 0) {
        return -1;
    }

    len = snprintf(req, sizeof req,
                   "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: telemetry-agent/1.0\r\n"
                   "Connection: close\r\n\r\n",
                   path, host);
    if (len < 0 || (size_t)len >= sizeof req || send_all(fd, req, (size_t)len) != 0) {
        close(fd);
        return -1;
    }

    n = recv(fd, resp, sizeof resp - 1, 0);
    close(fd);
    if (n <= 0) {
        return -1;
    }
    resp[n] = '\0';

    eol = strpbrk(resp, "\r\n");
    if (eol) {
        *eol = '\0';
    }
    snprintf(status, status_len, "%s", resp);
    return 0;
}

static void generate_readings(batch_t *batch, unsigned iteration, stats_t *st)
{
    static const struct {
        const char *name;
        double lo;
        double hi;
    } defs[] = {
        { "temp", 15.0, 35.0 },
        { "humidity", 20.0, 80.0 },
        { "pressure", 990.0, 1030.0 },
        { "battery", 3.0, 4.2 }
    };
    size_t ndefs = sizeof defs / sizeof defs[0];
    size_t i, k;
    char line[128];

    for (i = 0; i < 2; i++) {
        long ts = (long)time(NULL);
        double v;

        k = rng_next() % ndefs;
        v = defs[k].lo + rng_unit() * (defs[k].hi - defs[k].lo);

        snprintf(line, sizeof line, "%ld,%s,%.3f\n", ts, defs[k].name, v);
        append_line(READINGS_PATH, line);

        if (batch->count < BATCH_MAX) {
            message_t *m = &batch->items[batch->count++];

            snprintf(m->topic, sizeof m->topic, "device/telemetry/%s", defs[k].name);
            snprintf(m->payload, sizeof m->payload, "v=%.3f;it=%u", v, iteration);
            m->ts = ts;
        }
        st->generated++;
    }
}

static void flush_batch(batch_t *batch, stats_t *st)
{
    static char text[BATCH_TEXT_LEN];
    size_t i, used = 0;
    uint32_t crc;
    int fd, sent = 0;
    char rec[96];

    if (batch->count == 0) {
        return;
    }

    for (i = 0; i < batch->count; i++) {
        int w = snprintf(text + used, sizeof text - used, "PUB %s %ld %s\n",
                         batch->items[i].topic, batch->items[i].ts,
                         batch->items[i].payload);
        if (w < 0 || (size_t)w >= sizeof text - used) {
            break;
        }
        used += (size_t)w;
    }

    crc = crc32_buf((const unsigned char *)text, used);
    st->last_crc = crc;

    fd = open_tcp("172.50.0.1", MQTT_PORT);
    if (fd >= 0) {
        if (send_all(fd, text, used) == 0) {
            sent = 1;
        }
        close(fd);
    }

    if (sent) {
        st->batches_sent++;
        st->net_ok++;
    } else {
        st->batches_dropped++;
        st->net_fail++;
    }

    /* Keep a local copy of every batch as a store-and-forward record. */
    snprintf(rec, sizeof rec, "batch crc=%08lx n=%zu sent=%d\n",
             (unsigned long)crc, batch->count, sent);
    append_line(BATCH_LOG_PATH, rec);

    batch->count = 0;
}

static void internal_traffic(unsigned iteration, stats_t *st)
{
    char msg[160], status[128];

    snprintf(msg, sizeof msg, "{\"dev\":\"node\",\"seq\":%u,\"t\":%ld}",
             iteration, (long)time(NULL));

    tally(st, udp_send("172.50.0.1", UDP_TELEMETRY_PORT, msg) == 0);
    tally(st, udp_send("172.50.0.2", UDP_TELEMETRY_PORT, msg) == 0);
    tally(st, tcp_probe("172.50.0.2", MQTT_PORT) == 0);
    tally(st, http_get("192.168.1.1", "/status", status, sizeof status) == 0);
}

static void external_traffic(stats_t *st)
{
    static const char *hosts[] = { "www.google.com", "www.bing.com", "example.com" };
    size_t i, n = sizeof hosts / sizeof hosts[0];
    char status[128], line[256];

    for (i = 0; i < n; i++) {
        int ok = http_get(hosts[i], "/", status, sizeof status) == 0;

        tally(st, ok);
        snprintf(line, sizeof line, "%ld host=%s status=%s\n",
                 (long)time(NULL), hosts[i], ok ? status : "unreachable");
        append_line(NET_LOG_PATH, line);
    }
}

static void scratch_roundtrip(unsigned iteration, stats_t *st)
{
    char path[96];
    unsigned char buf[256];
    size_t n, j;
    FILE *fp;

    snprintf(path, sizeof path, LOG_DIR "/scratch_%u.tmp", iteration % 4u);

    fp = fopen(path, "w");
    if (!fp) {
        return;
    }
    for (j = 0; j < 8; j++) {
        fprintf(fp, "%08x\n", (unsigned)rng_next());
    }
    fclose(fp);

    fp = fopen(path, "r");
    if (fp) {
        n = fread(buf, 1, sizeof buf, fp);
        fclose(fp);
        st->last_crc = crc32_buf(buf, n);
    }
    remove(path);
}

static void summarize_readings(stats_t *st)
{
    char line[128];
    unsigned long n = 0;
    double sum = 0.0, sumsq = 0.0, mn = 0.0, mx = 0.0;
    FILE *fp = fopen(READINGS_PATH, "r");

    if (!fp) {
        return;
    }
    while (fgets(line, sizeof line, fp)) {
        long ts;
        char sensor[32];
        double v;

        if (sscanf(line, "%ld,%31[^,],%lf", &ts, sensor, &v) != 3) {
            continue;
        }
        if (n == 0 || v < mn) {
            mn = v;
        }
        if (n == 0 || v > mx) {
            mx = v;
        }
        sum += v;
        sumsq += v * v;
        n++;
    }
    fclose(fp);

    if (n == 0) {
        return;
    }
    st->samples = n;
    st->mean = sum / (double)n;
    st->variance = sumsq / (double)n - st->mean * st->mean;
    if (st->variance < 0.0) {
        st->variance = 0.0;
    }
    st->min = mn;
    st->max = mx;
}

static unsigned load_state_iteration(void)
{
    FILE *fp = fopen(STATE_PATH, "r");
    unsigned it = 0;

    if (!fp) {
        return 0;
    }
    if (fscanf(fp, "iteration=%u", &it) != 1) {
        it = 0;
    }
    fclose(fp);
    return it;
}

static void write_state(unsigned iteration, const stats_t *st)
{
    FILE *fp = fopen(STATE_TMP_PATH, "w");

    if (!fp) {
        return;
    }
    fprintf(fp,
            "iteration=%u\n"
            "generated=%lu\n"
            "samples=%lu\n"
            "batches_sent=%lu\n"
            "batches_dropped=%lu\n"
            "net_ok=%lu\n"
            "net_fail=%lu\n"
            "rotations=%lu\n"
            "mean=%.3f\n"
            "variance=%.3f\n"
            "min=%.3f\n"
            "max=%.3f\n"
            "last_crc=%08lx\n",
            iteration,
            st->generated, st->samples,
            st->batches_sent, st->batches_dropped,
            st->net_ok, st->net_fail, st->rotations,
            st->mean, st->variance, st->min, st->max,
            (unsigned long)st->last_crc);
    fclose(fp);
    rename(STATE_TMP_PATH, STATE_PATH);
}

int main(void)
{
    time_t start = time(NULL);
    unsigned iteration;
    batch_t batch;
    stats_t st;

    memset(&batch, 0, sizeof batch);
    memset(&st, 0, sizeof st);

    ensure_log_dir();
    iteration = load_state_iteration();

    for (;;) {
        long remaining = RUN_SECONDS - (long)(time(NULL) - start);
        unsigned sleep_for;

        if (remaining <= 0) {
            break;
        }

        iteration++;

        generate_readings(&batch, iteration, &st);
        if (batch.count >= BATCH_MAX || iteration % 3u == 0u) {
            flush_batch(&batch, &st);
        }

        internal_traffic(iteration, &st);
        external_traffic(&st);
        scratch_roundtrip(iteration, &st);

        rotate_if_needed(READINGS_PATH, iteration, &st);
        rotate_if_needed(NET_LOG_PATH, iteration, &st);
        rotate_if_needed(BATCH_LOG_PATH, iteration, &st);

        summarize_readings(&st);
        write_state(iteration, &st);

        remaining = RUN_SECONDS - (long)(time(NULL) - start);
        if (remaining <= 0) {
            break;
        }
        sleep_for = (remaining < LOOP_INTERVAL_SEC) ? (unsigned)remaining
                                                    : (unsigned)LOOP_INTERVAL_SEC;
        sleep(sleep_for);
    }

    flush_batch(&batch, &st);
    write_state(iteration, &st);
    return 0;
}
