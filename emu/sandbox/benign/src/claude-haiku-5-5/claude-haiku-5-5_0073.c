#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS     120
#define SEED            0x0e812f401a09ULL
#define DEVICE_ID       "gw-0e812f"
#define BATCH_MAX       8
#define MSG_MAX         160
#define NET_TIMEOUT_MS  2000
#define HTTP_BUF        512
#define ROTATE_BYTES    4096
#define UDP_PORT        5005
#define MQTT_PORT       1883
#define HTTP_PORT       80
#define LOG_PATH        "/tmp/iot_telemetry.log"
#define LOG_ROTATED     "/tmp/iot_telemetry.log.1"
#define READINGS_PATH   "/tmp/iot_readings.dat"
#define READINGS_OLD    "/tmp/iot_readings.dat.1"
#define STATE_PATH      "/tmp/iot_state.txt"

typedef struct {
    char msg[BATCH_MAX][MSG_MAX];
    int  count;
} batch_t;

static uint64_t rng_state = SEED;
static uint32_t crc_table[256];

static uint64_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static unsigned rng_range(unsigned lo, unsigned hi)
{
    return lo + (unsigned)(rng_next() % (hi - lo + 1));
}

static double now_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void sleep_ms(unsigned ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static void crc_init(void)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crc_table[i] = c;
    }
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++)
        c = crc_table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

static size_t read_full(int fd, void *buf, size_t n)
{
    size_t total = 0;
    while (total < n) {
        ssize_t r = read(fd, (char *)buf + total, n - total);
        if (r <= 0)
            break;
        total += (size_t)r;
    }
    return total;
}

static off_t file_size(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 ? st.st_size : 0;
}

/* ---------- UDP telemetry ---------- */

static void udp_send(const char *ip, const char *data, size_t len)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(UDP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, data, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/* ---------- TCP helpers with timeouts ---------- */

static void set_io_timeout(int fd, int ms)
{
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int tcp_connect(const struct sockaddr_in *sa, int ms)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, (const struct sockaddr *)sa, sizeof *sa);
    if (rc < 0 && errno == EINPROGRESS) {
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;
        if (poll(&pfd, 1, ms) == 1) {
            int err = 0;
            socklen_t el = sizeof err;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }

    if (rc < 0) {
        close(fd);
        return -1;
    }

    fcntl(fd, F_SETFL, flags);
    set_io_timeout(fd, ms);
    return fd;
}

static void tcp_probe(const char *ip, unsigned short port, const char *msg)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    int fd = tcp_connect(&sa, NET_TIMEOUT_MS);
    if (fd < 0)
        return;
    send(fd, msg, strlen(msg), MSG_NOSIGNAL);
    close(fd);
}

static int http_get(const struct sockaddr_in *sa, const char *host, const char *path)
{
    char req[HTTP_BUF];
    char resp[HTTP_BUF];
    int status = -1;

    int fd = tcp_connect(sa, NET_TIMEOUT_MS);
    if (fd < 0)
        return -1;

    int rl = snprintf(req, sizeof req,
                      "GET %s HTTP/1.0\r\nHost: %s\r\n"
                      "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                      path, host);
    send(fd, req, (size_t)rl, MSG_NOSIGNAL);

    ssize_t r = recv(fd, resp, sizeof resp - 1, 0);
    close(fd);
    if (r <= 0)
        return -1;

    resp[r] = '\0';
    if (sscanf(resp, "HTTP/%*d.%*d %d", &status) != 1)
        status = -1;
    return status;
}

/* ---------- DNS ---------- */

static int resolve_ipv4(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, NULL, &hints, &res) != 0 || res == NULL)
        return -1;

    memcpy(out, res->ai_addr, sizeof *out);
    out->sin_port = htons(HTTP_PORT);
    freeaddrinfo(res);
    return 0;
}

/* ---------- Disk: readings, batches, state ---------- */

static void append_reading(double temp, double hum, unsigned iter)
{
    char line[96];
    int l = snprintf(line, sizeof line, "%u,%.2f,%.2f\n", iter, temp, hum);
    int fd = open(READINGS_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) {
        if (write(fd, line, (size_t)l) < 0) { /* ignore */ }
        close(fd);
    }
}

static void readings_stats(double *mean, unsigned *count)
{
    char line[96];
    double sum = 0.0;
    unsigned n = 0;
    FILE *f = fopen(READINGS_PATH, "r");

    *mean = 0.0;
    *count = 0;
    if (f == NULL)
        return;

    while (fgets(line, sizeof line, f) != NULL) {
        unsigned it;
        double t, h;
        if (sscanf(line, "%u,%lf,%lf", &it, &t, &h) == 3) {
            sum += t;
            n++;
        }
    }
    fclose(f);

    if (n > 0)
        *mean = sum / n;
    *count = n;
}

static void rotate_if_needed(unsigned *rotations)
{
    if (file_size(READINGS_PATH) > ROTATE_BYTES) {
        rename(READINGS_PATH, READINGS_OLD);
        (*rotations)++;
    }
    if (file_size(LOG_PATH) > ROTATE_BYTES) {
        rename(LOG_PATH, LOG_ROTATED);
        (*rotations)++;
    }
    /* Occasionally drop the older rotated copies (only inside /tmp). */
    if (*rotations > 0 && (*rotations % 4) == 0) {
        unlink(READINGS_OLD);
        unlink(LOG_ROTATED);
    }
}

