#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS      120
#define LOOP_SLEEP_SEC   5
#define BATCH_MAX        16
#define MSG_MAX          192
#define READINGS_PER_RUN 64
#define CONN_TIMEOUT_SEC 2
#define IO_TIMEOUT_SEC   3
#define ROTATE_BYTES     4096L
#define READING_LOG      "/tmp/iot_readings.csv"
#define READING_LOG_OLD  "/tmp/iot_readings.csv.1"
#define BATCH_FILE       "/tmp/iot_batch.log"
#define BATCH_FILE_OLD   "/tmp/iot_batch.log.1"
#define STATE_FILE       "/tmp/iot_state.txt"
#define SEED_TEXT        "7e8623780775"

typedef struct {
    double min;
    double max;
    double mean;
    double variance;
} stats_t;

static const char *INTERNAL_HOSTS[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };

static char batch[BATCH_MAX][MSG_MAX];
static int batch_count = 0;

static double now_mono(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

static void rotate_if_large(const char *path, const char *old)
{
    struct stat st;
    if (stat(path, &st) == 0 && st.st_size >= ROTATE_BYTES)
        rename(path, old);
}

/* ---------- networking ---------- */

static int connect_with_timeout(const struct sockaddr *sa, socklen_t salen, int secs)
{
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, sa, salen);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { secs, 0 };
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t el = sizeof(err);
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    struct timeval io = { IO_TIMEOUT_SEC, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof(io));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof(io));
    return fd;
}

static void udp_send(const char *ip, int port, const char *data, size_t len)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, data, len, 0, (struct sockaddr *)&sa, sizeof(sa));

    close(fd);
}

static int tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    int fd = connect_with_timeout((struct sockaddr *)&sa, sizeof(sa), CONN_TIMEOUT_SEC);
    if (fd < 0)
        return -1;

    const char *hello = "PING\r\n";
    send(fd, hello, strlen(hello), 0);
    close(fd);
    return 0;
}

/* Resolves host (DNS or IP literal), connects on port 80 and issues GET.
 * Returns the HTTP status code, or -1 on any failure. */
