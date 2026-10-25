#define _DEFAULT_SOURCE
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
#include <sys/time.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define VARIATION_SEED   0x2abcbe023c82ULL
#define RUN_SECONDS      120
#define ITER_SLEEP_SEC   5
#define IO_TIMEOUT_SEC   3
#define CONNECT_TIMEOUT  3
#define HTTP_BUF         4096
#define LOG_PATH         "/tmp/iot_telemetry.log"
#define ROTATED_PATH     "/tmp/iot_telemetry.log.1"
#define STATE_PATH       "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES (16 * 1024)
#define LOG_READBACK_MAX 32768
#define TELEMETRY_PORT   5140
#define FW_HOST          "192.168.1.1"
#define FW_MANIFEST_PATH "/firmware/manifest.json"

/* ---------- deterministic variation generator (xorshift64) ---------- */

static uint64_t rng_state = VARIATION_SEED;

static uint64_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

/* ---------- CPU helpers ---------- */

static uint32_t crc32_bytes(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            if (crc & 1u)
                crc = (crc >> 1) ^ 0xEDB88320u;
            else
                crc >>= 1;
        }
    }
    return ~crc;
}

static double g_last_mean = 0.0;
static double g_last_var = 0.0;

static void cpu_work(void)
{
    double samples[256];
    double sum = 0.0, sumsq = 0.0;

    for (int i = 0; i < 256; i++) {
        samples[i] = (double)(rng_next() % 10000) / 100.0;
        sum += samples[i];
        sumsq += samples[i] * samples[i];
    }
    g_last_mean = sum / 256.0;
    g_last_var = sumsq / 256.0 - g_last_mean * g_last_mean;
    (void)crc32_bytes((const unsigned char *)samples, sizeof samples);
}

/* ---------- network helpers ---------- */

static void set_io_timeout(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Resolves host (name or dotted IPv4) and connects with a bounded timeout.
 * Returns a connected blocking socket, or -1 on any failure. */
static int tcp_connect_timeout(const char *host, const char *port, int timeout_sec)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai != NULL && fd < 0; ai = ai->ai_next) {
        int s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s < 0)
            continue;

        int flags = fcntl(s, F_GETFL, 0);
        fcntl(s, F_SETFL, flags | O_NONBLOCK);

        int rc = connect(s, ai->ai_addr, ai->ai_addrlen);
        if (rc < 0 && errno == EINPROGRESS) {
            fd_set wfds;
            struct timeval tv;
            FD_ZERO(&wfds);
            FD_SET(s, &wfds);
            tv.tv_sec = timeout_sec;
            tv.tv_usec = 0;
            if (select(s + 1, NULL, &wfds, NULL, &tv) == 1) {
                int err = 0;
                socklen_t len = sizeof err;
                getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &len);
                if (err == 0)
                    rc = 0;
            }
        }

        if (rc == 0) {
            fcntl(s, F_SETFL, flags);
            fd = s;
        } else {
            close(s);
        }
    }

    freeaddrinfo(res);
    return fd;
}

static int send_all(int fd, const char *data, size_t len)
{
    size_t off = 0;
    while (off < len) {
        ssize_t w = send(fd, data + off, len - off, 0);
        if (w <= 0)
            return -1;
        off += (size_t)w;
    }
    return 0;
}

/* Performs a simple HTTP/1.1 GET on port 80 and stores the response.
 * Returns the number of bytes received, or -1 on failure. */
static long http_get(const char *host, const char *path, char *buf, size_t cap)
{
    char req[512];
    size_t total = 0;
    int n;

    int fd = tcp_connect_timeout(host, "80", CONNECT_TIMEOUT);
    if (fd < 0)
        return -1;
    set_io_timeout(fd);

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.1\r\nHost: %s\r\n"
                 "User-Agent: iot-agent/1.0\r\nConnection: close\r\n\r\n",
                 path, host);
    if (n < 0 || (size_t)n >= sizeof req || send_all(fd, req, (size_t)n) < 0) {
        close(fd);
        return -1;
    }

    while (total + 1 < cap) {
        ssize_t r = recv(fd, buf + total, cap - 1 - total, 0);
        if (r <= 0)
            break;
        total += (size_t)r;
    }
    buf[total] = '\0';
    close(fd);
    return (long)total;
}

