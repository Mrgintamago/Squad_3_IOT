#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdarg.h>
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
#define SEED_HEX          "aa9aaddf0787"
#define LOG_PATH          "/tmp/iot_device.log"
#define LOG_ROTATED_PATH  "/tmp/iot_device.log.1"
#define READINGS_PATH     "/tmp/iot_readings.csv"
#define STATE_PATH        "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES  (48 * 1024)
#define SYNC_CHUNK        1024
#define SYNC_EVERY        5
#define SAMPLES           32
#define READINGS_MAX      400
#define NET_TIMEOUT_SEC   1
#define TELEMETRY_PORT    9100
#define SYNC_PORT         8080
#define HTTP_PORT         80
#define RESP_BUF          512

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static uint32_t rng_state = 0x9E3779B9u;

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
    return (double)rng_next() / 4294967296.0;
}

static uint32_t crc32_update(uint32_t crc, const unsigned char *data, size_t len)
{
    size_t i;
    int k;

    crc = ~crc;
    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (k = 0; k < 8; k++) {
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
        }
    }
    return ~crc;
}

static void device_log(const char *fmt, ...)
{
    FILE *f;
    va_list ap;
    time_t now;
    struct tm tmv;
    char ts[32];

    f = fopen(LOG_PATH, "a");
    if (!f) {
        return;
    }

    now = time(NULL);
    gmtime_r(&now, &tmv);
    strftime(ts, sizeof(ts), "%Y-%m-%dT%H:%M:%SZ", &tmv);

    fprintf(f, "[%s] ", ts);
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static void set_socket_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

/* Non-blocking connect bounded by NET_TIMEOUT_SEC. Returns fd or -1. */
static int tcp_connect_ip(const char *ip, int port)
{
    struct sockaddr_in addr;
    fd_set wfds;
    struct timeval tv;
    socklen_t elen = sizeof(int);
    int fd, flags, rc, err = 0;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &addr.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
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

static int udp_send_ip(const char *ip, int port, const void *buf, size_t len)
{
    struct sockaddr_in addr;
    ssize_t n;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return -1;
    }
    set_socket_timeouts(fd);

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &addr.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    n = sendto(fd, buf, len, 0, (struct sockaddr *)&addr, sizeof(addr));
    close(fd);
    return (n == (ssize_t)len) ? 0 : -1;
}

static int resolve_ipv4(const char *host, char *out, size_t outlen)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;
    int rc;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, NULL, &hints, &res);
    if (rc != 0 || res == NULL) {
        if (res) {
            freeaddrinfo(res);
        }
        return -1;
    }

    sin = (struct sockaddr_in *)res->ai_addr;
    if (!inet_ntop(AF_INET, &sin->sin_addr, out, (socklen_t)outlen)) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

/* Sends a simple HTTP/1.0 request and returns the status code, or -1. */
static int http_request(const char *ip, int port, const char *host,
                        const char *method, const char *path,
                        const char *body, size_t body_len)
{
    char req[768];
    char resp[RESP_BUF];
    int fd, hlen, status = -1;
    ssize_t n;
    size_t total = 0;

    fd = tcp_connect_ip(ip, port);
    if (fd < 0) {
        return -1;
    }

    if (body) {
        hlen = snprintf(req, sizeof(req),
                        "%s %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
                        "Content-Type: text/plain\r\nContent-Length: %lu\r\n"
                        "Connection: close\r\n\r\n",
                        method, path, host, (unsigned long)body_len);
    } else {
        hlen = snprintf(req, sizeof(req),
                        "%s %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
                        "Connection: close\r\n\r\n",
                        method, path, host);
    }
    if (hlen < 0 || (size_t)hlen >= sizeof(req)) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)hlen, 0) != hlen) {
        close(fd);
        return -1;
    }
    if (body && body_len > 0) {
        if (send(fd, body, body_len, 0) != (ssize_t)body_len) {
            close(fd);
            return -1;
        }
    }

    while (total < sizeof(resp) - 1) {
        n = recv(fd, resp + total, sizeof(resp) - 1 - total, 0);
        if (n <= 0) {
            break;
        }
        total += (size_t)n;
    }
    resp[total] = '\0';
    close(fd);

    if (total > 0) {
        sscanf(resp, "HTTP/%*d.%*d %d", &status);
    }
    return status;
}

static void write_state(int iteration, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f) {
        return;
    }
    fprintf(f, "iteration=%d\nlast_crc=%08lx\nseed=%s\n",
            iteration, (unsigned long)crc, SEED_HEX);
    fclose(f);
}

static int load_state(int *iteration)
{
    FILE *f = fopen(STATE_PATH, "r");
    int it;

    if (!f) {
        return -1;
    }
    if (fscanf(f, "iteration=%d", &it) == 1) {
        *iteration = it;
    }
    fclose(f);
    return 0;
}

static void rotate_log_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_ROTATED_PATH);
        rename(LOG_PATH, LOG_ROTATED_PATH);
        device_log("log rotated");
    }
}

/* CPU-bound filter and checksum pass over a scratch buffer. */
static uint32_t cpu_work(void)
{
    static unsigned char buf[4096];
    uint32_t crc = 0;
    unsigned int acc;
    int round, i;

    for (i = 0; i < (int)sizeof(buf); i++) {
        buf[i] = (unsigned char)rng_next();
    }

    for (round = 0; round < 8; round++) {
        acc = 0;
        for (i = 0; i < (int)sizeof(buf); i++) {
            acc = (acc * 7u + buf[i]) & 0xFFFFu;
            buf[i] = (unsigned char)(acc >> 4);
        }
        crc = crc32_update(crc, buf, sizeof(buf));
    }
    return crc;
}

