#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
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

#define RUN_SECONDS      120
#define LOOP_SLEEP       5
#define NET_TIMEOUT_SEC  1
#define BATCH_MAX        8
#define MSG_MAX          160
#define READBACK_MAX     2048
#define ROTATE_BYTES     4096
#define HTTP_RECV_MAX    8192

#define LOG_PATH         "/tmp/iot_telemetry.log"
#define LOG_OLD_PATH     "/tmp/iot_telemetry.log.old"
#define STATE_PATH       "/tmp/iot_state.dat"

static char batch[BATCH_MAX][MSG_MAX];
static int batch_count = 0;
static double readings[32];
static unsigned long seq = 0;

/* Deterministic generator, seeded from the variation seed. */
static unsigned long long rng_state = 0x3227927f07beULL;

static unsigned int rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (unsigned int)(rng_state >> 33);
}

static unsigned long hash_bytes(const char *buf, size_t len)
{
    unsigned long h = 5381UL;
    size_t i;
    for (i = 0; i < len; i++) {
        h = ((h << 5) + h) ^ (unsigned char)buf[i];
    }
    return h;
}

static void set_socket_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int make_addr(const char *ip, unsigned short port, struct sockaddr_in *out)
{
    memset(out, 0, sizeof *out);
    out->sin_family = AF_INET;
    out->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &out->sin_addr) == 1 ? 0 : -1;
}

static int resolve_ipv4(const char *host, const char *port, struct sockaddr_in *out)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0 || res == NULL) {
        return -1;
    }
    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

/* Non-blocking connect with a bounded wait; returns a blocking fd or -1. */
static int tcp_connect_timeout(const struct sockaddr_in *addr)
{
    int fd, flags, rc, err;
    socklen_t elen;
    fd_set wfds;
    struct timeval tv;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)addr, sizeof *addr);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = NET_TIMEOUT_SEC;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }

        err = 0;
        elen = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    set_socket_timeouts(fd);
    return fd;
}

static void udp_send(const struct sockaddr_in *dst, const char *buf, size_t len)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return;
    }
    set_socket_timeouts(fd);
    sendto(fd, buf, len, 0, (const struct sockaddr *)dst, sizeof *dst);
    close(fd);
}

static long http_get(const struct sockaddr_in *addr, const char *host, const char *path)
{
    char req[256];
    char resp[512];
    long total = 0;
    ssize_t got;
    int n, fd;

    fd = tcp_connect_timeout(addr);
    if (fd < 0) {
        return -1;
    }

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.2\r\nConnection: close\r\n\r\n",
                 path, host);
    if (n > 0 && (size_t)n < sizeof req) {
        send(fd, req, (size_t)n, 0);
    }

    while ((got = recv(fd, resp, sizeof resp, 0)) > 0) {
        total += (long)got;
        if (total > HTTP_RECV_MAX) {
            break;
        }
    }

    close(fd);
    return total;
}

static void add_message(const char *topic, double value)
{
    if (batch_count >= BATCH_MAX) {
        return;
    }
    seq++;
    snprintf(batch[batch_count], MSG_MAX, "%s|temp=%.2f|seq=%lu", topic, value, seq);
    batch_count++;
}

static void generate_readings(void)
{
    int i;
    for (i = 0; i < 32; i++) {
        readings[i] = 18.0 + (double)(rng_next() % 1500) / 100.0;
    }
    add_message("sensors/room1/temperature", readings[0]);
    add_message("sensors/room2/temperature", readings[1]);
    add_message("sensors/hub/humidity", readings[2] * 2.0);
}

static void append_log(const char *payload, size_t len)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f) {
        return;
    }
    fwrite(payload, 1, len, f);
    fclose(f);
}

/* Reads back the tail of the log and returns a digest of it. */
static unsigned long readback_digest(void)
{
    char buf[READBACK_MAX];
    unsigned long digest = 0;
    size_t i, n;
    long size, off;
    unsigned long lines = 0;
    FILE *f = fopen(LOG_PATH, "r");

    if (!f) {
        return 0;
    }

    fseek(f, 0, SEEK_END);
    size = ftell(f);
    off = size > READBACK_MAX ? size - READBACK_MAX : 0;
    fseek(f, off, SEEK_SET);

    n = fread(buf, 1, sizeof buf - 1, f);
    buf[n] = '\0';
    fclose(f);

    for (i = 0; i < n; i++) {
        if (buf[i] == '\n') {
            lines++;
        }
    }

    digest = hash_bytes(buf, n) ^ lines;
    return digest;
}

