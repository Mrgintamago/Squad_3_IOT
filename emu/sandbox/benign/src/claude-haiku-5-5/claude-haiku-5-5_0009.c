#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    5
#define SHORT_TIMEOUT_MS  800
#define IO_TIMEOUT_SEC    2
#define READ_BUF_SIZE     512
#define CONF_BUF_SIZE     4096
#define MAX_LOG_BYTES     4096
#define MAX_READINGS      256

#define CONF_PATH     "/tmp/iot_sync.conf"
#define CONF_TMP      "/tmp/iot_sync.conf.tmp"
#define STATE_PATH    "/tmp/iot_state.bin"
#define LOG_DIR       "/tmp/iot_logs"
#define LOG_PATH      "/tmp/iot_logs/readings.log"
#define LOG_ROT_PATH  "/tmp/iot_logs/readings.log.1"

#define TELEMETRY_PORT 9999
#define SYNC_PORT      8080

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

/* Variation tag from the build (31d31c0ace33) used to seed the simulated sensor. */
static uint32_t variation = 0x31d31c0au;
static uint32_t last_crc = 0;

static uint32_t lcg(void)
{
    variation = variation * 1664525u + 1013904223u;
    return variation >> 8;
}

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

/* Non-blocking connect with a timeout. Returns a blocking fd or -1. */
static int tcp_connect_timeout(const char *ip, int port, int timeout_ms)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv;
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t elen = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);  /* back to blocking mode */

    struct timeval io;
    io.tv_sec = IO_TIMEOUT_SEC;
    io.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
    return fd;
}

static void tcp_probe(const char *ip, int port)
{
    int fd = tcp_connect_timeout(ip, port, SHORT_TIMEOUT_MS);
    if (fd >= 0)
        close(fd);
}

static void send_telemetry(const char *ip, uint32_t seq, double value)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        char msg[128];
        int n = snprintf(msg, sizeof msg,
                         "{\"dev\":\"%08x\",\"seq\":%u,\"v\":%.3f}\n",
                         (unsigned)variation, (unsigned)seq, value);
        if (n > 0 && (size_t)n < sizeof msg)
            sendto(fd, msg, (size_t)n, 0, (struct sockaddr *)&sa, sizeof sa);
    }
    close(fd);
}

/* Simple HTTP/1.1 request. The response is stored in resp (NUL-terminated). */
static int http_request(const char *ip, int port, const char *host,
                        const char *method, const char *path,
                        const char *body, char *resp, size_t resp_len)
{
    int fd = tcp_connect_timeout(ip, port, SHORT_TIMEOUT_MS);
    if (fd < 0)
        return -1;

    size_t blen = body ? strlen(body) : 0;
    char req[1024];
    int n = snprintf(req, sizeof req,
                     "%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: iot-sync/1.0\r\n"
                     "Connection: close\r\nContent-Length: %lu\r\n\r\n",
                     method, path, host, (unsigned long)blen);

    int ok = -1;
    if (n > 0 && (size_t)n < sizeof req &&
        send(fd, req, (size_t)n, 0) == n &&
        (blen == 0 || send(fd, body, blen, 0) == (ssize_t)blen)) {
        ssize_t r = recv(fd, resp, resp_len - 1, 0);
        if (r > 0) {
            resp[r] = '\0';
            ok = 0;
        }
    }
    close(fd);
    if (ok != 0 && resp_len > 0)
        resp[0] = '\0';
    return ok;
}

/* DNS lookup, then an HTTP GET on port 80. */
static void fetch_external(const char *host)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return;

    char ip[INET_ADDRSTRLEN];
    struct sockaddr_in *sin = (struct sockaddr_in *)res->ai_addr;
    inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof ip);
    freeaddrinfo(res);

    char resp[READ_BUF_SIZE];
    http_request(ip, 80, host, "GET", "/", NULL, resp, sizeof resp);
}

/* Replace "key=..." in a key=value buffer, or append it if missing. */
static void set_key(char *buf, size_t cap, const char *key, const char *val)
{
    char line[128];
    snprintf(line, sizeof line, "%s=%s\n", key, val);
    size_t klen = strlen(key);
    size_t newlen = strlen(line);

    char *p = buf;
    while (*p) {
        char *eol = strchr(p, '\n');
        size_t len = eol ? (size_t)(eol - p) + 1 : strlen(p);
        if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
            size_t tail = strlen(p) - len;
            if ((size_t)(p - buf) + newlen + tail + 1 > cap)
                return;
            memmove(p + newlen, p + len, tail + 1);
            memcpy(p, line, newlen);
            return;
        }
        p += len;
    }

    size_t cur = strlen(buf);
    if (cur + newlen + 1 < cap)
        memcpy(buf + cur, line, newlen + 1);
}

static long get_long_key(const char *buf, const char *key, long def)
{
    size_t klen = strlen(key);
    const char *p = buf;
    while (p && *p) {
        if (strncmp(p, key, klen) == 0 && p[klen] == '=')
            return strtol(p + klen + 1, NULL, 10);
        p = strchr(p, '\n');
        if (p)
            p++;
    }
    return def;
}

