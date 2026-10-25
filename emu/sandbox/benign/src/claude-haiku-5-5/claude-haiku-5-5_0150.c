/*
 * iot_telemetry_node.c - simulated environmental sensor node for OpenWrt (musl).
 * Samples simulated temperature/humidity, stores readings under /tmp,
 * sends telemetry to the configured collectors, and exits after ~120 seconds.
 */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <signal.h>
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

#define RUN_SECONDS     120
#define IO_TIMEOUT_SEC  2
#define UDP_PORT        5683
#define TCP_PORT        8080
#define HTTP_PORT       80
#define ROTATE_BYTES    4096
#define READBACK_BYTES  8192
#define DEVICE_ID       "node-7"
#define SEED_TEXT       "be3449c2b395"

#define LOG_PATH        "/tmp/iot_telemetry.log"
#define READINGS_PATH   "/tmp/iot_readings.csv"
#define STATE_PATH      "/tmp/iot_state.cfg"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    double temperature;
    double humidity;
} sensor_t;

typedef struct {
    unsigned long count;
    double mean_t;
    double m2_t;
    double mean_h;
} stats_t;

static uint32_t rng_state = 1;

static uint32_t rng_next(void)
{
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static double rng_unit(void)
{
    return (double)(rng_next() & 0xFFFFFFu) / 16777216.0;
}

static uint32_t hash_text(const char *s)
{
    uint32_t h = 2166136261u;
    for (; *s; ++s) {
        h ^= (unsigned char)*s;
        h *= 16777619u;
    }
    return h ? h : 1u;
}

static void on_alarm(int sig)
{
    (void)sig;
}

static void sensor_sample(sensor_t *s)
{
    s->temperature += (rng_unit() - 0.5) * 0.6;
    s->humidity += (rng_unit() - 0.5) * 2.0;
    if (s->temperature < -10.0) s->temperature = -10.0;
    if (s->temperature > 50.0) s->temperature = 50.0;
    if (s->humidity < 5.0) s->humidity = 5.0;
    if (s->humidity > 100.0) s->humidity = 100.0;
}

static uint16_t fletcher16(const unsigned char *data, size_t len)
{
    uint32_t s1 = 0, s2 = 0;
    for (size_t i = 0; i < len; i++) {
        s1 = (s1 + data[i]) % 255u;
        s2 = (s2 + s1) % 255u;
    }
    return (uint16_t)((s2 << 8) | s1);
}

static void stats_add(stats_t *st, const sensor_t *s)
{
    st->count++;
    double dt = s->temperature - st->mean_t;
    st->mean_t += dt / (double)st->count;
    st->m2_t += dt * (s->temperature - st->mean_t);
    st->mean_h += (s->humidity - st->mean_h) / (double)st->count;
}

static int build_packet(char *buf, size_t cap, const sensor_t *s, unsigned seq)
{
    char body[160];
    int blen = snprintf(body, sizeof body,
                        "{\"dev\":\"%s\",\"seq\":%u,\"t\":%.2f,\"h\":%.2f}",
                        DEVICE_ID, seq, s->temperature, s->humidity);
    if (blen < 0 || (size_t)blen >= sizeof body)
        return -1;
    uint16_t crc = fletcher16((const unsigned char *)body, (size_t)blen);
    return snprintf(buf, cap, "%s|crc=%04x\n", body, crc);
}

static int make_addr(const char *ip, unsigned short port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static void udp_send(const char *ip, const char *msg, size_t len)
{
    struct sockaddr_in sa;
    if (make_addr(ip, UDP_PORT, &sa) != 0)
        return;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    sendto(fd, msg, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static int connect_timeout(const struct sockaddr_in *sa, int secs)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        return -1;
    }

    int rc = connect(fd, (const struct sockaddr *)sa, sizeof *sa);
    if (rc < 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { secs, 0 };
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t elen = sizeof err;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

static size_t read_with_timeout(int fd, char *buf, size_t cap, int secs)
{
    size_t total = 0;
    while (total + 1 < cap) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(fd, &rfds);
        struct timeval tv = { secs, 0 };
        if (select(fd + 1, &rfds, NULL, NULL, &tv) <= 0)
            break;
        ssize_t n = recv(fd, buf + total, cap - total - 1, 0);
        if (n <= 0)
            break;
        total += (size_t)n;
    }
    buf[total] = '\0';
    return total;
}

static void http_fetch(const struct sockaddr_in *sa, const char *request,
                       char *reply, size_t cap)
{
    reply[0] = '\0';
    int fd = connect_timeout(sa, IO_TIMEOUT_SEC);
    if (fd < 0)
        return;
    if (send(fd, request, strlen(request), 0) >= 0)
        read_with_timeout(fd, reply, cap, IO_TIMEOUT_SEC);
    close(fd);
}

static void tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    if (make_addr(ip, port, &sa) != 0)
        return;
    int fd = connect_timeout(&sa, IO_TIMEOUT_SEC);
    if (fd >= 0)
        close(fd);
}

static int resolve_ipv4(const char *name, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    alarm(IO_TIMEOUT_SEC + 1);
    int rc = getaddrinfo(name, NULL, &hints, &res);
    alarm(0);

    if (rc != 0 || res == NULL) {
        if (res)
            freeaddrinfo(res);
        return -1;
    }
    memcpy(out, res->ai_addr, sizeof *out);
    out->sin_port = htons(HTTP_PORT);
    freeaddrinfo(res);
    return 0;
}

static void append_file(const char *path, const char *data, size_t len)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0)
        return;
    write(fd, data, len);
    close(fd);
}

