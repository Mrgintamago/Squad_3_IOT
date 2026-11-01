/*
 * iot_telemetry_sim.c
 *
 * Simulated IoT sensor node for OpenWrt (musl libc).
 * Reads simulated temperature/humidity, logs readings under /tmp,
 * computes simple statistics and checksums, sends UDP telemetry,
 * makes short-timeout TCP/HTTP attempts, and performs DNS lookups.
 * Runs for about RUN_SECONDS and exits with status 0.
 */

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

#define RUN_SECONDS           120
#define SLEEP_STEP            2
#define IO_TIMEOUT_SEC        2
#define CONNECT_TIMEOUT_SEC   2
#define ROTATE_BYTES          4096
#define MAX_SAMPLES           64
#define LINE_MAX_LEN          160

#define LOG_PATH              "/tmp/iot_readings.csv"
#define LOG_ROTATED           "/tmp/iot_readings.csv.1"
#define STATE_PATH            "/tmp/iot_state.cfg"

#define TELEMETRY_PORT        9001
#define HTTP_PORT             80
#define TCP_PROBE_PORT        8080

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

/* Low 32 bits of the variation seed 5a22717fb1aa, used to vary sensor data. */
static uint32_t rng_state = 0x717fb1aau;

static uint32_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}

static double rng_unit(void)
{
    return (double)(rng_next() & 0xFFFFFFu) / 16777216.0;
}

/* CRC-16/CCITT-FALSE over a buffer. */
static uint16_t crc16(const unsigned char *data, size_t len)
{
    uint16_t crc = 0xFFFF;
    size_t i;
    int bit;

    for (i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (bit = 0; bit < 8; bit++) {
            if (crc & 0x8000)
                crc = (uint16_t)((crc << 1) ^ 0x1021);
            else
                crc = (uint16_t)(crc << 1);
        }
    }
    return crc;
}

/* Simulated sensors: bounded random walk around typical indoor values. */
static double sim_temp = 21.0;
static double sim_hum  = 45.0;

static void read_sensors(double *temp, double *hum)
{
    sim_temp += (rng_unit() - 0.5) * 0.4;
    sim_hum  += (rng_unit() - 0.5) * 1.0;

    if (sim_temp < 15.0) sim_temp = 15.0;
    if (sim_temp > 35.0) sim_temp = 35.0;
    if (sim_hum < 30.0) sim_hum = 30.0;
    if (sim_hum > 70.0) sim_hum = 70.0;

    *temp = sim_temp;
    *hum = sim_hum;
}

static void append_reading(unsigned seq, double temp, double hum)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%u,%.2f,%.2f\n", seq, temp, hum);
    fclose(f);
}

/* Rotate the log when it grows past ROTATE_BYTES. Only touches /tmp. */
static void rotate_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) != 0)
        return;
    if (st.st_size <= ROTATE_BYTES)
        return;

    remove(LOG_ROTATED);
    rename(LOG_PATH, LOG_ROTATED);
}

/* Read the log back, compute mean/stddev of recent temperatures and a CRC. */
static void read_back_stats(double *mean, double *stddev, uint16_t *crc_out)
{
    static double temps[MAX_SAMPLES];
    char line[LINE_MAX_LEN];
    unsigned seq;
    double t, h;
    size_t total = 0, count, i;
    double sum = 0.0, var = 0.0;
    uint16_t crc_acc = 0;
    FILE *f;

    *mean = 0.0;
    *stddev = 0.0;
    *crc_out = 0;

    f = fopen(LOG_PATH, "r");
    if (!f)
        return;

    while (fgets(line, sizeof line, f)) {
        crc_acc ^= crc16((const unsigned char *)line, strlen(line));
        if (sscanf(line, "%u,%lf,%lf", &seq, &t, &h) == 3) {
            temps[total % MAX_SAMPLES] = t;
            total++;
        }
    }
    fclose(f);

    count = total < MAX_SAMPLES ? total : MAX_SAMPLES;
    if (count == 0) {
        *crc_out = crc_acc;
        return;
    }

    for (i = 0; i < count; i++)
        sum += temps[i];
    *mean = sum / (double)count;

    for (i = 0; i < count; i++)
        var += (temps[i] - *mean) * (temps[i] - *mean);
    *stddev = (count > 1) ? sqrt_approx(var / (double)(count - 1)) : 0.0;

    *crc_out = crc_acc;
}

static void write_state(unsigned seq, long elapsed, time_t start)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "seq=%u\nelapsed=%ld\nstart=%ld\n", seq, elapsed, (long)start);
    fclose(f);
}

