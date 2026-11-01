#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>
#include <errno.h>
#include <signal.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS        120
#define ITER_SLEEP_SECONDS 2
#define FLUSH_EVERY        5
#define FLUSH_THRESHOLD    24
#define MSG_CAP            32
#define MSG_LEN            128
#define PAYLOAD_CAP        8192
#define READINGS_PER_ITER  8
#define CONNECT_TIMEOUT_MS 1500
#define IO_TIMEOUT_SECONDS 2
#define LOG_ROTATE_BYTES   16384
#define SCRATCH_CLEAN_EVERY 7

#define LOG_PATH      "/tmp/telemetry.log"
#define STATE_PATH    "/tmp/telemetry_state.dat"
#define SCRATCH_PATH  "/tmp/telemetry_scratch.tmp"

#define TELEMETRY_IP  "172.50.0.1"
#define TELEMETRY_PORT 8125
#define BROKER_IP     "172.50.0.2"
#define BROKER_PORT   1883
#define GATEWAY_IP    "192.168.1.1"

static const char *external_hosts[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define EXTERNAL_COUNT (sizeof(external_hosts) / sizeof(external_hosts[0]))

/* ---------- Message buffering ---------- */

typedef struct {
    char items[MSG_CAP][MSG_LEN];
    int count;
} MsgBatch;

static int batch_add(MsgBatch *b, const char *msg)
{
    if (b->count >= MSG_CAP)
        return -1;
    snprintf(b->items[b->count], MSG_LEN, "%s", msg);
    b->count++;
    return 0;
}

static size_t batch_serialize(const MsgBatch *b, char *out, size_t cap)
{
    size_t used = 0;
    for (int i = 0; i < b->count; i++) {
        int n = snprintf(out + used, cap - used, "%s\n", b->items[i]);
        if (n < 0 || (size_t)n >= cap - used)
            break;
        used += (size_t)n;
    }
    return used;
}

/* ---------- Checksum ---------- */

static uint32_t crc32_update(uint32_t crc, const unsigned char *p, size_t n)
{
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
    }
    return ~crc;
}

/* ---------- Running statistics (Welford) ---------- */

typedef struct {
    unsigned long n;
    double mean;
    double m2;
    double min;
    double max;
} Stats;

static void stats_reset(Stats *s)
{
    memset(s, 0, sizeof *s);
    s->min = 1e300;
    s->max = -1e300;
}

static void stats_add(Stats *s, double v)
{
    double d;
    s->n++;
    d = v - s->mean;
    s->mean += d / (double)s->n;
    s->m2 += d * (v - s->mean);
    if (v < s->min) s->min = v;
    if (v > s->max) s->max = v;
}

static double stats_variance(const Stats *s)
{
    return s->n > 1 ? s->m2 / (double)(s->n - 1) : 0.0;
}

/* ---------- Pseudo-random readings ---------- */

static uint32_t rng_state = 1;

static uint32_t rng_next(void)
{
    rng_state = rng_state * 1103515245u + 12345u;
    return (rng_state >> 16) & 0x7fffu;
}

/* ---------- Socket helpers ---------- */

static void set_io_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SECONDS;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t elen = sizeof err;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
            rc = (err == 0) ? 0 : -1;
        } else {
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

/* Fire-and-forget UDP telemetry datagram. */
static int udp_send(const char *ip, unsigned short port, const void *data, size_t len)
{
    struct sockaddr_in sa;
    ssize_t r;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return -1;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    r = sendto(fd, data, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return r < 0 ? -1 : 0;
}

/* Connect to an internal broker and push one batch; failures are ignored. */
static int tcp_send(const char *ip, unsigned short port, const char *payload, size_t len)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int rc = -1;

    if (fd < 0)
        return -1;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1 &&
        connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT_MS) == 0) {
        set_io_timeouts(fd);
        if (send(fd, payload, len, 0) == (ssize_t)len)
            rc = 0;
    }

    close(fd);
    return rc;
}

/* Minimal HTTP/1.0 GET; host may be a dotted IPv4 address or a name. */
static int http_get(const char *host, const char *path, int *status)
{
    struct addrinfo hints, *res = NULL, *ai;
    char req[256];
    char resp[512];
    int fd = -1;
    int n, code = 0;
    ssize_t got;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        if (connect_timeout(fd, ai->ai_addr, ai->ai_addrlen, CONNECT_TIMEOUT_MS) == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);

    if (fd < 0)
        return -1;

    set_io_timeouts(fd);

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: telemetry-agent/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n < 0 || (size_t)n >= sizeof req || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    got = recv(fd, resp, sizeof resp - 1, 0);
    close(fd);

    if (got <= 0)
        return -1;

    resp[got] = '\0';
    if (sscanf(resp, "HTTP/%*d.%*d %d", &code) == 1) {
        *status = code;
        return 0;
    }
    return -1;
}

/* ---------- Disk helpers (all paths under /tmp) ---------- */

static void log_rotate_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_PATH ".1");
}

