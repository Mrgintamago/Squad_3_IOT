#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>

#define RUN_SECONDS      120
#define LOOP_SLEEP_SEC   2
#define IO_TIMEOUT_MS    1500
#define CONNECT_TIMEOUT  2000
#define HB_MAX_MISSED    3
#define READINGS_N       64
#define LOG_PATH         "/tmp/iot_telemetry.log"
#define LOG_BACKUP       "/tmp/iot_telemetry.log.1"
#define READINGS_PATH    "/tmp/iot_readings.dat"
#define STATE_PATH       "/tmp/iot_state.cfg"
#define LOG_ROTATE_BYTES 4096L

static const char *CONTROLLER_IP = "172.50.0.1";
static const int   CONTROLLER_PORT = 5005;
static const char *TELEMETRY_IP = "172.50.0.2";
static const int   TELEMETRY_PORT = 5140;
static const int   TCP_PROBE_PORT = 8080;
static const char *LAN_GATEWAY_IP = "192.168.1.1";

static const char *EXTERNAL_HOSTS[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define EXTERNAL_COUNT (sizeof(EXTERNAL_HOSTS) / sizeof(EXTERNAL_HOSTS[0]))

static unsigned int g_seq = 0;
static unsigned int g_missed = 0;
static unsigned long g_rng = 0x0346353dUL;

/* ---------- small helpers ---------- */

static unsigned long next_rand(void)
{
    g_rng = (g_rng * 1103515245UL + 12345UL) & 0x7fffffffUL;
    return g_rng;
}

static void set_io_timeout(int fd, int ms)
{
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

/* Connect with a bounded wait; returns 0 on success, -1 on failure. */
static int connect_with_timeout(int fd, const struct sockaddr *sa,
                                socklen_t len, int ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;
    int err = 0;
    socklen_t elen = sizeof(err);
    fd_set wfds;
    struct timeval tv;

    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, len);
    if (rc < 0) {
        if (errno != EINPROGRESS)
            goto fail;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0)
            goto fail;

        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0)
            goto fail;
    }

    fcntl(fd, F_SETFL, flags);
    return 0;

fail:
    fcntl(fd, F_SETFL, flags);
    return -1;
}

/* ---------- heartbeat ---------- */

static void send_heartbeat(void)
{
    int fd;
    struct sockaddr_in dst;
    char payload[96];
    char reply[128];
    ssize_t n;
    unsigned int echoed = 0;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    set_io_timeout(fd, 500);

    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(CONTROLLER_PORT);
    inet_pton(AF_INET, CONTROLLER_IP, &dst.sin_addr);

    g_seq++;
    snprintf(payload, sizeof(payload), "HB seq=%u ts=%ld", g_seq, (long)time(NULL));

    if (sendto(fd, payload, strlen(payload), 0,
               (struct sockaddr *)&dst, sizeof(dst)) < 0) {
        g_missed++;
        close(fd);
        return;
    }

    n = recv(fd, reply, sizeof(reply) - 1, 0);
    if (n > 0) {
        reply[n] = '\0';
        if (sscanf(reply, "ACK seq=%u", &echoed) == 1 && echoed == g_seq)
            g_missed = 0;
        else
            g_missed++;
    } else {
        g_missed++;
    }

    close(fd);
}

/* ---------- internal telemetry / probes ---------- */

static void send_udp_telemetry(const char *line)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in dst;

    if (fd < 0)
        return;

    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(TELEMETRY_PORT);
    inet_pton(AF_INET, TELEMETRY_IP, &dst.sin_addr);

    sendto(fd, line, strlen(line), 0, (struct sockaddr *)&dst, sizeof(dst));
    close(fd);
}

static void tcp_probe(const char *ip, int port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in dst;

    if (fd < 0)
        return;

    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(port);
    inet_pton(AF_INET, ip, &dst.sin_addr);

    connect_with_timeout(fd, (struct sockaddr *)&dst, sizeof(dst), CONNECT_TIMEOUT);
    close(fd);
}

/* Sends an HTTP GET over an already-resolved IPv4 address. Returns bytes read. */
static long http_get_addr(const struct sockaddr_in *dst, const char *host,
                          const char *path)
{
    int fd;
    char req[256];
    char buf[256];
    long total = 0;
    ssize_t n;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    set_io_timeout(fd, IO_TIMEOUT_MS);

    if (connect_with_timeout(fd, (const struct sockaddr *)dst,
                             sizeof(*dst), CONNECT_TIMEOUT) < 0) {
        close(fd);
        return -1;
    }

    snprintf(req, sizeof(req),
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);

    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    while ((n = recv(fd, buf, sizeof(buf), 0)) > 0 && total < 4096)
        total += n;

    close(fd);
    return total;
}