static void rotate_if_needed(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size < ROTATE_BYTES)
        return;
    char old[128];
    snprintf(old, sizeof old, "%s.1", path);
    unlink(old);
    rename(path, old);
}

static size_t readback_summary(const char *path, double *tmin, double *tmax,
                               uint16_t *digest)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;

    char *buf = malloc(READBACK_BYTES);
    if (!buf) {
        fclose(f);
        return 0;
    }
    size_t n = fread(buf, 1, READBACK_BYTES - 1, f);
    buf[n] = '\0';
    fclose(f);

    *digest = fletcher16((const unsigned char *)buf, n);

    size_t parsed = 0;
    *tmin = 1e9;
    *tmax = -1e9;

    char *save = NULL;
    for (char *line = strtok_r(buf, "\n", &save); line != NULL;
         line = strtok_r(NULL, "\n", &save)) {
        unsigned seq;
        double t, h;
        if (sscanf(line, "%u,%lf,%lf", &seq, &t, &h) == 3) {
            parsed++;
            if (t < *tmin) *tmin = t;
            if (t > *tmax) *tmax = t;
        }
    }

    free(buf);
    return parsed;
}

static void save_state(unsigned iter, const sensor_t *s)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iter=%u\ntemp=%.3f\nhum=%.3f\n", iter, s->temperature, s->humidity);
    fclose(f);
}

static int load_state(unsigned *iter, sensor_t *s)
{
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return -1;
    int ok = fscanf(f, "iter=%u\ntemp=%lf\nhum=%lf", iter, &s->temperature, &s->humidity);
    fclose(f);
    return ok == 3 ? 0 : -1;
}

int main(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_alarm;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGALRM, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    rng_state = hash_text(SEED_TEXT);

    sensor_t sensor = { 22.0, 45.0 };
    unsigned iter = 0;
    (void)load_state(&iter, &sensor);

    stats_t stats;
    memset(&stats, 0, sizeof stats);

    unsigned http_ok = 0;
    time_t start = time(NULL);

    char packet[256];
    char line[160];
    char request[320];
    char reply[512];

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        iter++;
        sensor_sample(&sensor);
        stats_add(&stats, &sensor);

        /* UDP telemetry to the internal collectors */
        int plen = build_packet(packet, sizeof packet, &sensor, iter);
        if (plen > 0 && (size_t)plen < sizeof packet) {
            for (size_t i = 0; i < N_INTERNAL; i++)
                udp_send(internal_hosts[i], packet, (size_t)plen);
            append_file(LOG_PATH, packet, (size_t)plen);
        }

        /* Local CSV reading */
        int llen = snprintf(line, sizeof line, "%u,%.2f,%.2f\n",
                            iter, sensor.temperature, sensor.humidity);
        if (llen > 0 && (size_t)llen < sizeof line)
            append_file(READINGS_PATH, line, (size_t)llen);

        /* Internal HTTP request and TCP connection attempt */
        size_t hi = iter % N_INTERNAL;
        struct sockaddr_in in_addr;
        if (make_addr(internal_hosts[hi], HTTP_PORT, &in_addr) == 0) {
            snprintf(request, sizeof request,
                     "GET /telemetry?dev=%s&seq=%u HTTP/1.0\r\n"
                     "Host: %s\r\nConnection: close\r\n\r\n",
                     DEVICE_ID, iter, internal_hosts[hi]);
            http_fetch(&in_addr, request, reply, sizeof reply);
            int code = 0;
            if (sscanf(reply, "HTTP/%*d.%*d %d", &code) == 1 && code == 200)
                http_ok++;
        }
        tcp_probe(internal_hosts[(hi + 1) % N_INTERNAL], TCP_PORT);

        /* External hosts: DNS lookup then HTTP GET on port 80 */
        const char *ext_name = external_hosts[iter % N_EXTERNAL];
        struct sockaddr_in ext_addr;
        if (resolve_ipv4(ext_name, &ext_addr) == 0) {
            snprintf(request, sizeof request,
                     "GET / HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: %s\r\nConnection: close\r\n\r\n",
                     ext_name, DEVICE_ID);
            http_fetch(&ext_addr, request, reply, sizeof reply);
        }

        /* Disk housekeeping: rotate, read back, summarize */
        rotate_if_needed(LOG_PATH);
        rotate_if_needed(READINGS_PATH);

        if (iter % 4 == 0) {
            double tmin, tmax;
            uint16_t digest = 0;
            size_t n = readback_summary(READINGS_PATH, &tmin, &tmax, &digest);
            double var = stats.count > 1 ? stats.m2_t / (double)(stats.count - 1) : 0.0;
            int slen = snprintf(line, sizeof line,
                                "summary n=%zu min=%.2f max=%.2f var=%.4f crc=%04x ok=%u\n",
                                n, n ? tmin : 0.0, n ? tmax : 0.0, var, digest, http_ok);
            if (slen > 0 && (size_t)slen < sizeof line)
                append_file(LOG_PATH, line, (size_t)slen);
        }

        if (iter % 5 == 0)
            save_state(iter, &sensor);

        if (iter % 9 == 0)
            unlink(LOG_PATH ".1");

        /* Sleep between iterations, bounded by the total run time */
        long elapsed = (long)difftime(time(NULL), start);
        long remaining = RUN_SECONDS - elapsed;
        if (remaining <= 0)
            break;
        unsigned pause = 2u + (rng_next() % 3u);
        if (pause > (unsigned)remaining)
            pause = (unsigned)remaining;
        sleep(pause);
    }

    save_state(iter, &sensor);
    return 0;
}