static void log_append(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

/* Write readings to a scratch file, read them back and compute statistics. */
static void scratch_roundtrip(const MsgBatch *readings, Stats *out, int iteration)
{
    FILE *f;
    char line[MSG_LEN];

    f = fopen(SCRATCH_PATH, "w");
    if (f) {
        for (int i = 0; i < readings->count; i++)
            fprintf(f, "%s\n", readings->items[i]);
        fclose(f);
    }

    f = fopen(SCRATCH_PATH, "r");
    if (f) {
        while (fgets(line, sizeof line, f)) {
            double v;
            if (sscanf(line, "topic=%*[^;];seq=%*lu;value=%lf", &v) == 1)
                stats_add(out, v);
        }
        fclose(f);
    }

    if (iteration % SCRATCH_CLEAN_EVERY == 0)
        unlink(SCRATCH_PATH);
}

/* ---------- Persistent state ---------- */

typedef struct {
    unsigned long iterations;
    unsigned long batches;
    uint32_t last_crc;
} State;

static void state_load(State *s)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned long it, ba, crc;

    if (!f)
        return;
    if (fscanf(f, "%lu %lu %lx", &it, &ba, &crc) == 3) {
        s->iterations = it;
        s->batches = ba;
        s->last_crc = (uint32_t)crc;
    }
    fclose(f);
}

static void state_save(const State *s)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "%lu %lu %08lx\n", s->iterations, s->batches, (unsigned long)s->last_crc);
    fclose(f);
}

/* ---------- Main loop ---------- */

static void flush_batch(MsgBatch *pending, State *st)
{
    static char payload[PAYLOAD_CAP];
    char summary[256];
    size_t len;

    if (pending->count == 0)
        return;

    len = batch_serialize(pending, payload, sizeof payload);
    st->last_crc = crc32_update(0, (const unsigned char *)payload, len);

    udp_send(TELEMETRY_IP, TELEMETRY_PORT, payload, len);
    tcp_send(BROKER_IP, BROKER_PORT, payload, len);

    snprintf(summary, sizeof summary,
             "batch=%lu msgs=%d bytes=%lu crc=%08lx\n",
             st->batches, pending->count, (unsigned long)len, (unsigned long)st->last_crc);
    log_rotate_if_needed();
    log_append(summary);

    st->batches++;
    pending->count = 0;
}

static void network_round(void)
{
    int status;
    char path[] = "/";

    /* Internal gateway status request. */
    if (http_get(GATEWAY_IP, "/status", &status) == 0)
        log_append("gateway status ok\n");

    /* External hosts: DNS lookup followed by HTTP GET on port 80. */
    for (size_t i = 0; i < EXTERNAL_COUNT; i++) {
        if (http_get(external_hosts[i], path, &status) == 0) {
            char line[128];
            snprintf(line, sizeof line, "external %s status=%d\n", external_hosts[i], status);
            log_append(line);
        }
    }
}

int main(void)
{
    State st;
    MsgBatch pending;
    time_t start;

    signal(SIGPIPE, SIG_IGN);

    memset(&st, 0, sizeof st);
    memset(&pending, 0, sizeof pending);
    state_load(&st);

    rng_state = (uint32_t)time(NULL) ^ (uint32_t)getpid() ^ (uint32_t)st.iterations;
    start = time(NULL);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        MsgBatch readings;
        Stats stats;
        char msg[MSG_LEN];
        time_t now;

        st.iterations++;
        now = time(NULL);

        /* Generate sensor readings as MQTT-style messages. */
        memset(&readings, 0, sizeof readings);
        for (int i = 0; i < READINGS_PER_ITER; i++) {
            double v = 20.0 + (double)(rng_next() % 1000) / 100.0;
            snprintf(msg, sizeof msg, "topic=sensors/temp;seq=%lu;value=%.2f;ts=%ld",
                     st.iterations, v, (long)now);
            batch_add(&readings, msg);
            batch_add(&pending, msg);
        }

        /* Disk round trip and statistics on the readings. */
        stats_reset(&stats);
        scratch_roundtrip(&readings, &stats, (int)st.iterations);
        {
            char line[192];
            snprintf(line, sizeof line,
                     "iter=%lu n=%lu mean=%.3f var=%.4f min=%.2f max=%.2f\n",
                     st.iterations, stats.n, stats.mean, stats_variance(&stats),
                     stats.min, stats.max);
            log_rotate_if_needed();
            log_append(line);
        }

        /* Flush buffered messages when full or on schedule. */
        if (pending.count >= FLUSH_THRESHOLD ||
            (st.iterations % FLUSH_EVERY == 0 && pending.count > 0))
            flush_batch(&pending, &st);

        /* Periodic network activity; each call is bounded by timeouts. */
        network_round();

        state_save(&st);
        sleep(ITER_SLEEP_SECONDS);
    }

    /* Flush anything still buffered before exiting. */
    flush_batch(&pending, &st);
    state_save(&st);
    return 0;
}