/* Generates sensor samples, computes statistics, appends them to the readings file. */
static uint32_t sensor_cycle(void)
{
    double temp[SAMPLES], hum[SAMPLES];
    double tmin, tmax, tsum = 0.0, tsq = 0.0, mean, var;
    time_t ts = time(NULL);
    FILE *f;
    uint32_t crc;
    int i;

    for (i = 0; i < SAMPLES; i++) {
        temp[i] = 18.0 + 10.0 * rng_unit();
        hum[i] = 30.0 + 50.0 * rng_unit();
    }

    tmin = tmax = temp[0];
    for (i = 0; i < SAMPLES; i++) {
        if (temp[i] < tmin) tmin = temp[i];
        if (temp[i] > tmax) tmax = temp[i];
        tsum += temp[i];
        tsq += temp[i] * temp[i];
    }
    mean = tsum / SAMPLES;
    var = tsq / SAMPLES - mean * mean;

    f = fopen(READINGS_PATH, "a");
    if (f) {
        for (i = 0; i < SAMPLES; i++) {
            fprintf(f, "%ld,%.2f,%.2f\n", (long)ts, temp[i], hum[i]);
        }
        fclose(f);
    }

    crc = crc32_update(cpu_work(), (const unsigned char *)temp, sizeof(temp));

    device_log("sensor mean=%.2f min=%.2f max=%.2f var=%.3f crc=%08lx",
               mean, tmin, tmax, var, (unsigned long)crc);
    return crc;
}

/* Reads the readings file back, checks it, and rotates it when it grows large. */
static void verify_readings(void)
{
    char line[128];
    FILE *f = fopen(READINGS_PATH, "r");
    long ts, lines = 0;
    double t, h, sum = 0.0;

    if (!f) {
        return;
    }
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "%ld,%lf,%lf", &ts, &t, &h) == 3) {
            sum += t;
            lines++;
        }
    }
    fclose(f);

    if (lines > 0) {
        device_log("readback lines=%ld avg_temp=%.2f", lines, sum / (double)lines);
    }
    if (lines > READINGS_MAX) {
        remove(READINGS_PATH);
        device_log("readings file rotated");
    }
}

static void send_telemetry(int iteration, uint32_t crc)
{
    char pkt[128];
    int len, i;

    for (i = 0; i < 2; i++) {
        len = snprintf(pkt, sizeof(pkt), "TLM dev=%s seq=%d crc=%08lx\n",
                       SEED_HEX, iteration, (unsigned long)crc);
        if (len > 0) {
            udp_send_ip(internal_hosts[i], TELEMETRY_PORT, pkt, (size_t)len);
        }
    }
}

static void probe_internal(void)
{
    int fd;

    fd = tcp_connect_ip(internal_hosts[1], TELEMETRY_PORT);
    if (fd >= 0) {
        close(fd);
    }

    http_request(internal_hosts[2], HTTP_PORT, internal_hosts[2],
                 "GET", "/status", NULL, 0);
}

static void external_checks(int iteration)
{
    char ip[INET_ADDRSTRLEN];
    char path[64];
    int i;

    for (i = 0; i < 3; i++) {
        if (resolve_ipv4(external_hosts[i], ip, sizeof(ip)) == 0) {
            snprintf(path, sizeof(path), "/?d=%d", iteration);
            http_request(ip, HTTP_PORT, external_hosts[i], "GET", path, NULL, 0);
        }
    }
}

static void sync_log_to_server(void)
{
    FILE *f;
    long size;
    size_t take, got;
    char *buf;

    f = fopen(LOG_PATH, "rb");
    if (!f) {
        return;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    if (size <= 0) {
        fclose(f);
        return;
    }

    take = (size > (long)SYNC_CHUNK) ? SYNC_CHUNK : (size_t)size;
    fseek(f, size - (long)take, SEEK_SET);

    buf = malloc(take + 1);
    if (!buf) {
        fclose(f);
        return;
    }
    got = fread(buf, 1, take, f);
    buf[got] = '\0';
    fclose(f);

    http_request(internal_hosts[0], SYNC_PORT, internal_hosts[0],
                 "POST", "/sync", buf, got);
    free(buf);
}

static void idle_sleep(time_t start)
{
    long remaining = RUN_SECONDS - (long)(time(NULL) - start);
    unsigned int s;

    if (remaining <= 0) {
        return;
    }
    s = 2u + (rng_next() % 2u);
    if ((long)s > remaining) {
        s = (unsigned int)remaining;
    }
    sleep(s);
}

int main(void)
{
    time_t start;
    int iteration = 0;
    uint32_t crc = 0;

    signal(SIGPIPE, SIG_IGN);

    rng_state = (uint32_t)strtoul(SEED_HEX, NULL, 16);
    if (rng_state == 0) {
        rng_state = 0x9E3779B9u;
    }

    load_state(&iteration);
    start = time(NULL);
    device_log("boot seed=%s resume_iteration=%d", SEED_HEX, iteration);

    while (time(NULL) - start < RUN_SECONDS) {
        iteration++;

        rotate_log_if_needed();
        crc = sensor_cycle();
        verify_readings();
        send_telemetry(iteration, crc);
        probe_internal();
        external_checks(iteration);

        if (iteration % SYNC_EVERY == 0) {
            sync_log_to_server();
        }

        write_state(iteration, crc);
        idle_sleep(start);
    }

    device_log("shutdown after %d iterations", iteration);
    write_state(iteration, crc);
    return 0;
}
