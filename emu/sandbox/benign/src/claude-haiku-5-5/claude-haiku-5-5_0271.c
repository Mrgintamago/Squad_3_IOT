#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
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
#define LOOP_SLEEP_SEC    5
#define IO_TIMEOUT_SEC    2
#define TELEMETRY_PORT    9999
#define PROBE_PORT        8080
#define SYNC_HOST         "172.50.0.2"
#define STATUS_HOST       "192.168.1.1"
#define LOG_PATH          "/tmp/iot_device.log"
#define LOG_ROTATE_PATH   "/tmp/iot_device.log.1"
#define STATE_PATH        "/tmp/iot_state.dat"
#define READINGS_PATH     "/tmp/iot_readings.csv"
#define LOG_MAX_BYTES     4096
#define READINGS_MAX_LINES 200

static const char *internal_hosts[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};

static unsigned int lcg_state = 1;

static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static double next_reading(void)
{
    lcg_state = lcg_state * 1103515245u + 12345u;
    return 20.0 + ((lcg_state >> 16) & 0x7FFF) / 1000.0;
}

static void log_msg(const char *msg)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%ld %s\n", (long)time(NULL), msg);
    fclose(f);
}

static void rotate_log_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_MAX_BYTES) {
        remove(LOG_ROTATE_PATH);
        rename(LOG_PATH, LOG_ROTATE_PATH);
        log_msg("log rotated");
    }
}

static void load_state(unsigned int *round)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned int v = 0;
    if (!f)
        return;
    if (fscanf(f, "%u", &v) == 1)
        *round = v;
    fclose(f);
}

static void save_state(unsigned int round)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "%u\n", round);
    fclose(f);
}

static void send_udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static int tcp_connect_timeout(const char *ip, int port, int timeout_sec)
{
    struct sockaddr_in sa;
    int ok = -1;
    int flags;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) == 0) {
        ok = 0;
    } else if (errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0) {
            int err = 0;
            socklen_t el = sizeof err;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            ok = (err == 0) ? 0 : -1;
        }
    }

    close(fd);
    return ok;
}

static int http_request(const char *host, const char *method, const char *path,
                        const char *body, size_t body_len)
{
    struct addrinfo hints, *res = NULL;
    struct timeval tv;
    char resp[128];
    char *req;
    size_t cap;
    int hl;
    ssize_t n;
    int fd;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return -1;

    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        freeaddrinfo(res);
        return -1;
    }

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

    if (connect(fd, res->ai_addr, res->ai_addrlen) != 0) {
        freeaddrinfo(res);
        close(fd);
        return -1;
    }
    freeaddrinfo(res);

    cap = body_len + 512;
    req = malloc(cap);
    if (!req) {
        close(fd);
        return -1;
    }

    hl = snprintf(req, cap,
                  "%s %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-device/1.0\r\n"
                  "Connection: close\r\n",
                  method, path, host);
    if (body && body_len > 0)
        hl += snprintf(req + hl, cap - hl,
                       "Content-Type: text/plain\r\nContent-Length: %lu\r\n",
                       (unsigned long)body_len);
    hl += snprintf(req + hl, cap - hl, "\r\n");

    send(fd, req, (size_t)hl, 0);
    if (body && body_len > 0)
        send(fd, body, body_len, 0);
    free(req);

    n = recv(fd, resp, sizeof resp - 1, 0);
    close(fd);

    rc = (n >= 5 && strncmp(resp, "HTTP/", 5) == 0) ? 0 : -1;
    return rc;
}

static void process_readings(unsigned int round)
{
    FILE *f;
    double sum = 0.0, sumsq = 0.0, mn = 1e9, mx = -1e9;
    double mean, var;
    size_t n = 0;
    uint32_t crc = 0;
    char line[128];
    char msg[192];

    f = fopen(READINGS_PATH, "a");
    if (f) {
        for (int i = 0; i < 10; i++)
            fprintf(f, "%u,%.3f\n", round, next_reading());
        fclose(f);
    }

    f = fopen(READINGS_PATH, "r");
    if (!f)
        return;
    while (fgets(line, sizeof line, f)) {
        char *comma = strchr(line, ',');
        double v;
        if (!comma)
            continue;
        v = strtod(comma + 1, NULL);
        sum += v;
        sumsq += v * v;
        n++;
        if (v < mn)
            mn = v;
        if (v > mx)
            mx = v;
        crc ^= crc32_buf((const unsigned char *)line, strlen(line));
    }
    fclose(f);

    if (n == 0)
        return;

    mean = sum / (double)n;
    var = sumsq / (double)n - mean * mean;
    snprintf(msg, sizeof msg,
             "readings n=%lu mean=%.3f var=%.4f min=%.3f max=%.3f crc=%08lx",
             (unsigned long)n, mean, var, mn, mx, (unsigned long)crc);
    log_msg(msg);

    if (n > READINGS_MAX_LINES) {
        remove(READINGS_PATH);
        log_msg("readings file reset");
    }
}

static void sync_logs(void)
{
    FILE *f;
    char *buf;
    size_t n;
    uint32_t crc;
    char msg[128];
    int rc;

    f = fopen(LOG_PATH, "r");
    if (!f)
        return;
    buf = malloc(LOG_MAX_BYTES + 1);
    if (!buf) {
        fclose(f);
        return;
    }
    n = fread(buf, 1, LOG_MAX_BYTES, f);
    fclose(f);
    buf[n] = '\0';

    crc = crc32_buf((const unsigned char *)buf, n);
    rc = http_request(SYNC_HOST, "POST", "/telemetry/sync", buf, n);
    if (rc == 0)
        snprintf(msg, sizeof msg, "sync ok bytes=%lu crc=%08lx",
                 (unsigned long)n, (unsigned long)crc);
    else
        snprintf(msg, sizeof msg, "sync deferred: server unreachable");
    log_msg(msg);

    free(buf);
}

int main(void)
{
    time_t start;
    unsigned int round = 0;

    signal(SIGPIPE, SIG_IGN);
    lcg_state = (unsigned int)time(NULL);
    start = time(NULL);

    load_state(&round);
    log_msg("agent start");

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        char payload[128];
        int ok = 0;
        int total = 0;
        size_t i;

        round++;
        snprintf(payload, sizeof payload,
                 "{\"dev\":\"gw\",\"seq\":%u,\"t\":%ld}", round, (long)time(NULL));

        for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
            send_udp_telemetry(internal_hosts[i], payload);
            total++;
            if (tcp_connect_timeout(internal_hosts[i], PROBE_PORT, 1) == 0)
                ok++;
        }

        total++;
        if (http_request(STATUS_HOST, "GET", "/status", NULL, 0) == 0)
            ok++;

        for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
            total++;
            if (http_request(external_hosts[i], "GET", "/", NULL, 0) == 0)
                ok++;
        }

        {
            char msg[64];
            snprintf(msg, sizeof msg, "net round=%u ok=%d/%d", round, ok, total);
            log_msg(msg);
        }

        process_readings(round);
        rotate_log_if_needed();

        if (round % 3 == 0)
            sync_logs();

        save_state(round);
        sleep(LOOP_SLEEP_SEC);
    }

    log_msg("agent stop");
    return 0;
}
