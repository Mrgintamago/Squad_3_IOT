#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdarg.h>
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

#define RUN_SECONDS        120
#define NET_TIMEOUT_SEC    2
#define LOG_MAX_BYTES      4096
#define READINGS_MAX       64
#define READINGS_PER_ITER  8
#define SEED               0x652f1783f23bULL
#define SYNC_SERVER        "172.50.0.1"
#define STATE_MAGIC        0x49534F31u

#define CONFIG_PATH        "/tmp/iot_device.conf"
#define CONFIG_TMP         "/tmp/iot_device.conf.tmp"
#define LOG_PATH           "/tmp/iot_sync.log"
#define LOG_ROTATED        "/tmp/iot_sync.log.1"
#define READINGS_PATH      "/tmp/iot_readings.csv"
#define STATE_PATH         "/tmp/iot_state.bin"

struct device_state {
    uint32_t magic;
    uint32_t iteration;
    uint32_t checksum;
    int64_t  last_run;
};

static uint64_t rng_state = SEED;

static uint32_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static void log_msg(const char *fmt, ...)
{
    struct stat st;
    char stamp[32];
    va_list ap;
    FILE *fp;
    time_t now = time(NULL);

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_MAX_BYTES) {
        remove(LOG_ROTATED);
        rename(LOG_PATH, LOG_ROTATED);
    }

    fp = fopen(LOG_PATH, "a");
    if (!fp)
        return;
    strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M:%S", localtime(&now));
    fprintf(fp, "[%s] ", stamp);
    va_start(ap, fmt);
    vfprintf(fp, fmt, ap);
    va_end(ap);
    fputc('\n', fp);
    fclose(fp);
}

static void fletcher_update(uint32_t *s1, uint32_t *s2,
                            const unsigned char *data, size_t len)
{
    size_t i;
    for (i = 0; i < len; i++) {
        *s1 = (*s1 + data[i]) % 65535u;
        *s2 = (*s2 + *s1) % 65535u;
    }
}

/* ---------- configuration sync ---------- */

static int http_get(const char *host, const char *path);

static void sync_config(uint32_t iter)
{
    char line[256];
    char firmware[32] = "1.4.2";
    unsigned long sync_count = 0;
    long last_sync = 0;
    FILE *fp;
    int code;

    fp = fopen(CONFIG_PATH, "r");
    if (fp) {
        while (fgets(line, sizeof line, fp)) {
            char *eq = strchr(line, '=');
            char *val;
            if (!eq)
                continue;
            *eq = '\0';
            val = eq + 1;
            val[strcspn(val, "\r\n")] = '\0';

            if (strcmp(line, "firmware") == 0)
                snprintf(firmware, sizeof firmware, "%s", val);
            else if (strcmp(line, "sync_count") == 0)
                sync_count = strtoul(val, NULL, 10);
            else if (strcmp(line, "last_sync") == 0)
                last_sync = strtol(val, NULL, 10);
        }
        fclose(fp);
    }

    sync_count++;
    last_sync = (long)time(NULL);

    code = http_get(SYNC_SERVER, "/api/config");

    fp = fopen(CONFIG_TMP, "w");
    if (!fp)
        return;
    fprintf(fp, "server=%s\nfirmware=%s\nsync_count=%lu\nlast_sync=%ld\n",
            SYNC_SERVER, firmware, sync_count, last_sync);
    fclose(fp);
    rename(CONFIG_TMP, CONFIG_PATH);

    log_msg("config synced iter=%u count=%lu http=%d", iter, sync_count, code);
}

/* ---------- readings, checksums and state on /tmp ---------- */

static uint32_t record_readings(uint32_t iter)
{
    FILE *fp;
    char line[128];
    double sum = 0.0, sumsq = 0.0, mn = 1e9, mx = -1e9;
    size_t n = 0, lines = 0;
    uint32_t i, s1 = 0xffff, s2 = 0xffff;

    fp = fopen(READINGS_PATH, "a");
    if (fp) {
        for (i = 0; i < READINGS_PER_ITER; i++) {
            double t = 20.0 + (rng_next() % 1500u) / 100.0;
            fprintf(fp, "%u,%u,%.2f\n", iter, i, t);
        }
        fclose(fp);
    }

    fp = fopen(READINGS_PATH, "r");
    if (!fp)
        return 0;
    while (fgets(line, sizeof line, fp)) {
        unsigned int it, idx;
        double v;
        if (sscanf(line, "%u,%u,%lf", &it, &idx, &v) == 3) {
            sum += v;
            sumsq += v * v;
            if (v < mn) mn = v;
            if (v > mx) mx = v;
            n++;
        }
        fletcher_update(&s1, &s2, (const unsigned char *)line, strlen(line));
        lines++;
    }
    fclose(fp);

    if (n > 0) {
        double mean = sum / (double)n;
        double var = sumsq / (double)n - mean * mean;
        log_msg("readings n=%lu mean=%.2f var=%.3f min=%.2f max=%.2f",
                (unsigned long)n, mean, var, mn, mx);
    }

    if (lines > READINGS_MAX) {
        remove(READINGS_PATH);
        log_msg("readings file rotated after %lu lines", (unsigned long)lines);
    }

    return (s2 << 16) | s1;
}