static int http_get(const char *host, const char *path)
{
    struct addrinfo hints, *res = NULL, *ai;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;

    int fd = -1;
    for (ai = res; ai && fd < 0; ai = ai->ai_next)
        fd = connect_with_timeout(ai->ai_addr, ai->ai_addrlen, CONN_TIMEOUT_SEC);
    freeaddrinfo(res);

    if (fd < 0)
        return -1;

    char req[256];
    int n = snprintf(req, sizeof(req),
                     "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                     path, host);
    if (n <= 0 || (size_t)n >= sizeof(req)) {
        close(fd);
        return -1;
    }

    send(fd, req, (size_t)n, 0);

    char resp[512];
    ssize_t got = recv(fd, resp, sizeof(resp) - 1, 0);
    close(fd);

    if (got < 12)
        return -1;

    resp[got] = '\0';
    int code = -1;
    if (sscanf(resp, "HTTP/%*s %d", &code) != 1)
        return -1;
    return code;
}

/* ---------- batching ---------- */

static void batch_flush(void)
{
    if (batch_count == 0)
        return;

    char buf[BATCH_MAX * MSG_MAX];
    size_t off = 0;
    for (int i = 0; i < batch_count && off < sizeof(buf) - 1; i++) {
        int n = snprintf(buf + off, sizeof(buf) - off, "%s\n", batch[i]);
        if (n < 0)
            break;
        size_t room = sizeof(buf) - off - 1;
        off += ((size_t)n <= room) ? (size_t)n : room;
    }

    rotate_if_large(BATCH_FILE, BATCH_FILE_OLD);
    FILE *f = fopen(BATCH_FILE, "a");
    if (f) {
        fwrite(buf, 1, off, f);
        fclose(f);
    }

    /* Send the batch as one telemetry datagram to the internal collector. */
    udp_send("172.50.0.1", 1883, buf, off);

    batch_count = 0;
}

static void batch_push(const char *fmt, ...)
{
    if (batch_count >= BATCH_MAX)
        batch_flush();

    va_list ap;
    va_start(ap, fmt);
    vsnprintf(batch[batch_count], MSG_MAX, fmt, ap);
    va_end(ap);
    batch_count++;
}

/* ---------- CPU work ---------- */

static void compute_stats(const double *v, size_t n, stats_t *s)
{
    s->min = v[0];
    s->max = v[0];
    double sum = 0.0;
    for (size_t i = 0; i < n; i++) {
        if (v[i] < s->min) s->min = v[i];
        if (v[i] > s->max) s->max = v[i];
        sum += v[i];
    }
    s->mean = sum / (double)n;

    double acc = 0.0;
    for (size_t i = 0; i < n; i++) {
        double d = v[i] - s->mean;
        acc += d * d;
    }
    s->variance = acc / (double)n;
}

/* Produces synthetic sensor readings, computes statistics and a checksum. */
static uint32_t cpu_work(int iter, double *readings, stats_t *st)
{
    double base = 21.0 + (double)(iter % 7) * 0.25;
    for (int i = 0; i < READINGS_PER_RUN; i++) {
        double noise = (double)rand() / (double)RAND_MAX - 0.5;
        readings[i] = base + noise * 2.0;
    }

    compute_stats(readings, READINGS_PER_RUN, st);

    char text[READINGS_PER_RUN * 8];
    size_t off = 0;
    for (int i = 0; i < READINGS_PER_RUN && off < sizeof(text) - 8; i++) {
        int n = snprintf(text + off, sizeof(text) - off, "%.2f;", readings[i]);
        if (n < 0)
            break;
        off += (size_t)n;
    }
    return crc32_buf((const unsigned char *)text, off);
}

/* ---------- disk work ---------- */

static int read_back_state(int expected_iter)
{
    FILE *s = fopen(STATE_FILE, "r");
    if (!s)
        return 0;

    char line[64];
    int matched = 0;
    while (fgets(line, sizeof(line), s)) {
        if (strncmp(line, "iter=", 5) == 0)
            matched = (atoi(line + 5) == expected_iter);
    }
    fclose(s);
    return matched;
}

/* Reads the last few CSV lines back and returns the average of their values. */
static double read_back_readings(void)
{
    FILE *f = fopen(READING_LOG, "r");
    if (!f)
        return 0.0;

    char line[128];
    double sum = 0.0;
    int count = 0;
    while (fgets(line, sizeof(line), f)) {
        char *comma1 = strchr(line, ',');
        if (!comma1)
            continue;
        sum += strtod(comma1 + 1, NULL);
        count++;
    }
    fclose(f);
    return count ? sum / (double)count : 0.0;
}

static void disk_work(int iter, double last_value, uint32_t crc)
{
    rotate_if_large(READING_LOG, READING_LOG_OLD);

    FILE *f = fopen(READING_LOG, "a");
    if (f) {
        fprintf(f, "%d,%.3f,%08lx\n", iter, last_value, (unsigned long)crc);
        fclose(f);
    }

    FILE *s = fopen(STATE_FILE, "w");
    if (s) {
        fprintf(s, "iter=%d\nlast=%.3f\nseed=%s\n", iter, last_value, SEED_TEXT);
        fclose(s);
    }

    (void)read_back_state(iter);
    (void)read_back_readings();

    /* Occasionally drop the rotated copy to keep /tmp small. */
    if (iter % 5 == 0)
        remove(READING_LOG_OLD);
}

/* ---------- network work ---------- */

static void internal_network_work(int iter)
{
    char msg[MSG_MAX];

    for (size_t i = 0; i < sizeof(INTERNAL_HOSTS) / sizeof(INTERNAL_HOSTS[0]); i++) {
        snprintf(msg, sizeof(msg), "{\"dev\":\"gw-%d\",\"seq\":%d,\"t\":%ld}",
                 (int)i, iter, (long)time(NULL));
        udp_send(INTERNAL_HOSTS[i], 5683, msg, strlen(msg));
    }

    int tcp_ok_a = tcp_probe("172.50.0.1", 1883);
    int tcp_ok_b = tcp_probe("172.50.0.2", 1883);
    int http_code = http_get("192.168.1.1", "/cgi-bin/status");

    batch_push("topic=net/internal seq=%d tcp1=%d tcp2=%d http=%d",
               iter, tcp_ok_a, tcp_ok_b, http_code);
}

static void external_network_work(int iter)
{
    for (size_t i = 0; i < sizeof(EXTERNAL_HOSTS) / sizeof(EXTERNAL_HOSTS[0]); i++) {
        int code = http_get(EXTERNAL_HOSTS[i], "/");
        batch_push("topic=net/external seq=%d host=%s http=%d",
                   iter, EXTERNAL_HOSTS[i], code);
    }
}

/* ---------- main ---------- */

int main(void)
{
    unsigned long long seed = strtoull(SEED_TEXT, NULL, 16);
    srand((unsigned)(seed ^ (seed >> 32)));

    double readings[READINGS_PER_RUN];
    stats_t st;
    double start = now_mono();
    int iter = 0;

    for (;;) {
        double elapsed = now_mono() - start;
        if (elapsed >= RUN_SECONDS)
            break;

        iter++;

        uint32_t crc = cpu_work(iter, readings, &st);
        batch_push("topic=sensors/temp seq=%d mean=%.3f var=%.4f min=%.2f max=%.2f crc=%08lx",
                   iter, st.mean, st.variance, st.min, st.max, (unsigned long)crc);

        disk_work(iter, st.mean, crc);
        internal_network_work(iter);
        external_network_work(iter);

        if (iter % 3 == 0)
            batch_flush();

        double left = RUN_SECONDS - (now_mono() - start);
        if (left <= 0)
            break;

        unsigned sleep_for = (left >= LOOP_SLEEP_SEC) ? LOOP_SLEEP_SEC : (unsigned)left + 1u;
        sleep(sleep_for);
    }

    batch_flush();
    return 0;
}
