#define _POSIX_C_SOURCE 200809L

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

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    1
#define IO_TIMEOUT_SEC    2
#define BATCH_LIMIT       16
#define TOPIC_LEN         48
#define PAYLOAD_LEN       128
#define WIRE_CAP          4096
#define HTTP_BUF_LEN      512
#define TELEMETRY_PORT    5683
#define MQTT_PORT         1883
#define HTTP_PORT         80
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_ROTATE_BYTES  4096
#define READINGS_PATH     "/tmp/iot_readings.dat"
#define STATE_PATH        "/tmp/iot_state.cfg"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    char topic[TOPIC_LEN];
    char payload[PAYLOAD_LEN];
} mqtt_msg_t;

typedef struct {
    mqtt_msg_t items[BATCH_LIMIT];
    int count;
} batch_t;

typedef struct {
    unsigned long count;
    double mean;
    double m2;
    double min;
    double max;
} stats_t;

typedef struct {
    unsigned long iteration;
    uint32_t last_crc;
} state_t;

/* ---------- checksum ---------- */

static uint32_t crc32_update(uint32_t crc, const unsigned char *p, size_t n)
{
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return crc;
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    return ~crc32_update(0xFFFFFFFFu, p, n);
}

/* ---------- statistics (Welford) ---------- */

static void stats_init(stats_t *s)
{
    memset(s, 0, sizeof(*s));
    s->min = 1e300;
    s->max = -1e300;
}

static void stats_add(stats_t *s, double x)
{
    double delta;

    s->count++;
    delta = x - s->mean;
    s->mean += delta / (double)s->count;
    s->m2 += delta * (x - s->mean);
    if (x < s->min) s->min = x;
    if (x > s->max) s->max = x;
}

static double stats_variance(const stats_t *s)
{
    return s->count > 1 ? s->m2 / (double)(s->count - 1) : 0.0;
}

/* ---------- networking helpers ---------- */

static int resolve_ipv4(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, NULL, &hints, &res) != 0 || res == NULL) {
        if (res) freeaddrinfo(res);
        return -1;
    }
    memcpy(out, res->ai_addr, sizeof(*out));
    freeaddrinfo(res);
    return 0;
}

static void set_io_timeout(int fd)
{
    struct timeval tv;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static int connect_timeout(int fd, const struct sockaddr_in *addr)
{
    int flags, err = 0, rc;
    socklen_t len = sizeof(err);
    fd_set wfds;
    struct timeval tv;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, (const struct sockaddr *)addr, sizeof(*addr));
    if (rc < 0) {
        if (errno != EINPROGRESS) return -1;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = IO_TIMEOUT_SEC;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) return -1;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0 || err != 0)
            return -1;
    }

    fcntl(fd, F_SETFL, flags);
    return 0;
}

static int tcp_probe(const char *host, int port)
{
    struct sockaddr_in addr;
    int fd, rc;

    if (resolve_ipv4(host, &addr) != 0) return -1;
    addr.sin_port = htons((uint16_t)port);

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    set_io_timeout(fd);
    rc = connect_timeout(fd, &addr);
    close(fd);
    return rc;
}

static int udp_send(const char *host, int port, const char *data, size_t len)
{
    struct sockaddr_in addr;
    int fd;
    ssize_t rc;

    if (resolve_ipv4(host, &addr) != 0) return -1;
    addr.sin_port = htons((uint16_t)port);

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    set_io_timeout(fd);
    rc = sendto(fd, data, len, 0, (const struct sockaddr *)&addr, sizeof(addr));
    close(fd);
    return rc < 0 ? -1 : 0;
}

/* Returns HTTP status code, or -1 on any failure. resp must have cap >= 1. */
static int http_get(const char *host, const char *path, char *resp, size_t cap)
{
    struct sockaddr_in addr;
    char req[256];
    size_t total = 0;
    ssize_t n;
    int fd, code = -1;
    char *sp;

    if (resolve_ipv4(host, &addr) != 0) return -1;
    addr.sin_port = htons(HTTP_PORT);

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    set_io_timeout(fd);
    if (connect_timeout(fd, &addr) != 0) {
        close(fd);
        return -1;
    }

    snprintf(req, sizeof(req),
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
             "Connection: close\r\n\r\n", path, host);
    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    while (total + 1 < cap) {
        n = recv(fd, resp + total, cap - total - 1, 0);
        if (n <= 0) break;
        total += (size_t)n;
    }
    resp[total] = '\0';
    close(fd);

    if (strncmp(resp, "HTTP/", 5) == 0) {
        sp = strchr(resp, ' ');
        if (sp) code = atoi(sp + 1);
    }
    return code;
}