/* Read the config, update it, write it back, and push it to the sync server. */
static void sync_config(unsigned iter)
{
    char buf[CONF_BUF_SIZE];
    size_t n = 0;

    FILE *f = fopen(CONF_PATH, "r");
    if (f) {
        n = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
    }
    buf[n] = '\0';
    if (n == 0)
        strcpy(buf, "device_id=OWRT-7A3F\nsync_interval=5\nsync_count=0\n");

    char val[64];
    long count = get_long_key(buf, "sync_count", 0);
    snprintf(val, sizeof val, "%ld", count + 1);
    set_key(buf, sizeof buf, "sync_count", val);

    snprintf(val, sizeof val, "%ld", (long)time(NULL));
    set_key(buf, sizeof buf, "last_sync", val);

    snprintf(val, sizeof val, "%u", iter);
    set_key(buf, sizeof buf, "iteration", val);

    /* Write through a temp file so a partial write never corrupts the config. */
    FILE *t = fopen(CONF_TMP, "w");
    if (t) {
        fputs(buf, t);
        fclose(t);
        rename(CONF_TMP, CONF_PATH);
    }

    char resp[READ_BUF_SIZE];
    http_request("172.50.0.2", SYNC_PORT, "172.50.0.2", "POST",
                 "/api/config", buf, resp, sizeof resp);
}

static double read_sensor(void)
{
    return 18.0 + (double)(lcg() % 1500) / 100.0;
}

/* Append to the log, rotate it when large, keep a checksummed state record. */
static void disk_work(unsigned iter, double value)
{
    mkdir(LOG_DIR, 0755);  /* fails harmlessly if it already exists */

    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > MAX_LOG_BYTES)
        rename(LOG_PATH, LOG_ROT_PATH);

    FILE *f = fopen(LOG_PATH, "a");
    if (f) {
        fprintf(f, "%u %.4f\n", iter, value);
        fclose(f);
    }

    if (iter % 5 == 0)
        remove(LOG_ROT_PATH);

    /* State record: iteration (4 bytes) | value (8 bytes) | crc32 (4 bytes). */
    unsigned char rec[16];
    uint32_t it = iter;
    memcpy(rec, &it, 4);
    memcpy(rec + 4, &value, 8);
    uint32_t c = crc32_buf(rec, 12);
    memcpy(rec + 12, &c, 4);

    f = fopen(STATE_PATH, "wb");
    if (f) {
        fwrite(rec, 1, sizeof rec, f);
        fclose(f);
    }

    /* Read the state record back and verify it. */
    unsigned char back[16];
    f = fopen(STATE_PATH, "rb");
    if (f) {
        size_t got = fread(back, 1, sizeof back, f);
        fclose(f);
        if (got == sizeof back && memcmp(back, rec, sizeof back) == 0)
            last_crc = c;
    }
}

/* Read back recent readings and compute simple statistics. */
static void summarize_log(void)
{
    static double vals[MAX_READINGS];
    size_t n = 0;
    unsigned it;
    double v;

    FILE *f = fopen(LOG_PATH, "r");
    if (!f)
        return;
    while (n < MAX_READINGS && fscanf(f, "%u %lf", &it, &v) == 2)
        vals[n++] = v;
    fclose(f);
    if (n == 0)
        return;

    double sum = 0.0, mn = vals[0], mx = vals[0];
    for (size_t i = 0; i < n; i++) {
        sum += vals[i];
        if (vals[i] < mn) mn = vals[i];
        if (vals[i] > mx) mx = vals[i];
    }
    double mean = sum / (double)n;

    double var = 0.0;
    for (size_t i = 0; i < n; i++)
        var += (vals[i] - mean) * (vals[i] - mean);
    var /= (double)n;

    /* Results are kept in memory; nothing is printed. */
    last_crc ^= (uint32_t)((mn + mx + mean + var) * 1000.0);
}

/* Checksum and parsing work over generated data. */
static void cpu_work(void)
{
    unsigned char buf[1024];
    for (size_t i = 0; i < sizeof buf; i++)
        buf[i] = (unsigned char)(lcg() & 0xFFu);

    uint32_t crc = 0;
    for (int r = 0; r < 8; r++)
        crc ^= crc32_buf(buf, sizeof buf);

    char text[256];
    snprintf(text, sizeof text, "a=%u;b=%u;c=%u;d=%u",
             (unsigned)(lcg() % 100), (unsigned)(lcg() % 100),
             (unsigned)(lcg() % 100), (unsigned)(lcg() % 100));

    unsigned fields = 0;
    for (const char *p = text; *p; p++)
        if (*p == '=')
            fields++;

    last_crc ^= crc ^ fields;
}

int main(void)
{
    time_t start = time(NULL);
    unsigned iter = 0;

    for (;;) {
        time_t elapsed = time(NULL) - start;
        if (elapsed >= RUN_SECONDS)
            break;

        iter++;
        double value = read_sensor();

        sync_config(iter);

        for (size_t i = 0; i < N_INTERNAL; i++) {
            send_telemetry(internal_hosts[i], iter, value);
            tcp_probe(internal_hosts[i], 80);

            char resp[READ_BUF_SIZE];
            http_request(internal_hosts[i], 80, internal_hosts[i],
                         "GET", "/", NULL, resp, sizeof resp);
        }

        for (size_t i = 0; i < N_EXTERNAL; i++)
            fetch_external(external_hosts[i]);

        disk_work(iter, value);
        summarize_log();
        cpu_work();

        long left = (long)RUN_SECONDS - (long)(time(NULL) - start);
        if (left <= 0)
            break;
        sleep((unsigned)(left < LOOP_SLEEP_SEC ? left : LOOP_SLEEP_SEC));
    }

    return 0;
}