static void set_io_timeouts(int fd, int secs)
{
    struct timeval tv;

    tv.tv_sec = secs;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Non-blocking connect with a bounded wait. Returns socket fd or -1. */
static int connect_timeout(const struct sockaddr *sa, socklen_t len, int secs)
{
    int fd, flags, rc, err = 0;
    socklen_t errlen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    set_io_timeouts(fd, secs);

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &errlen);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

/* Send a small HTTP GET and read back a little of the response. */
static int http_get(int fd, const char *host, const char *path)
{
    char req[256];
    char resp[256];
    int n, len;

    len = snprintf(req, sizeof req,
                   "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: owrt-sensor/1.0\r\n\r\n",
                   path, host);
    if (len <= 0 || (size_t)len >= sizeof req)
        return -1;

    if (send(fd, req, (size_t)len, 0) != len)
        return -1;

    n = (int)recv(fd, resp, sizeof resp - 1, 0);
    return n;
}

static void send_udp_telemetry(unsigned seq, double temp, double hum, uint16_t crc)
{
    int fd;
    size_t i;
    char payload[128];
    int len;
    struct sockaddr_in dst;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    set_io_timeouts(fd, IO_TIMEOUT_SEC);

    len = snprintf(payload, sizeof payload,
                   "OWRT-SIM seq=%u t=%.2f h=%.2f crc=%04x\n", seq, temp, hum, crc);

    for (i = 0; i < N_INTERNAL; i++) {
        memset(&dst, 0, sizeof dst);
        dst.sin_family = AF_INET;
        dst.sin_port = htons(TELEMETRY_PORT);
        if (inet_pton(AF_INET, internal_hosts[i], &dst.sin_addr) != 1)
            continue;
        sendto(fd, payload, (size_t)len, 0, (struct sockaddr *)&dst, sizeof dst);
    }

    close(fd);
}

static void tcp_probe_internal(void)
{
    size_t i;
    struct sockaddr_in dst;
    int fd;

    for (i = 0; i < N_INTERNAL; i++) {
        memset(&dst, 0, sizeof dst);
        dst.sin_family = AF_INET;
        dst.sin_port = htons(TCP_PROBE_PORT);
        if (inet_pton(AF_INET, internal_hosts[i], &dst.sin_addr) != 1)
            continue;

        fd = connect_timeout((struct sockaddr *)&dst, sizeof dst, CONNECT_TIMEOUT_SEC);
        if (fd >= 0)
            close(fd);
    }
}

static void http_internal(void)
{
    size_t i;
    struct sockaddr_in dst;
    int fd;

    for (i = 0; i < N_INTERNAL; i++) {
        memset(&dst, 0, sizeof dst);
        dst.sin_family = AF_INET;
        dst.sin_port = htons(HTTP_PORT);
        if (inet_pton(AF_INET, internal_hosts[i], &dst.sin_addr) != 1)
            continue;

        fd = connect_timeout((struct sockaddr *)&dst, sizeof dst, CONNECT_TIMEOUT_SEC);
        if (fd < 0)
            continue;

        http_get(fd, internal_hosts[i], "/status");
        close(fd);
    }
}

/* Resolve a name and perform an HTTP GET on port 80. Failures are ignored. */
static void lookup_and_fetch(const char *name)
{
    struct addrinfo hints, *res = NULL, *ai;
    int rc, fd;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(name, "80", &hints, &res);
    if (rc != 0 || res == NULL)
        return;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        struct sockaddr_in *sin = (struct sockaddr_in *)ai->ai_addr;
        if (sin->sin_family != AF_INET)
            continue;

        fd = connect_timeout(ai->ai_addr, ai->ai_addrlen, CONNECT_TIMEOUT_SEC);
        if (fd < 0)
            continue;

        http_get(fd, name, "/");
        close(fd);
        break;
    }

    freeaddrinfo(res);
}

static void external_lookups(void)
{
    size_t i;

    for (i = 0; i < N_EXTERNAL; i++)
        lookup_and_fetch(external_hosts[i]);
}

int main(void)
{
    time_t start = time(NULL);
    unsigned seq = 0;
    double temp, hum, mean, stddev;
    uint16_t crc;
    long elapsed, remaining;
    unsigned sleep_for;

    signal(SIGPIPE, SIG_IGN);

    for (;;) {
        elapsed = (long)(time(NULL) - start);
        if (elapsed >= RUN_SECONDS)
            break;

        seq++;

        /* Sensor sampling and local logging */
        read_sensors(&temp, &hum);
        append_reading(seq, temp, hum);

        /* Housekeeping on /tmp files */
        rotate_if_needed();
        read_back_stats(&mean, &stddev, &crc);
        write_state(seq, elapsed, start);

        /* Telemetry and CPU-side summary */
        printf("seq=%u t=%.2f h=%.2f mean=%.3f sd=%.3f crc=%04x\n",
               seq, temp, hum, mean, stddev, crc);
        fflush(stdout);

        send_udp_telemetry(seq, temp, hum, crc);
        tcp_probe_internal();
        http_internal();
        external_lookups();

        remaining = RUN_SECONDS - (long)(time(NULL) - start);
        if (remaining <= 0)
            break;

        sleep_for = (remaining < SLEEP_STEP) ? (unsigned)remaining : SLEEP_STEP;
        sleep(sleep_for);
    }

    return 0;
}