/* ---------- batching ---------- */

static int batch_push(batch_t *b, const char *topic, const char *payload)
{
    mqtt_msg_t *m;

    if (b->count >= BATCH_LIMIT) return -1;
    m = &b->items[b->count++];
    snprintf(m->topic, sizeof(m->topic), "%s", topic);
    snprintf(m->payload, sizeof(m->payload), "%s", payload);
    return 0;
}

static size_t batch_serialize(const batch_t *b, char *out, size_t cap)
{
    size_t used = 0;
    int i, n;

    for (i = 0; i < b->count; i++) {
        n = snprintf(out + used, cap - used, "%s|%s\n",
                     b->items[i].topic, b->items[i].payload);
        if (n < 0 || (size_t)n >= cap - used) break;
        used += (size_t)n;
    }
    return used;
}

static double batch_temp_sum(const batch_t *b, unsigned long *n)
{
    double v, sum = 0.0;
    int i;

    *n = 0;
    for (i = 0; i < b->count; i++) {
        if (sscanf(b->items[i].payload, "temp=%lf", &v) == 1) {
            sum += v;
            (*n)++;
        }
    }
    return sum;
}

/* ---------- file helpers (all under /tmp) ---------- */

static void append_to_log(const char *data, size_t len)
{
    FILE *fp = fopen(LOG_PATH, "a");

    if (!fp) return;
    fwrite(data, 1, len, fp);
    fclose(fp);
}

static void flush_batch(batch_t *b, uint32_t *batch_crc)
{
    static char wire[WIRE_CAP];
    char line[96];
    unsigned long n = 0;
    double sum, avg;
    size_t len;

    if (b->count == 0) return;

    len = batch_serialize(b, wire, sizeof(wire));
    *batch_crc = crc32_buf((const unsigned char *)wire, len);

    sum = batch_temp_sum(b, &n);
    avg = n ? sum / (double)n : 0.0;

    udp_send(internal_hosts[0], TELEMETRY_PORT, wire, len);
    append_to_log(wire, len);

    snprintf(line, sizeof(line), "batch n=%lu avg=%.2f crc=%08lx\n",
             n, avg, (unsigned long)*batch_crc);
    append_to_log(line, strlen(line));

    b->count = 0;
}

static void rotate_log_if_needed(void)
{
    struct stat st;
    char rotated[64];

    if (stat(LOG_PATH, &st) != 0 || st.st_size < LOG_ROTATE_BYTES) return;
    snprintf(rotated, sizeof(rotated), "%s.1", LOG_PATH);
    unlink(rotated);
    rename(LOG_PATH, rotated);
}

static void readback_log(unsigned long *lines_out, uint32_t *file_crc)
{
    FILE *fp = fopen(LOG_PATH, "rb");
    unsigned char buf[256];
    size_t n, i;
    uint32_t crc = 0xFFFFFFFFu;
    unsigned long lines = 0;

    *lines_out = 0;
    *file_crc = 0;
    if (!fp) return;

    while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) {
        crc = crc32_update(crc, buf, n);
        for (i = 0; i < n; i++)
            if (buf[i] == '\n') lines++;
    }
    fclose(fp);

    *lines_out = lines;
    *file_crc = ~crc;
}

static void append_reading(unsigned long seq, double value)
{
    FILE *fp = fopen(READINGS_PATH, "a");

    if (!fp) return;
    fprintf(fp, "%lu,%.2f\n", seq, value);
    fclose(fp);
}

static double summarize_readings(unsigned long *count_out)
{
    FILE *fp = fopen(READINGS_PATH, "r");
    char line[64];
    double sum = 0.0, v;
    unsigned long seq, n = 0;

    *count_out = 0;
    if (!fp) return 0.0;

    while (fgets(line, sizeof(line), fp)) {
        if (sscanf(line, "%lu,%lf", &seq, &v) == 2) {
            sum += v;
            n++;
        }
    }
    fclose(fp);

    *count_out = n;
    return n ? sum / (double)n : 0.0;
}