static void save_state(uint32_t iter, uint32_t checksum)
{
    struct device_state st, back;
    FILE *fp;

    memset(&st, 0, sizeof st);
    st.magic = STATE_MAGIC;
    st.iteration = iter;
    st.checksum = checksum;
    st.last_run = (int64_t)time(NULL);

    fp = fopen(STATE_PATH, "wb");
    if (!fp)
        return;
    fwrite(&st, sizeof st, 1, fp);
    fclose(fp);

    fp = fopen(STATE_PATH, "rb");
    if (!fp)
        return;
    if (fread(&back, sizeof back, 1, fp) != 1 ||
        back.magic != STATE_MAGIC || back.iteration != iter)
        log_msg("state readback mismatch at iter=%u", iter);
    fclose(fp);
}

/* ---------- CPU work ---------- */

static uint32_t cpu_work(void)
{
    static double a[8][8], b[8][8], c[8][8];
    unsigned char buf[4096];
    uint32_t s1 = 0xffff, s2 = 0xffff;
    size_t i;
    int r, k, col;

    for (r = 0; r < 8; r++)
        for (col = 0; col < 8; col++) {
            a[r][col] = (rng_next() % 100) / 10.0;
            b[r][col] = (rng_next() % 100) / 10.0;
        }

    for (r = 0; r < 8; r++)
        for (col = 0; col < 8; col++) {
            c[r][col] = 0.0;
            for (k = 0; k < 8; k++)
                c[r][col] += a[r][k] * b[k][col];
        }

    for (i = 0; i < sizeof buf; i++)
        buf[i] = (unsigned char)(rng_next() & 0xff);
    fletcher_update(&s1, &s2, buf, sizeof buf);

    return ((s2 << 16) | s1) ^ (uint32_t)c[7][7];
}

/* ---------- networking (bounded by timeouts) ---------- */

static int connect_with_timeout(const struct sockaddr *sa, socklen_t salen,
                                int timeout_sec)
{
    int fd, flags, rc, err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, salen);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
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
    tv.tv_sec = timeout_sec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

static int tcp_connect_host(const char *host, const char *port)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai && fd < 0; ai = ai->ai_next)
        fd = connect_with_timeout(ai->ai_addr, ai->ai_addrlen, NET_TIMEOUT_SEC);

    freeaddrinfo(res);
    return fd;
}

static void tcp_probe(const char *host, const char *port)
{
    int fd = tcp_connect_host(host, port);
    if (fd >= 0)
        close(fd);
}

static void udp_send(const char *host, const char *port, const char *payload)
{
    struct addrinfo hints, *res = NULL;
    int fd;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host, port, &hints, &res) != 0)
        return;

    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0) {
        sendto(fd, payload, strlen(payload), 0, res->ai_addr, res->ai_addrlen);
        close(fd);
    }
    freeaddrinfo(res);
}

static int http_get(const char *host, const char *path)
{
    char req[256], resp[128];
    int len, fd, status = -1;
    ssize_t n;

    len = snprintf(req, sizeof req,
                   "GET %s HTTP/1.1\r\nHost: %s\r\n"
                   "User-Agent: iot-sync/1.0\r\nConnection: close\r\n\r\n",
                   path, host);

    fd = tcp_connect_host(host, "80");
    if (fd < 0)
        return -1;

    if (send(fd, req, (size_t)len, 0) == (ssize_t)len) {
        n = recv(fd, resp, sizeof resp - 1, 0);
        if (n > 0) {
            resp[n] = '\0';
            if (sscanf(resp, "HTTP/%*s %d", &status) != 1)
                status = -1;
        }
    }
    close(fd);
    return status;
}

static void network_round(uint32_t iter, time_t deadline)
{
    static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
    static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
    char payload[160];
    size_t i;

    snprintf(payload, sizeof payload,
             "{\"dev\":\"gw-01\",\"iter\":%u,\"seed\":\"%llx\",\"ts\":%ld}",
             iter, (unsigned long long)SEED, (long)time(NULL));

    if (time(NULL) >= deadline) return;
    udp_send("172.50.0.1", "8125", payload);

    if (time(NULL) >= deadline) return;
    tcp_probe("172.50.0.2", "80");

    for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
        if (time(NULL) >= deadline) return;
        http_get(internal_hosts[i], "/");
    }

    for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
        if (time(NULL) >= deadline) return;
        http_get(external_hosts[i], "/");
    }
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    time_t deadline = start + RUN_SECONDS;
    uint32_t iter = 0;
    uint32_t checksum;

    log_msg("sync agent start seed=%llx", (unsigned long long)SEED);

    while (time(NULL) < deadline) {
        long pause_ms, remaining_ms;

        iter++;
        sync_config(iter);
        checksum = record_readings(iter);
        checksum ^= cpu_work();
        save_state(iter, checksum);
        network_round(iter, deadline);

        if (time(NULL) >= deadline)
            break;

        pause_ms = 3000 + (long)(rng_next() % 4000u);
        remaining_ms = (long)(deadline - time(NULL)) * 1000L;
        if (pause_ms > remaining_ms)
            pause_ms = remaining_ms;
        if (pause_ms > 0)
            sleep_ms(pause_ms);
    }

    log_msg("sync agent finished after %u iterations", iter);
    return 0;
}