static void send_udp_telemetry(const char *ip, int port, const char *payload)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);

    close(fd);
}

/* Extracts the "version" string from a JSON-like manifest body. */
static void parse_version(const char *body, char *out, size_t cap)
{
    const char *p = strstr(body, "\"version\"");
    size_t i = 0;

    if (!p)
        return;
    p = strchr(p + 9, '"');
    if (!p)
        return;
    p++;
    while (*p && *p != '"' && i + 1 < cap)
        out[i++] = *p++;
    out[i] = '\0';
}

/* ---------- disk helpers (all paths confined to /tmp) ---------- */

static void append_log(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

static void rotate_log_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, ROTATED_PATH);
}

/* Reads the log back and returns a CRC over its contents. */
static uint32_t readback_log_crc(size_t *bytes_read)
{
    static unsigned char buf[LOG_READBACK_MAX];
    FILE *f = fopen(LOG_PATH, "r");
    size_t n = 0;

    *bytes_read = 0;
    if (!f)
        return 0;
    n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    *bytes_read = n;
    return crc32_bytes(buf, n);
}

static void save_state(unsigned iter, const char *fw_version, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iter=%u\nfw=%s\nlogcrc=%08x\n", iter, fw_version, (unsigned)crc);
    fclose(f);
}

static int load_state_iter(unsigned *iter_out)
{
    unsigned v = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return -1;
    if (fscanf(f, "iter=%u", &v) != 1) {
        fclose(f);
        return -1;
    }
    fclose(f);
    *iter_out = v;
    return 0;
}

/* ---------- main loop ---------- */

int main(void)
{
    static const char *ext_hosts[] = {
        "www.google.com",
        "www.bing.com",
        "example.com"
    };
    const size_t ext_count = sizeof ext_hosts / sizeof ext_hosts[0];

    char resp[HTTP_BUF];
    char fw_version[32] = "unknown";
    time_t start = time(NULL);
    unsigned iter = 0;

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        iter++;

        /* 1. Firmware manifest check (read-only, nothing is written). */
        if (http_get(FW_HOST, FW_MANIFEST_PATH, resp, sizeof resp) > 0)
            parse_version(resp, fw_version, sizeof fw_version);

        /* 2. UDP telemetry to an internal collector. */
        char payload[160];
        double temp = 40.0 + (double)(rng_next() % 2000) / 100.0;
        double load = (double)(rng_next() % 100) / 100.0;
        snprintf(payload, sizeof payload,
                 "dev=router seq=%u temp=%.2f load=%.2f fw=%s\n",
                 iter, temp, load, fw_version);
        send_udp_telemetry("172.50.0.1", TELEMETRY_PORT, payload);

        /* 3. TCP connection attempt to an internal service. */
        int fd = tcp_connect_timeout("172.50.0.2", "80", CONNECT_TIMEOUT);
        if (fd >= 0)
            close(fd);

        /* 4. Simple HTTP status request to the gateway. */
        http_get(FW_HOST, "/status", resp, sizeof resp);

        /* 5. DNS lookup + HTTP GET for external hosts. */
        for (size_t i = 0; i < ext_count; i++)
            http_get(ext_hosts[i], "/", resp, sizeof resp);

        /* 6. Disk activity: append, rotate, read back, persist state. */
        append_log(payload);
        rotate_log_if_needed();

        size_t readback_len = 0;
        uint32_t log_crc = readback_log_crc(&readback_len);
        save_state(iter, fw_version, log_crc);

        unsigned saved_iter = 0;
        if (load_state_iter(&saved_iter) != 0 || saved_iter != iter) {
            /* State file unreadable; carry on and retry next iteration. */
        }

        if (rng_next() % 6 == 0)
            unlink(ROTATED_PATH);

        /* 7. CPU work: statistics and checksums. */
        cpu_work();

        sleep(ITER_SLEEP_SEC);
    }

    return 0;
}
