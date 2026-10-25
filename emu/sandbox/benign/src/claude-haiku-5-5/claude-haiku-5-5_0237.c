#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS         120
#define SOCK_TIMEOUT_S      2
#define CONNECT_TIMEOUT_S   3
#define LOG_PATH            "/tmp/iot_telemetry.log"
#define LOG_ROTATED_PATH    "/tmp/iot_telemetry.log.1"
#define READINGS_PATH       "/tmp/iot_readings.dat"
#define STATE_PATH          "/tmp/iot_state.txt"
#define ROTATE_BYTES        4096
#define READING_COUNT      32
#define HTTP_BUF          512
#define SEED              0xeee159622aaaUL

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define INTERNAL_COUNT  (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define EXTERNAL_COUNT  (sizeof(external_hosts) / sizeof(external_hosts[0]))

static unsigned long total_bytes_sent = 0;
static unsigned long total_net_ok = 0;
static unsigned long total_net_fail = 0;
static unsigned long total_checksum_ops = 0;

/* ---------- time helpers ---------- */

static double now_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

/* ---------- checksums ---------- */

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    total_checksum_ops++;
    return ~crc;
}

static uint16_t fletcher16_buf(const unsigned char *data, size_t len)
{
    uint16_t s1 = 0, s2 = 0;
    for (size_t i = 0; i < len; i++) {
        s1 = (uint16_t)((s1 + data[i]) % 255);
        s2 = (uint16_t)((s2 + s1) % 255);
    }
    total_checksum_ops++;
    return (uint16_t)((s2 << 8) | s1);
}

/* ---------- simple statistics ---------- */

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a;
    double y = *(const double *)b;
    return (x > y) - (x < y);
}

typedef struct {
    double mean;
    double stddev;
    double min;
    double max;
    double median;
} stats_t;

static stats_t compute_stats(double *vals, int n)
{
    stats_t s = {0, 0, 0, 0, 0};
    if (n <= 0)
        return s;

    double sum = 0.0;
    s.min = vals[0];
    s.max = vals[0];
    for (int i = 0; i < n; i++) {
        sum += vals[i];
        if (vals[i] < s.min) s.min = vals[i];
        if (vals[i] > s.max) s.max = vals[i];
    }
    s.mean = sum / n;

    double var = 0.0;
    for (int i = 0; i < n; i++) {
        double d = vals[i] - s.mean;
        var += d * d;
    }
    var /= n;

    /* Newton iteration for square root, avoids relying on libm. */
    double r = var > 1.0 ? var : 1.0;
    for (int i = 0; i < 20; i++)
        r = 0.5 * (r + var / r);
    s.stddev = (var > 0.0) ? r : 0.0;

    qsort(vals, (size_t)n, sizeof(double), cmp_double);
    s.median = (n % 2) ? vals[n / 2] : (vals[n / 2 - 1] + vals[n / 2]) / 2.0;
    return s;
}

/* ---------- sensor simulation and file I/O ---------- */

static void sensor_cycle(unsigned long iter)
{
    double vals[READING_COUNT];
    char text[READING_COUNT * 32];
    size_t off = 0;

    for (int i = 0; i < READING_COUNT; i++) {
        vals[i] = 20.0 + (double)(rand() % 1000) / 50.0;
        int w = snprintf(text + off, sizeof(text) - off, "%lu,%d,%.2f\n", iter, i, vals[i]);
        if (w > 0)
            off += (size_t)w;
    }

    FILE *fp = fopen(READINGS_PATH, "a");
    if (fp) {
        fwrite(text, 1, off, fp);
        fclose(fp);
    }

    uint32_t crc = crc32_buf((const unsigned char *)text, off);
    uint16_t fl = fletcher16_buf((const unsigned char *)text, off);

    /* Read back the file and parse the values we just appended. */
    fp = fopen(READINGS_PATH, "r");
    if (fp) {
        char line[64];
        int parsed = 0;
        double parsed_vals[READING_COUNT * 4];
        int pn = 0;
        while (fgets(line, sizeof(line), fp)) {
            unsigned long seq;
            int idx;
            double v;
            if (sscanf(line, "%lu,%d,%lf", &seq, &idx, &v) == 3 && seq == iter) {
                if (pn < (int)(sizeof(parsed_vals) / sizeof(parsed_vals[0])))
                    parsed_vals[pn++] = v;
                parsed++;
            }
        }
        fclose(fp);

        if (pn > 0) {
            stats_t st = compute_stats(parsed_vals, pn);
            FILE *log = fopen(LOG_PATH, "a");
            if (log) {
                fprintf(log, "iter=%lu n=%d mean=%.3f sd=%.3f min=%.2f max=%.2f med=%.2f crc=%08lx fl=%04x\n",
                        iter, parsed, st.mean, st.stddev, st.min, st.max, st.median,
                        (unsigned long)crc, (unsigned)fl);
                fclose(log);
            }
        }
    }
}

static void rotate_logs(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > ROTATE_BYTES) {
        rename(LOG_PATH, LOG_ROTATED_PATH);
    }
}

static void cleanup_old_readings(unsigned long iter)
{
    if (iter % 7 == 0)
        unlink(READINGS_PATH);
}

/* ---------- state file ---------- */

static void update_state(unsigned long iter)
{
    FILE *fp = fopen(STATE_PATH, "w");
    if (!fp)
        return;
    fprintf(fp, "iteration=%lu\n", iter);
    fprintf(fp, "bytes_sent=%lu\n", total_bytes_sent);
    fprintf(fp, "net_ok=%lu\n", total_net_ok);
    fprintf(fp, "net_fail=%lu\n", total_net_fail);
    fprintf(fp, "checksum_ops=%lu\n", total_checksum_ops);
    fclose(fp);
}