static void http_get_lan(void)
{
    struct sockaddr_in dst;

    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(80);
    inet_pton(AF_INET, LAN_GATEWAY_IP, &dst.sin_addr);

    http_get_addr(&dst, LAN_GATEWAY_IP, "/api/status");
}

/* Resolves a hostname with DNS, then performs an HTTP GET on port 80. */
static long resolve_and_get(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *ai;
    long result = -1;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return -1;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        if (ai->ai_family != AF_INET)
            continue;
        result = http_get_addr((const struct sockaddr_in *)ai->ai_addr,
                               host, "/");
        if (result >= 0)
            break;
    }

    freeaddrinfo(res);
    return result;
}

/* ---------- CPU work ---------- */

static unsigned int crc16_ccitt(const unsigned char *data, size_t len)
{
    unsigned int crc = 0xFFFF;
    size_t i;
    int bit;

    for (i = 0; i < len; i++) {
        crc ^= (unsigned int)data[i] << 8;
        for (bit = 0; bit < 8; bit++) {
            if (crc & 0x8000)
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF;
            else
                crc = (crc << 1) & 0xFFFF;
        }
    }
    return crc;
}

static void compute_stats(const double *v, size_t n,
                          double *mean, double *variance)
{
    double sum = 0.0, sq = 0.0;
    size_t i;

    for (i = 0; i < n; i++)
        sum += v[i];
    *mean = sum / (double)n;

    for (i = 0; i < n; i++) {
        double d = v[i] - *mean;
        sq += d * d;
    }
    *variance = sq / (double)n;
}

/* ---------- file activity under /tmp ---------- */

static void append_log(const char *line)
{
    FILE *fp = fopen(LOG_PATH, "a");
    if (!fp)
        return;
    fprintf(fp, "%s\n", line);
    fclose(fp);
}

static void rotate_log_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) != 0)
        return;
    if ((long)st.st_size < LOG_ROTATE_BYTES)
        return;

    remove(LOG_BACKUP);
    rename(LOG_PATH, LOG_BACKUP);
}

static void write_and_read_readings(void)
{
    double values[READINGS_N];
    double readback[READINGS_N];
    size_t count = 0;
    size_t i;
    FILE *fp;
    double mean, variance;
    unsigned char raw[READINGS_N * sizeof(double)];
    unsigned int crc;

    for (i = 0; i < READINGS_N; i++)
        values[i] = 20.0 + (double)(next_rand() % 1000) / 100.0;

    fp = fopen(READINGS_PATH, "w");
    if (fp) {
        for (i = 0; i < READINGS_N; i++)
            fprintf(fp, "%.2f\n", values[i]);
        fclose(fp);
    }

    fp = fopen(READINGS_PATH, "r");
    if (fp) {
        while (count < READINGS_N && fscanf(fp, "%lf", &readback[count]) == 1)
            count++;
        fclose(fp);
    }

    if (count == 0)
        return;

    compute_stats(readback, count, &mean, &variance);

    memcpy(raw, readback, count * sizeof(double) < sizeof(raw)
                              ? count * sizeof(double) : sizeof(raw));
    crc = crc16_ccitt(raw, count * sizeof(double));

    {
        char line[160];
        snprintf(line, sizeof(line),
                 "stats seq=%u n=%lu mean=%.3f var=%.3f crc=%04X",
                 g_seq, (unsigned long)count, mean, variance, crc);
        append_log(line);
    }
}

static void save_state(void)
{
    FILE *fp = fopen(STATE_PATH, "w");
    if (!fp)
        return;
    fprintf(fp, "last_seq=%u\nmissed=%u\n", g_seq, g_missed);
    fclose(fp);
}

static void load_state(void)
{
    FILE *fp = fopen(STATE_PATH, "r");
    unsigned int seq = 0, missed = 0;

    if (!fp)
        return;
    if (fscanf(fp, "last_seq=%u\nmissed=%u", &seq, &missed) == 2) {
        g_seq = seq;
        g_missed = missed;
    }
    fclose(fp);
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    size_t i;
    unsigned int iteration = 0;

    load_state();

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        char line[160];

        iteration++;

        send_heartbeat();

        snprintf(line, sizeof(line), "telemetry seq=%u missed=%u t=%ld",
                 g_seq, g_missed, (long)time(NULL));
        send_udp_telemetry(line);

        tcp_probe(TELEMETRY_IP, TCP_PROBE_PORT);
        http_get_lan();

        for (i = 0; i < EXTERNAL_COUNT; i++)
            resolve_and_get(EXTERNAL_HOSTS[i]);

        append_log(line);
        write_and_read_readings();
        rotate_log_if_needed();

        if (iteration % 5 == 0)
            save_state();

        if (difftime(time(NULL), start) >= RUN_SECONDS)
            break;

        sleep(LOOP_SLEEP_SEC);
    }

    save_state();
    return 0;
}