static void load_state(state_t *s)
{
    FILE *fp = fopen(STATE_PATH, "r");
    unsigned int crc = 0;

    s->iteration = 0;
    s->last_crc = 0;
    if (!fp) return;

    if (fscanf(fp, "iteration=%lu\ncrc=%x\n", &s->iteration, &crc) == 2)
        s->last_crc = (uint32_t)crc;
    fclose(fp);
}

static void save_state(const state_t *s)
{
    FILE *fp = fopen(STATE_PATH, "w");

    if (!fp) return;
    fprintf(fp, "iteration=%lu\ncrc=%08lx\n",
            s->iteration, (unsigned long)s->last_crc);
    fclose(fp);
}

/* ---------- main ---------- */

int main(void)
{
    batch_t batch;
    stats_t st;
    state_t state;
    time_t start;
    unsigned long iter, summary_n = 0, log_lines = 0;
    uint32_t batch_crc, file_crc = 0;
    char topic[TOPIC_LEN], payload[PAYLOAD_LEN], line[96], resp[HTTP_BUF_LEN];
    double temp, mean;
    int code;

    srand((unsigned)time(NULL) ^ (unsigned)getpid());
    memset(&batch, 0, sizeof(batch));
    stats_init(&st);
    load_state(&state);

    iter = state.iteration;
    batch_crc = state.last_crc;
    start = time(NULL);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        iter++;

        /* sensing and batching */
        temp = 18.0 + (rand() % 1500) / 100.0;
        stats_add(&st, temp);

        snprintf(topic, sizeof(topic), "sensors/temperature");
        snprintf(payload, sizeof(payload), "temp=%.2f,seq=%lu", temp, iter);
        if (batch.count >= BATCH_LIMIT) flush_batch(&batch, &batch_crc);
        batch_push(&batch, topic, payload);

        if (iter % 3 == 0) {
            snprintf(payload, sizeof(payload), "uptime=%ld,heap=%d,var=%.4f",
                     (long)difftime(time(NULL), start), rand() % 4096,
                     stats_variance(&st));
            if (batch.count >= BATCH_LIMIT) flush_batch(&batch, &batch_crc);
            batch_push(&batch, "device/status", payload);
        }

        /* internal traffic */
        snprintf(line, sizeof(line), "hb seq=%lu crc=%08lx",
                 iter, (unsigned long)batch_crc);
        udp_send(internal_hosts[0], TELEMETRY_PORT, line, strlen(line));

        if (iter % 3 == 0)
            tcp_probe(internal_hosts[1], MQTT_PORT);

        if (iter % 4 == 0)
            (void)http_get(internal_hosts[2], "/", resp, sizeof(resp));

        /* external lookups: one host every 6 iterations, rotating */
        if (iter % 6 == 0) {
            const char *ext = external_hosts[(iter / 6) % 3];

            code = http_get(ext, "/", resp, sizeof(resp));
            snprintf(payload, sizeof(payload), "host=%s,code=%d", ext, code);
            if (batch.count >= BATCH_LIMIT) flush_batch(&batch, &batch_crc);
            batch_push(&batch, "net/external", payload);
        }

        /* disk activity */
        append_reading(iter, temp);

        if (iter % 5 == 0) {
            flush_batch(&batch, &batch_crc);
            rotate_log_if_needed();
            readback_log(&log_lines, &file_crc);

            snprintf(line, sizeof(line), "readback lines=%lu crc=%08lx\n",
                     log_lines, (unsigned long)file_crc);
            append_to_log(line, strlen(line));
        }

        if (iter % 25 == 0) {
            mean = summarize_readings(&summary_n);
            snprintf(line, sizeof(line), "readings n=%lu mean=%.2f\n",
                     summary_n, mean);
            append_to_log(line, strlen(line));
            unlink(READINGS_PATH);
        }

        state.iteration = iter;
        state.last_crc = batch_crc;
        save_state(&state);

        sleep(LOOP_SLEEP_SEC);
    }

    flush_batch(&batch, &batch_crc);
    state.iteration = iter;
    state.last_crc = batch_crc;
    save_state(&state);

    return 0;
}
