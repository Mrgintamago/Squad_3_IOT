/* gw_poller.c - CoAP-style status poller for child devices (OpenWrt, musl, C99/POSIX) */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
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
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS           120
#define LOOP_SLEEP_SEC        2
#define CONNECT_TIMEOUT_SEC   2
#define IO_TIMEOUT_SEC        3
#define COAP_PORT             5683
#define TCP_PROBE_PORT        8080
#define HTTP_PORT             80
#define LOG_MAX_BYTES         8192
#define READINGS_MAX_COUNT    100
#define LOG_PATH              "/tmp/gw_status.log"
#define LOG_ROTATED_PATH      "/tmp/gw_status.log.1"
#define STATE_PATH            "/tmp/gw_state.dat"
#define READINGS_PATH         "/tmp/gw_readings.csv"
#define SEED_HEX              "4e56b0e1caea"

static const char *child_devices[] = { "172.50.0.1", "172.50.0.2" };
static const char *gateway_ip      = "192.168.1.1";
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static unsigned long long rng_state;

static unsigned rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (unsigned)(rng_state >> 33);
}

/* ---------- logging (append with size-based rotation inside /tmp) ---------- */

static void log_msg(const char *fmt, ...)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_MAX_BYTES) {
        rename(LOG_PATH, LOG_ROTATED_PATH);
    }

    FILE *f = fopen(LOG_PATH, "a");
    if (!f) return;

    time_t now = time(NULL);
    struct tm tmv;
    char ts[32] = "unknown";
    if (gmtime_r(&now, &tmv))
        strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%S", &tmv);

    fprintf(f, "%s ", ts);

    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);

    fputc('\n', f);
    fclose(f);
}

/* ---------- state file ---------- */

static unsigned load_state(void)
{
    unsigned iter = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (!f) return 0;
    if (fscanf(f, "iter=%u", &iter) != 1)
        iter = 0;
    fclose(f);
    return iter;
}

static void save_state(unsigned iter, uint16_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) return;
    fprintf(f, "iter=%u\ncrc=%04x\n", iter, (unsigned)crc);
    fclose(f);
}

/* ---------- readings (CSV, read back for statistics) ---------- */

static void append_reading(unsigned iter, int value)
{
    FILE *f = fopen(READINGS_PATH, "a");
    if (!f) return;
    fprintf(f, "%u,%ld,%d\n", iter, (long)time(NULL), value);
    fclose(f);
}

static void summarize_readings(void)
{
    FILE *f = fopen(READINGS_PATH, "r");
    if (!f) return;

    char line[128];
    long count = 0;
    long long sum = 0, sumsq = 0;
    int mn = INT_MAX, mx = INT_MIN;

    while (fgets(line, sizeof line, f)) {
        unsigned it;
        long ts;
        int v;
        if (sscanf(line, "%u,%ld,%d", &it, &ts, &v) == 3) {
            count++;
            sum += v;
            sumsq += (long long)v * v;
            if (v < mn) mn = v;
            if (v > mx) mx = v;
        }
    }
    fclose(f);

    if (count == 0) return;

    double mean = (double)sum / (double)count;
    double var = (double)sumsq / (double)count - mean * mean;
    log_msg("readings n=%ld mean=%.2f var=%.2f min=%d max=%d",
            count, mean, var, mn, mx);

    /* Rotate by deletion once the file gets large; only touches our own /tmp file. */
    if (count >= READINGS_MAX_COUNT) {
        unlink(READINGS_PATH);
        log_msg("readings file rotated (deleted) after %ld entries", count);
    }
}

/* ---------- CPU work: checksums and simple parsing ---------- */

static uint16_t crc16_ccitt(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (int b = 0; b < 8; b++)
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021)
                                 : (uint16_t)(crc << 1);
    }
    return crc;
}

static uint32_t fnv1a32(const uint8_t *data, size_t len)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; i++) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h;
}

static uint16_t cpu_work(unsigned iter)
{
    uint8_t buf[2048];
    for (size_t i = 0; i < sizeof buf; i++)
        buf[i] = (uint8_t)(rng_next() ^ iter);

    /* Count tokens of a generated CSV-like view of the buffer (simple parsing). */
    size_t commas = 0;
    for (size_t i = 0; i < sizeof buf; i++)
        if ((buf[i] & 0x1F) == ',') commas++;

    uint16_t crc = crc16_ccitt(buf, sizeof buf);
    uint32_t h = fnv1a32(buf, sizeof buf);
    log_msg("cpu iter=%u crc16=%04x fnv=%08lx commas=%lu",
            iter, (unsigned)crc, (unsigned long)h, (unsigned long)commas);
    return crc;
}

/* ---------- networking (short timeouts, failures are quiet) ---------- */

static size_t coap_status_request(uint8_t *buf, uint16_t mid)
{
    size_t n = 0;
    buf[n++] = 0x40;                       /* ver=1, type=CON, token length=0 */
    buf[n++] = 0x01;                       /* code 0.01 (GET) */
    buf[n++] = (uint8_t)(mid >> 8);
    buf[n++] = (uint8_t)(mid & 0xFF);
    buf[n++] = 0xB6;                       /* option delta 11 (Uri-Path), length 6 */
    memcpy(buf + n, "status", 6);
    n += 6;
    uint16_t c = crc16_ccitt(buf, n);      /* trailing checksum for telemetry */
    buf[n++] = (uint8_t)(c >> 8);
    buf[n++] = (uint8_t)(c & 0xFF);
    return n;
}

