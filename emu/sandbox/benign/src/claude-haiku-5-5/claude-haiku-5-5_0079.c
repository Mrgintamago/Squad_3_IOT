/* iot_sync_agent.c - periodic config sync, telemetry and sensor logging for an OpenWrt device. */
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
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS        120
#define LOOP_SLEEP_MS     4000L
#define NET_TIMEOUT_SEC      1
#define DEVICE_SEED      0xfa3700c051eeULL

#define CONF_PATH          "/tmp/iot_sync.conf"
#define CONF_TMP           "/tmp/iot_sync.conf.tmp"
#define LOG_PATH           "/tmp/iot_telemetry.log"
#define LOG_OLD            "/tmp/iot_telemetry.log.1"
#define READINGS_PATH      "/tmp/iot_readings.dat"
#define STATE_PATH         "/tmp/iot_state.txt"
#define LOG_ROTATE_BYTES   4096L
#define READINGS_PER_ITER  32
#define CPU_BUF_BYTES      4096
#define ROTATE_EVERY       8

static uint64_t rng_state = DEVICE_SEED;
static int ok_count = 0;
static int fail_count = 0;

static uint32_t rnd32(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static double now_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static void note(int success)
{
    if (success)
        ok_count++;
    else
        fail_count++;
}

static void log_line(int iter, const char *msg)
{
    struct stat st;
    FILE *f;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_OLD);
        rename(LOG_PATH, LOG_OLD);
    }
    f = fopen(LOG_PATH, "a");
    if (f) {
        fprintf(f, "[%ld] iter=%d %s\n", (long)time(NULL), iter, msg);
        fclose(f);
    }
}

/* ---------- networking helpers ---------- */

static int make_v4(const char *ip, int port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons((uint16_t)port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static int connect_timeout(int family, const struct sockaddr *sa, socklen_t len)
{
    int flags;
    int err = 0;
    socklen_t el = sizeof err;
    fd_set wfds;
    struct timeval tv;
    struct timeval rt;
    int fd = socket(family, SOCK_STREAM, 0);

    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, sa, len) < 0) {
        if (errno != EINPROGRESS)
            goto fail;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = NET_TIMEOUT_SEC;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0)
            goto fail;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) < 0 || err != 0)
            goto fail;
    }

    fcntl(fd, F_SETFL, flags);
    rt.tv_sec = NET_TIMEOUT_SEC;
    rt.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &rt, sizeof rt);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &rt, sizeof rt);
    return fd;

fail:
    close(fd);
    return -1;
}

static void udp_send(const char *ip, int port, const char *payload)
{
    struct sockaddr_in sa;
    struct timeval tv;
    int fd;
    ssize_t n;

    if (make_v4(ip, port, &sa) < 0)
        return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    n = sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    note(n > 0);
    close(fd);
}

static int tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd;

    if (make_v4(ip, port, &sa) < 0)
        return -1;
    fd = connect_timeout(AF_INET, (struct sockaddr *)&sa, sizeof sa);
    if (fd < 0)
        return -1;
    close(fd);
    return 0;
}

/* Returns the HTTP status code, or 0 on any failure. */
static int http_get(int family, const struct sockaddr *sa, socklen_t len,
                    const char *host, const char *path)
{
    char req[256];
    char resp[256];
    int code = 0;
    int n;
    ssize_t r;
    int fd = connect_timeout(family, sa, len);

    if (fd < 0)
        return 0;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-sync/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n > 0 && send(fd, req, (size_t)n, 0) == n) {
        r = recv(fd, resp, sizeof resp - 1, 0);
        if (r > 0) {
            resp[r] = '\0';
            if (strncmp(resp, "HTTP/", 5) == 0)
                sscanf(resp, "%*s %d", &code);
        }
    }
    close(fd);
    return code;
}

static int fetch_host(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    int code;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return 0;

    code = http_get(res->ai_family, res->ai_addr, res->ai_addrlen, host, "/");
    freeaddrinfo(res);
    return code;
}