/* ---------- CPU work ---------- */

static void cpu_work(unsigned long iter)
{
    /* Sieve of Eratosthenes over a small range, plus a parse-and-sum pass. */
    static unsigned char sieve[2048];
    memset(sieve, 1, sizeof(sieve));
    sieve[0] = sieve[1] = 0;
    for (unsigned i = 2; i * i < sizeof(sieve); i++) {
        if (sieve[i]) {
            for (unsigned j = i * i; j < sizeof(sieve); j += i)
                sieve[j] = 0;
        }
    }

    unsigned long prime_sum = 0;
    for (unsigned i = 0; i < sizeof(sieve); i++)
        if (sieve[i])
            prime_sum += i;

    char buf[256];
    snprintf(buf, sizeof(buf), "cpu iter=%lu psum=%lu", iter, prime_sum);
    uint32_t c = crc32_buf((const unsigned char *)buf, strlen(buf));
    (void)c;
}

/* ---------- networking helpers ---------- */

static void set_socket_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = SOCK_TIMEOUT_S;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv;
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc > 0) {
            int err = 0;
            socklen_t el = sizeof(err);
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

static int resolve_ipv4(const char *host, uint16_t port, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    /* getaddrinfo honours the resolver timeout from /etc/resolv.conf. */
    char portstr[8];
    snprintf(portstr, sizeof(portstr), "%u", (unsigned)port);
    if (getaddrinfo(host, portstr, &hints, &res) != 0 || !res)
        return -1;

    memcpy(out, res->ai_addr, sizeof(*out));
    freeaddrinfo(res);
    return 0;
}

static int udp_telemetry(const char *ip, uint16_t port, unsigned long iter)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    set_socket_timeouts(fd);

    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &dst.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    char payload[128];
    int n = snprintf(payload, sizeof(payload), "{\"dev\":\"node-01\",\"seq\":%lu,\"t\":%ld}",
                     iter, (long)time(NULL));
    uint32_t crc = crc32_buf((const unsigned char *)payload, (size_t)n);
    n += snprintf(payload + n, sizeof(payload) - (size_t)n, ",\"crc\":\"%08lx\"}", (unsigned long)crc);

    ssize_t sent = sendto(fd, payload, (size_t)n, 0, (struct sockaddr *)&dst, sizeof(dst));
    close(fd);
    if (sent > 0) {
        total_bytes_sent += (unsigned long)sent;
        return 0;
    }
    return -1;
}

static int tcp_probe(const char *ip, uint16_t port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_socket_timeouts(fd);

    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &dst.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    int rc = connect_timeout(fd, (struct sockaddr *)&dst, sizeof(dst), CONNECT_TIMEOUT_S);
    close(fd);
    return rc;
}

static int http_get(const char *host, const char *path, struct sockaddr_in *dst)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_socket_timeouts(fd);

    if (connect_timeout(fd, (struct sockaddr *)dst, sizeof(*dst), CONNECT_TIMEOUT_S) < 0) {
        close(fd);
        return -1;
    }

    char req[256];
    int n = snprintf(req, sizeof(req),
                     "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: node-01/1.0\r\nConnection: close\r\n\r\n",
                     path, host);
    ssize_t sent = send(fd, req, (size_t)n, 0);
    if (sent > 0)
        total_bytes_sent += (unsigned long)sent;

    char buf[HTTP_BUF];
    size_t got = 0;
    for (;;) {
        ssize_t r = recv(fd, buf + got, sizeof(buf) - got, 0);
        if (r <= 0)
            break;
        got += (size_t)r;
        if (got >= sizeof(buf))
            break;
    }

    close(fd);
    if (got > 0) {
        crc32_buf((const unsigned char *)buf, got);
        return (int)got;
    }
    return -1;
}

static void record_net(int ok)
{
    if (ok)
        total_net_ok++;
    else
        total_net_fail++;
}

static void network_cycle(unsigned long iter)
{
    /* Internal devices: UDP telemetry, TCP connection attempt, HTTP request. */
    for (size_t i = 0; i < INTERNAL_COUNT; i++) {
        record_net(udp_telemetry(internal_hosts[i], 9999, iter) == 0);
        record_net(tcp_probe(internal_hosts[i], 8080) == 0);

        struct sockaddr_in dst;
        memset(&dst, 0, sizeof(dst));
        dst.sin_family = AF_INET;
        dst.sin_port = htons(80);
        if (inet_pton(AF_INET, internal_hosts[i], &dst.sin_addr) == 1)
            record_net(http_get(internal_hosts[i], "/status", &dst) > 0);
    }

    /* External hosts: DNS lookup, then HTTP GET on port 80. */
    for (size_t i = 0; i < EXTERNAL_COUNT; i++) {
        struct sockaddr_in dst;
        if (resolve_ipv4(external_hosts[i], 80, &dst) != 0) {
            record_net(0);
            continue;
        }
        record_net(http_get(external_hosts[i], "/", &dst) > 0);
    }
}

/* ---------- main loop ---------- */

int main(void)
{
    srand((unsigned)(SEED & 0xffffffffUL));

    double start = now_sec();
    unsigned long iter = 0;

    while (now_sec() - start < RUN_SECONDS) {
        iter++;

        sensor_cycle(iter);
        network_cycle(iter);
        cpu_work(iter);

        if (iter % 5 == 0)
            rotate_logs();
        cleanup_old_readings(iter);
        update_state(iter);

        double elapsed = now_sec() - start;
        double remaining = RUN_SECONDS - elapsed;
        if (remaining <= 0)
            break;

        unsigned pause = 2u + (unsigned)(rand() % 4);
        if (pause > remaining)
            pause = (unsigned)remaining;
        if (pause > 0)
            sleep(pause);
    }

    update_state(iter);
    return 0;
}