static void udp_send(const char *ip, unsigned short port,
                     const uint8_t *payload, size_t len)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) return;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;
    sendto(fd, payload, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/* Non-blocking connect bounded by CONNECT_TIMEOUT_SEC. Returns fd or -1. */
static int tcp_connect_ipv4(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) return -1;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { CONNECT_TIMEOUT_SEC, 0 };
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc > 0) {
            int err = 0;
            socklen_t el = sizeof err;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }

    if (rc != 0) {
        close(fd);
        return -1;
    }

    /* Restore blocking mode with bounded send/receive timeouts. */
    fcntl(fd, F_SETFL, flags);
    struct timeval io = { IO_TIMEOUT_SEC, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
    return fd;
}

static int tcp_probe(const char *ip, unsigned short port)
{
    int fd = tcp_connect_ipv4(ip, port);
    if (fd < 0) return 0;
    close(fd);
    return 1;
}

/* Simple HTTP GET; returns the status code or -1 on any failure. */
static int http_get(const char *ip, const char *host, const char *path)
{
    int fd = tcp_connect_ipv4(ip, HTTP_PORT);
    if (fd < 0) return -1;

    char req[512];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.1\r\nHost: %s\r\n"
                     "User-Agent: gw-poller/1.0\r\nConnection: close\r\n\r\n",
                     path, host);
    if (n <= 0 || (size_t)n >= sizeof req) {
        close(fd);
        return -1;
    }

    ssize_t w = send(fd, req, (size_t)n, 0);
    char resp[1024];
    ssize_t r = (w < 0) ? -1 : recv(fd, resp, sizeof resp - 1, 0);
    close(fd);

    if (r <= 0) return -1;
    resp[r] = '\0';

    int code = -1;
    if (sscanf(resp, "HTTP/%*d.%*d %d", &code) != 1)
        code = -1;
    return code;
}

/* Resolve an IPv4 address for name via getaddrinfo. Returns 0 on success. */
static int resolve_ipv4(const char *name, char *out, size_t outlen)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(name, NULL, &hints, &res) != 0 || !res)
        return -1;

    const struct sockaddr_in *sin = (const struct sockaddr_in *)res->ai_addr;
    const char *txt = inet_ntop(AF_INET, &sin->sin_addr, out, (socklen_t)outlen);
    freeaddrinfo(res);
    return txt ? 0 : -1;
}

/* ---------- one polling round ---------- */

static void poll_children(uint16_t crc_seed, unsigned iter)
{
    uint8_t pkt[32];
    for (size_t i = 0; i < sizeof child_devices / sizeof child_devices[0]; i++) {
        size_t len = coap_status_request(pkt, (uint16_t)(iter * 7u + i + crc_seed));
        udp_send(child_devices[i], COAP_PORT, pkt, len);

        int open_tcp = tcp_probe(child_devices[i], TCP_PROBE_PORT);
        int code = http_get(child_devices[i], child_devices[i], "/status");
        log_msg("child %s tcp_probe=%d http=%d", child_devices[i], open_tcp, code);
    }

    /* Gateway telemetry (UDP) and a TCP attempt to the router address. */
    uint8_t tele[32];
    size_t tl = coap_status_request(tele, (uint16_t)(iter & 0xFFFF));
    udp_send(gateway_ip, COAP_PORT, tele, tl);
    log_msg("gateway %s telemetry sent (%zu bytes) tcp_probe=%d",
            gateway_ip, tl, tcp_probe(gateway_ip, TCP_PROBE_PORT));
}

static void poll_external(void)
{
    for (size_t i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
        char ip[INET_ADDRSTRLEN];
        if (resolve_ipv4(external_hosts[i], ip, sizeof ip) != 0) {
            log_msg("dns %s unresolved", external_hosts[i]);
            continue;
        }
        int code = http_get(ip, external_hosts[i], "/");
        log_msg("dns %s -> %s http=%d", external_hosts[i], ip, code);
    }
}

/* ---------- main ---------- */

int main(void)
{
    time_t start = time(NULL);
    unsigned iter = load_state();

    rng_state = strtoull(SEED_HEX, NULL, 16) ^ (unsigned long long)start;

    log_msg("gw_poller start iter=%u", iter);

    uint16_t last_crc = 0;
    while (difftime(time(NULL), start) < RUN_SECONDS) {
        iter++;

        last_crc = cpu_work(iter);

        int value = 200 + (int)(rng_next() % 100);
        append_reading(iter, value);

        poll_children(last_crc, iter);

        if (iter % 3 == 0)
            poll_external();

        if (iter % 5 == 0)
            summarize_readings();

        save_state(iter, last_crc);

        struct timespec ts = { LOOP_SLEEP_SEC, 0 };
        nanosleep(&ts, NULL);
    }

    log_msg("gw_poller done iter=%u", iter);
    return 0;
}