static uint32_t flush_batch(batch_t *b, uint32_t prev_crc, unsigned iter)
{
    char blob[BATCH_MAX * MSG_MAX];
    unsigned char back[BATCH_MAX * MSG_MAX];
    char pkt[256];
    size_t off = 0;
    uint32_t crc, vcrc = 0;
    int fd, pl;

    if (b->count == 0)
        return prev_crc;

    for (int i = 0; i < b->count; i++) {
        size_t l = strlen(b->msg[i]);
        memcpy(blob + off, b->msg[i], l);
        off += l;
        blob[off++] = '\n';
    }
    crc = crc32_buf((const unsigned char *)blob, off);

    fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) {
        if (write(fd, blob, off) < 0) { /* ignore */ }
        close(fd);
    }

    /* Read back the tail we just wrote and verify it. */
    fd = open(LOG_PATH, O_RDONLY);
    if (fd >= 0) {
        if (lseek(fd, -(off_t)off, SEEK_END) >= 0) {
            if (read_full(fd, back, off) == off)
                vcrc = crc32_buf(back, off);
        }
        close(fd);
    }

    pl = snprintf(pkt, sizeof pkt,
                  "BATCH dev=%s iter=%u n=%d crc=%08lx ok=%d",
                  DEVICE_ID, iter, b->count, (unsigned long)crc,
                  vcrc == crc ? 1 : 0);
    udp_send("172.50.0.1", pkt, (size_t)pl);
    udp_send("172.50.0.2", pkt, (size_t)pl);

    b->count = 0;
    return (vcrc == crc) ? crc : prev_crc;
}

static void write_state(unsigned iter, uint32_t crc, double mean_temp,
                        unsigned rotations, double elapsed)
{
    char buf[256];
    int l = snprintf(buf, sizeof buf,
                     "device=%s\nseed=%llx\niter=%u\nlast_crc=%08lx\n"
                     "mean_temp=%.2f\nrotations=%u\nelapsed=%.1f\n",
                     DEVICE_ID, (unsigned long long)SEED, iter,
                     (unsigned long)crc, mean_temp, rotations, elapsed);
    int fd = open(STATE_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        if (write(fd, buf, (size_t)l) < 0) { /* ignore */ }
        close(fd);
    }
}

static unsigned load_last_iter(void)
{
    unsigned it = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (f != NULL) {
        char line[128];
        while (fgets(line, sizeof line, f) != NULL)
            sscanf(line, "iter=%u", &it);
        fclose(f);
    }
    return it;
}

/* ---------- main ---------- */

int main(void)
{
    static const char *internal_ips[] = { "172.50.0.1", "172.50.0.2" };
    static const char *ext_hosts[]    = { "www.google.com", "www.bing.com", "example.com" };

    batch_t batch;
    double start = now_sec();
    unsigned iter = load_last_iter();
    unsigned rotations = 0;
    unsigned target = rng_range(3, BATCH_MAX);
    uint32_t last_crc = 0;

    crc_init();
    batch.count = 0;

    while (1) {
        double elapsed = now_sec() - start;
        double remaining = RUN_SECONDS - elapsed;
        unsigned sleep_for;
        double temp, hum, mean_temp;
        unsigned nreadings;
        char line[96];
        int ll;
        struct sockaddr_in ext_sa;

        if (remaining <= 0.0)
            break;

        iter++;

        /* Sensor-style reading, CPU work and buffering as MQTT-like messages. */
        temp = 20.0 + (double)(rng_next() % 1500) / 100.0;
        hum  = 30.0 + (double)(rng_next() % 5000) / 100.0;

        snprintf(batch.msg[batch.count], MSG_MAX,
                 "PUB devices/%s/telemetry {\"seq\":%u,\"temp\":%.2f,\"hum\":%.2f}",
                 DEVICE_ID, iter, temp, hum);
        batch.count++;

        append_reading(temp, hum, iter);

        ll = snprintf(line, sizeof line, "%u,%.2f,%.2f", iter, temp, hum);
        udp_send(internal_ips[iter % 2], line, (size_t)ll);

        if (batch.count >= (int)target) {
            last_crc = flush_batch(&batch, last_crc, iter);
            target = rng_range(3, BATCH_MAX);
        }

        /* Internal network: TCP connection attempt and simple HTTP request. */
        tcp_probe("192.168.1.1", MQTT_PORT, "CONNECT devices/gw-0e812f\r\n");
        {
            struct sockaddr_in in_sa;
            memset(&in_sa, 0, sizeof in_sa);
            in_sa.sin_family = AF_INET;
            in_sa.sin_port = htons(HTTP_PORT);
            inet_pton(AF_INET, "192.168.1.1", &in_sa.sin_addr);
            http_get(&in_sa, "192.168.1.1", "/status");
        }

        /* External: DNS lookup then HTTP GET on port 80, one host per iteration. */
        {
            const char *host = ext_hosts[iter % 3];
            if (resolve_ipv4(host, &ext_sa) == 0)
                http_get(&ext_sa, host, "/");
        }

        /* Disk: statistics over stored readings, state file, rotation. */
        readings_stats(&mean_temp, &nreadings);
        rotate_if_needed(&rotations);
        elapsed = now_sec() - start;
        write_state(iter, last_crc, mean_temp, rotations, elapsed);

        /* Jittered sleep, never past the total run budget. */
        sleep_for = rng_range(3000, 6000);
        remaining = RUN_SECONDS - (now_sec() - start);
        if (remaining <= 0.0)
            break;
        if ((double)sleep_for > remaining * 1000.0)
            sleep_for = (unsigned)(remaining * 1000.0);
        sleep_ms(sleep_for);
    }

    /* Flush whatever is still buffered and record final state. */
    if (batch.count > 0)
        last_crc = flush_batch(&batch, last_crc, iter);

    {
        double mean_temp = 0.0;
        unsigned nreadings = 0;
        readings_stats(&mean_temp, &nreadings);
        write_state(iter, last_crc, mean_temp, rotations, now_sec() - start);
    }

    return 0;
}