static void rotate_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > ROTATE_BYTES) {
        unlink(LOG_OLD_PATH);
        rename(LOG_PATH, LOG_OLD_PATH);
    }
}

static void load_state(void)
{
    unsigned long saved = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (!f) {
        return;
    }
    if (fscanf(f, "seq=%lu", &saved) == 1) {
        seq = saved;
    }
    fclose(f);
}

static void write_state(int iter, unsigned long digest)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) {
        return;
    }
    fprintf(f, "seq=%lu\niter=%d\ndigest=%08lx\nrng=%llx\n",
            seq, iter, digest, rng_state);
    fclose(f);
}

/* Simple statistics over the readings: mean-based variance and median. */
static unsigned long cpu_work(void)
{
    double sorted[32];
    double sum = 0.0, var = 0.0, mean, median, d;
    int i, j;

    for (i = 0; i < 32; i++) {
        sorted[i] = readings[i];
        sum += readings[i];
    }
    mean = sum / 32.0;

    for (i = 0; i < 32; i++) {
        d = readings[i] - mean;
        var += d * d;
    }
    var /= 32.0;

    for (i = 1; i < 32; i++) {
        double key = sorted[i];
        j = i - 1;
        while (j >= 0 && sorted[j] > key) {
            sorted[j + 1] = sorted[j];
            j--;
        }
        sorted[j + 1] = key;
    }
    median = (sorted[15] + sorted[16]) / 2.0;

    return hash_bytes((const char *)&var, sizeof var)
         ^ hash_bytes((const char *)&median, sizeof median);
}

static void flush_batch(const struct sockaddr_in *udp_dst,
                        const struct sockaddr_in *mqtt_dst,
                        int send_tcp)
{
    char payload[BATCH_MAX * MSG_MAX + BATCH_MAX];
    size_t off = 0;
    int i, n, fd;

    for (i = 0; i < batch_count; i++) {
        n = snprintf(payload + off, sizeof payload - off, "%s\n", batch[i]);
        if (n < 0 || off + (size_t)n >= sizeof payload) {
            break;
        }
        off += (size_t)n;
    }

    if (off == 0) {
        batch_count = 0;
        return;
    }

    udp_send(udp_dst, payload, off);

    if (send_tcp && mqtt_dst) {
        fd = tcp_connect_timeout(mqtt_dst);
        if (fd >= 0) {
            send(fd, "PUBLISH\n", 8, 0);
            send(fd, payload, off, 0);
            close(fd);
        }
    }

    append_log(payload, off);
    batch_count = 0;
}

int main(void)
{
    static const char *ext_hosts[3] = {
        "www.google.com",
        "www.bing.com",
        "example.com"
    };

    struct sockaddr_in udp_dst, mqtt_dst, gateway_dst, ext_addr;
    time_t start;
    int iter = 0, i;
    unsigned long digest = 0;

    make_addr("172.50.0.1", 8125, &udp_dst);
    make_addr("172.50.0.2", 1883, &mqtt_dst);
    make_addr("192.168.1.1", 80, &gateway_dst);

    load_state();
    start = time(NULL);

    for (;;) {
        time_t elapsed = time(NULL) - start;
        if (elapsed >= RUN_SECONDS) {
            break;
        }

        iter++;

        generate_readings();

        if (batch_count >= BATCH_MAX || iter % 3 == 0) {
            flush_batch(&udp_dst, &mqtt_dst, iter % 2 == 0);
        }

        if (iter % 2 == 1) {
            http_get(&gateway_dst, "192.168.1.1", "/status");
        }

        if (iter % 4 == 0) {
            for (i = 0; i < 3; i++) {
                if (resolve_ipv4(ext_hosts[i], "80", &ext_addr) == 0) {
                    http_get(&ext_addr, ext_hosts[i], "/");
                }
            }
        }

        digest = cpu_work() ^ readback_digest();

        rotate_if_needed();
        if (iter % 10 == 0) {
            unlink(LOG_OLD_PATH);
        }

        write_state(iter, digest);

        elapsed = time(NULL) - start;
        if (elapsed >= RUN_SECONDS) {
            break;
        }
        {
            time_t left = RUN_SECONDS - elapsed;
            sleep(left < LOOP_SLEEP ? (unsigned int)left : (unsigned int)LOOP_SLEEP);
        }
    }

    flush_batch(&udp_dst, &mqtt_dst, 1);
    digest ^= readback_digest();
    write_state(iter, digest);

    return 0;
}
