#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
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
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    2
#define IO_TIMEOUT_SEC    2
#define CONN_TIMEOUT_SEC  2
#define SAMPLE_COUNT      16
#define LOG_MAX_BYTES     4096
#define UDP_TELEMETRY_PORT 5600
#define TCP_PROBE_PORT    8080

#define CONFIG_PATH       "/tmp/iot_sync.conf"
#define CONFIG_TMP_PATH   "/tmp/iot_sync.conf.tmp"
#define LOG_PATH          "/tmp/iot_readings.log"
#define LOG_ROTATE_PATH   "/tmp/iot_readings.log.1"
#define STATE_PATH        "/tmp/iot_state.dat"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

struct config {
    char server[64];
    int interval;
    int sync_count;
    long last_sync;
};

/* Bitwise CRC-32 (IEEE 802.3) */
static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int b;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (b = 0; b < 8; b++)
            crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
    }
    return crc ^ 0xFFFFFFFFu;
}

/* Configuration: read, modify, write back */
static void config_load(struct config *cfg)
{
    FILE *f;
    char line[128];

    strcpy(cfg->server, "192.168.1.1");
    cfg->interval = 5;
    cfg->sync_count = 0;
    cfg->last_sync = 0;

    f = fopen(CONFIG_PATH, "r");
    if (!f)
        return;

    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "server=", 7) == 0) {
            line[strcspn(line, "\r\n")] = '\0';
            strncpy(cfg->server, line + 7, sizeof(cfg->server) - 1);
            cfg->server[sizeof(cfg->server) - 1] = '\0';
        } else if (strncmp(line, "interval=", 9) == 0) {
            cfg->interval = atoi(line + 9);
        } else if (strncmp(line, "sync_count=", 11) == 0) {
            cfg->sync_count = atoi(line + 11);
        } else if (strncmp(line, "last_sync=", 10) == 0) {
            cfg->last_sync = atol(line + 10);
        }
    }
    fclose(f);
}

static void config_save(const struct config *cfg)
{
    FILE *f = fopen(CONFIG_TMP_PATH, "w");

    if (!f)
        return;

    fprintf(f, "server=%s\n", cfg->server);
    fprintf(f, "interval=%d\n", cfg->interval);
    fprintf(f, "sync_count=%d\n", cfg->sync_count);
    fprintf(f, "last_sync=%ld\n", cfg->last_sync);
    fprintf(f, "version=1\n");
    fclose(f);

    rename(CONFIG_TMP_PATH, CONFIG_PATH);
}

/* Persistent state file: resume iteration counter across runs */
static void state_load(int *iter)
{
    FILE *f = fopen(STATE_PATH, "r");
    int value;

    if (!f)
        return;
    if (fscanf(f, "iter=%d", &value) == 1)
        *iter = value;
    fclose(f);
}

static void state_save(int iter, uint32_t crc, long ts)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "iter=%d\ncrc=%08lx\nts=%ld\n", iter, (unsigned long)crc, ts);
    fclose(f);
}

/* Log handling: append, rotate when large, count lines on read-back */
static void log_append(const char *fmt, ...)
{
    FILE *f = fopen(LOG_PATH, "a");
    va_list ap;

    if (!f)
        return;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fclose(f);
}

static void log_rotate_if_needed(int iter)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_MAX_BYTES)
        rename(LOG_PATH, LOG_ROTATE_PATH);

    if (iter % 5 == 0)
        unlink(LOG_ROTATE_PATH);
}

static int log_line_count(void)
{
    FILE *f = fopen(LOG_PATH, "r");
    char buf[256];
    int lines = 0;

    if (!f)
        return 0;
    while (fgets(buf, sizeof(buf), f))
        lines++;
    fclose(f);
    return lines;
}

/* Networking helpers, all with short timeouts */
static int tcp_connect_timeout(const char *ip, int port, int timeout_sec)
{
    struct sockaddr_in addr;
    struct timeval tv;
    fd_set wfds;
    socklen_t len = sizeof(int);
    int fd, flags, rc, err;

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &addr.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc != 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        err = 0;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    return fd;
}

static void udp_send(const char *ip, int port, const char *msg, size_t len)
{
    struct sockaddr_in addr;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &addr.sin_addr) == 1)
        sendto(fd, msg, len, 0, (struct sockaddr *)&addr, sizeof(addr));

    close(fd);
}