static void network_round(int iter)
{
    static const char *internal_ips[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
    static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
    char payload[128];
    struct sockaddr_in sa;
    unsigned i;

    for (i = 0; i < 3; i++) {
        snprintf(payload, sizeof payload,
                 "{\"dev\":\"gw\",\"iter\":%d,\"t\":%ld}", iter, (long)time(NULL));
        udp_send(internal_ips[i], 9000, payload);
        note(tcp_probe(internal_ips[i], 8080) == 0);
    }

    if (make_v4("192.168.1.1", 80, &sa) == 0) {
        int code = http_get(AF_INET, (struct sockaddr *)&sa, sizeof sa,
                            "192.168.1.1", "/status");
        note(code > 0);
    }

    for (i = 0; i < 3; i++) {
        int code = fetch_host(external_hosts[i]);
        note(code > 0);
    }
}

/* ---------- config synchronisation ---------- */

static void upsert_key(char *conf, size_t cap, const char *key, const char *val)
{
    char src[1024];
    char out[1024];
    size_t klen = strlen(key);
    size_t used = 0;
    int found = 0;
    char *save = NULL;
    char *line;
    int n;

    strncpy(src, conf, sizeof src - 1);
    src[sizeof src - 1] = '\0';

    for (line = strtok_r(src, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        if (strncmp(line, key, klen) == 0 && line[klen] == '=') {
            n = snprintf(out + used, sizeof out - used, "%s=%s\n", key, val);
            found = 1;
        } else {
            n = snprintf(out + used, sizeof out - used, "%s\n", line);
        }
        if (n < 0 || (size_t)n >= sizeof out - used)
            break;
        used += (size_t)n;
    }

    if (!found) {
        n = snprintf(out + used, sizeof out - used, "%s=%s\n", key, val);
        if (n > 0 && (size_t)n < sizeof out - used)
            used += (size_t)n;
    }

    if (used < cap) {
        memcpy(conf, out, used);
        conf[used] = '\0';
    }
}

static void config_sync(int iter)
{
    char conf[1024] = "";
    char val[64];
    FILE *f;
    FILE *t;
    struct sockaddr_in sa;

    f = fopen(CONF_PATH, "r");
    if (f) {
        size_t n = fread(conf, 1, sizeof conf - 1, f);
        conf[n] = '\0';
        fclose(f);
    }
    if (conf[0] == '\0') {
        snprintf(conf, sizeof conf,
                 "device_id=gw-fa3700c0\nsensor_threshold=21.50\ninterval_s=4\nseq=0\n");
    }

    snprintf(val, sizeof val, "%d", iter);
    upsert_key(conf, sizeof conf, "seq", val);

    snprintf(val, sizeof val, "%ld", (long)time(NULL));
    upsert_key(conf, sizeof conf, "last_sync", val);

    snprintf(val, sizeof val, "%.2f", 20.0 + (rnd32() % 300) / 100.0);
    upsert_key(conf, sizeof conf, "sensor_threshold", val);

    t = fopen(CONF_TMP, "w");
    if (t) {
        fputs(conf, t);
        fclose(t);
        rename(CONF_TMP, CONF_PATH);
    }

    if (make_v4("172.50.0.1", 8883, &sa) == 0) {
        int fd = connect_timeout(AF_INET, (struct sockaddr *)&sa, sizeof sa);
        if (fd >= 0) {
            char reply[128];
            send(fd, conf, strlen(conf), 0);
            recv(fd, reply, sizeof reply, 0);
            close(fd);
            note(1);
        } else {
            note(0);
        }
    }
}

/* ---------- sensor readings and file activity ---------- */

static void sensor_work(int iter)
{
    double vals[READINGS_PER_ITER];
    double sum = 0.0;
    double var = 0.0;
    double mean;
    uint64_t hash = 1469598103934665603ULL;
    FILE *f;
    int i;

    for (i = 0; i < READINGS_PER_ITER; i++) {
        vals[i] = 18.0 + (rnd32() % 1000) / 50.0;
        sum += vals[i];
    }
    mean = sum / READINGS_PER_ITER;

    for (i = 0; i < READINGS_PER_ITER; i++) {
        double d = vals[i] - mean;
        var += d * d;
    }
    var /= READINGS_PER_ITER;

    for (i = 0; i < READINGS_PER_ITER; i++) {
        uint64_t bits;
        memcpy(&bits, &vals[i], sizeof bits);
        hash ^= bits;
        hash *= 1099511628211ULL;
    }

    f = fopen(READINGS_PATH, "a");
    if (f) {
        fprintf(f, "%d %.3f %.4f %016llx\n", iter, mean, var, (unsigned long long)hash);
        fclose(f);
        note(1);
    } else {
        note(0);
    }
}

static void readings_readback(int iter)
{
    FILE *f = fopen(READINGS_PATH, "r");
    char line[128];
    char msg[128];
    int lines = 0;
    double total = 0.0;

    if (!f)
        return;

    while (fgets(line, sizeof line, f)) {
        int it;
        double m;
        if (sscanf(line, "%d %lf", &it, &m) == 2) {
            total += m;
            lines++;
        }
    }
    fclose(f);

    snprintf(msg, sizeof msg, "readings=%d avg_mean=%.3f",
             lines, lines ? total / lines : 0.0);
    log_line(iter, msg);
}

static void file_maintenance(int iter)
{
    if (iter % ROTATE_EVERY == 0) {
        remove(READINGS_PATH);
        log_line(iter, "rotated readings file");
    }
}

/* ---------- CPU work ---------- */

static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= buf[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void cpu_work(int iter)
{
    unsigned char buf[CPU_BUF_BYTES];
    char msg[96];
    size_t i;
    uint32_t c;

    for (i = 0; i < sizeof buf; i++)
        buf[i] = (unsigned char)rnd32();

    c = crc32_buf(buf, sizeof buf);
    snprintf(msg, sizeof msg, "crc=%08x", (unsigned int)c);
    log_line(iter, msg);
}

static void write_state(int iter)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (f) {
        fprintf(f, "iter=%d ok=%d fail=%d\n", iter, ok_count, fail_count);
        fclose(f);
    }
}

/* ---------- main ---------- */

int main(void)
{
    double start;
    int iter = 0;

    signal(SIGPIPE, SIG_IGN);
    start = now_sec();

    while (now_sec() - start < RUN_SECONDS) {
        double left;
        long ms;

        iter++;
        config_sync(iter);
        sensor_work(iter);
        readings_readback(iter);
        network_round(iter);
        file_maintenance(iter);
        cpu_work(iter);
        write_state(iter);

        left = RUN_SECONDS - (now_sec() - start);
        if (left <= 0)
            break;
        ms = LOOP_SLEEP_MS;
        if (ms > left * 1000.0)
            ms = (long)(left * 1000.0);
        sleep_ms(ms);
    }

    return 0;
}