static int http_get(const char *ip, const char *host, char *out, size_t outlen)
{
    char req[256];
    int fd, n, total = 0;

    fd = tcp_connect_timeout(ip, 80, CONN_TIMEOUT_SEC);
    if (fd < 0)
        return -1;

    snprintf(req, sizeof(req),
             "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-sync/1.0\r\nConnection: close\r\n\r\n",
             host);
    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    while (total < (int)outlen - 1) {
        n = (int)recv(fd, out + total, outlen - 1 - (size_t)total, 0);
        if (n <= 0)
            break;
        total += n;
    }
    out[total] = '\0';
    close(fd);
    return total;
}

static int resolve_ipv4(const char *host, char *ipbuf, size_t n)
{
    struct addrinfo hints, *res = NULL, *p;
    int rc, found = 0;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, NULL, &hints, &res);
    if (rc != 0)
        return -1;

    for (p = res; p != NULL; p = p->ai_next) {
        struct sockaddr_in *sin = (struct sockaddr_in *)p->ai_addr;
        if (inet_ntop(AF_INET, &sin->sin_addr, ipbuf, (socklen_t)n)) {
            found = 1;
            break;
        }
    }
    freeaddrinfo(res);
    return found ? 0 : -1;
}

/* CPU work: simple sensor simulation and statistics */
static void generate_readings(unsigned int *lcg, unsigned char *samples, int count)
{
    int i;

    for (i = 0; i < count; i++) {
        *lcg = (*lcg) * 1103515245u + 12345u;
        samples[i] = (unsigned char)(20 + ((*lcg >> 16) % 80));
    }
}

static void compute_stats(const unsigned char *samples, int count,
                          int *mean, int *min, int *max)
{
    int i, sum = 0;

    *min = 255;
    *max = 0;
    for (i = 0; i < count; i++) {
        sum += samples[i];
        if (samples[i] < *min) *min = samples[i];
        if (samples[i] > *max) *max = samples[i];
    }
    *mean = sum / count;
}

int main(void)
{
    time_t start = time(NULL);
    unsigned int lcg = 0xa84291b8u;
    unsigned char samples[SAMPLE_COUNT];
    char buf[512];
    char ipbuf[INET_ADDRSTRLEN];
    struct config cfg;
    uint32_t crc;
    int iter = 0;
    int mean, mn, mx, i;
    size_t j;

    state_load(&iter);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        iter++;

        /* Configuration sync */
        config_load(&cfg);
        cfg.sync_count++;
        cfg.last_sync = (long)time(NULL);
        config_save(&cfg);

        /* Sensor readings and checksum */
        generate_readings(&lcg, samples, SAMPLE_COUNT);
        compute_stats(samples, SAMPLE_COUNT, &mean, &mn, &mx);
        crc = crc32_buf(samples, SAMPLE_COUNT);

        log_append("%ld iter=%d mean=%d min=%d max=%d crc=%08lx\n",
                   (long)time(NULL), iter, mean, mn, mx, (unsigned long)crc);

        /* UDP telemetry to internal addresses */
        snprintf(buf, sizeof(buf), "TLM iter=%d mean=%d crc=%08lx\n",
                 iter, mean, (unsigned long)crc);
        for (i = 0; i < (int)N_INTERNAL; i++)
            udp_send(internal_hosts[i], UDP_TELEMETRY_PORT, buf, strlen(buf));

        /* TCP connection attempt and HTTP GET on internal addresses */
        for (i = 0; i < (int)N_INTERNAL; i++) {
            int fd = tcp_connect_timeout(internal_hosts[i], TCP_PROBE_PORT, CONN_TIMEOUT_SEC);
            if (fd >= 0)
                close(fd);
        }
        if (http_get(cfg.server, cfg.server, buf, sizeof(buf)) > 0)
            log_append("internal server=%s status=ok\n", cfg.server);
        else
            log_append("internal server=%s status=unreachable\n", cfg.server);

        /* DNS lookup and HTTP GET on external hosts */
        for (j = 0; j < N_EXTERNAL; j++) {
            if (resolve_ipv4(external_hosts[j], ipbuf, sizeof(ipbuf)) == 0 &&
                http_get(ipbuf, external_hosts[j], buf, sizeof(buf)) > 0)
                log_append("external host=%s ip=%s status=ok\n", external_hosts[j], ipbuf);
            else
                log_append("external host=%s status=unreachable\n", external_hosts[j]);
        }

        /* Rotate and read back logs */
        log_rotate_if_needed(iter);
        if (iter % 3 == 0)
            log_line_count();

        state_save(iter, crc, (long)time(NULL));

        sleep(LOOP_SLEEP_SEC);
    }

    return 0;
}
