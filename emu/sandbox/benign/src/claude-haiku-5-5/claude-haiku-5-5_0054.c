#define _POSIX_C_SOURCE 200809L

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS        120
#define IO_TIMEOUT_SEC    2
#define LOOP_SLEEP_SEC    5
#define COAP_PORT         5683
#define HTTP_PORT         80
#define TCP_PROBE_PORT    8080
#define HTTP_RESP_MAX     1024
#define LOG_ROTATE_BYTES  4096
#define NUM_SAMPLES       64

#define LOG_PATH      "/tmp/cgw_gateway.log"
#define LOG_ROTATED   "/tmp/cgw_gateway.log.1"
#define STATE_PATH    "/tmp/cgw_state.dat"

static const char *CHILD_IPS[] = { "172.50.0.1", "172.50.0.2" };
#define NUM_CHILDREN (sizeof CHILD_IPS / sizeof CHILD_IPS[0])

static const char *TELEMETRY_IP = "192.168.1.1";
static const char *HTTP_LOCAL_IP = "192.168.1.1";
static const char *TCP_PROBE_IP = "172.50.0.2";

static const char *EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };
#define NUM_EXTERNAL (sizeof EXTERNAL_HOSTS / sizeof EXTERNAL_HOSTS[0])

static uint32_t g_rng = 0x2A2A2A2Au;
static uint16_t g_mid = 1;
static uint32_t g_iter = 0;
static uint32_t g_last_crc = 0;
static uint32_t g_ok = 0;
static uint32_t g_fail = 0;

static uint32_t lcg_next(void)
{
    g_rng = g_rng * 1103515245u + 12345u;
    return (g_rng >> 16) & 0x7fffu;
}

static void log_line(const char *fmt, ...)
{
    FILE *f = fopen(LOG_PATH, "a");
    time_t now;
    char ts[32];
    va_list ap;

    if (!f) {
        return;
    }
    now = time(NULL);
    strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%S", localtime(&now));
    fprintf(f, "%s ", ts);
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static uint32_t crc32_update(uint32_t crc, const unsigned char *p, size_t n)
{
    size_t i;
    int k;

    crc = ~crc;
    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

static void set_io_timeout(int fd)
{
    struct timeval tv;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_timeout(int fd, const struct sockaddr_in *sa, int secs)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, (const struct sockaddr *)sa, sizeof *sa);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t len = sizeof err;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return rc;
}

static int resolve_ipv4(const char *host, uint16_t port, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || res == NULL) {
        return -1;
    }
    memset(out, 0, sizeof *out);
    memcpy(out, res->ai_addr, sizeof *out);
    out->sin_port = htons(port);
    freeaddrinfo(res);
    return 0;
}

/* CoAP-like GET /status over UDP to a child device. */
static int poll_child(const char *ip)
{
    struct sockaddr_in dst;
    unsigned char pkt[13];
    unsigned char resp[64];
    ssize_t n;
    int fd, rc = -1;

    if (inet_pton(AF_INET, ip, &dst.sin_addr) != 1) {
        return -1;
    }
    dst.sin_family = AF_INET;
    dst.sin_port = htons(COAP_PORT);

    pkt[0] = 0x42;                 /* ver=1, CON, TKL=2 */
    pkt[1] = 0x01;                 /* GET */
    pkt[2] = (unsigned char)(g_mid >> 8);
    pkt[3] = (unsigned char)(g_mid & 0xff);
    pkt[4] = 0xA5;
    pkt[5] = 0x5A;
    pkt[6] = 0xB6;                 /* Uri-Path, length 6 */
    memcpy(pkt + 7, "status", 6);
    g_mid++;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return -1;
    }
    set_io_timeout(fd);
    if (sendto(fd, pkt, sizeof pkt, 0, (struct sockaddr *)&dst, sizeof dst) == (ssize_t)sizeof pkt) {
        n = recvfrom(fd, resp, sizeof resp, 0, NULL, NULL);
        if (n >= 4) {
            log_line("coap status ip=%s code=%u.%02u len=%ld",
                     ip, resp[1] >> 5, resp[1] & 0x1f, (long)n);
            rc = 0;
        }
    }
    close(fd);
    if (rc < 0) {
        log_line("coap status ip=%s no-response", ip);
    }
    return rc;
}

static void send_telemetry(uint32_t seq, double mean)
{
    struct sockaddr_in dst;
    char buf[128];
    int fd, len;

    if (inet_pton(AF_INET, TELEMETRY_IP, &dst.sin_addr) != 1) {
        return;
    }
    dst.sin_family = AF_INET;
    dst.sin_port = htons(COAP_PORT);

    len = snprintf(buf, sizeof buf, "{\"gw\":\"cgw-01\",\"seq\":%u,\"mean\":%.2f}", seq, mean);
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return;
    }
    set_io_timeout(fd);
    sendto(fd, buf, (size_t)len, 0, (struct sockaddr *)&dst, sizeof dst);
    close(fd);
}

static int tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in dst;
    int fd, rc;

    if (inet_pton(AF_INET, ip, &dst.sin_addr) != 1) {
        return -1;
    }
    dst.sin_family = AF_INET;
    dst.sin_port = htons(port);

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    set_io_timeout(fd);
    rc = connect_timeout(fd, &dst, IO_TIMEOUT_SEC);
    close(fd);
    log_line("tcp probe ip=%s port=%u result=%s", ip, port, rc == 0 ? "open" : "closed");
    return rc;
}

/* Resolves host (DNS or IP literal), sends HTTP/1.0 GET, reads a bounded response. */
static int http_get(const char *host, const char *path, char *out, size_t cap)
{
    struct sockaddr_in dst;
    char req[256];
    size_t total = 0;
    ssize_t n;
    int fd, rc = -1, req_len;

    if (resolve_ipv4(host, HTTP_PORT, &dst) != 0) {
        log_line("dns lookup failed host=%s", host);
        return -1;
    }
    {
        char ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &dst.sin_addr, ip, sizeof ip);
        log_line("dns lookup host=%s addr=%s", host, ip);
    }

    req_len = snprintf(req, sizeof req,
                       "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: cgw-01/1.0\r\nConnection: close\r\n\r\n",
                       path, host);

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    set_io_timeout(fd);
    if (connect_timeout(fd, &dst, IO_TIMEOUT_SEC) == 0) {
        if (send(fd, req, (size_t)req_len, 0) == req_len) {
            while (total + 1 < cap) {
                n = recv(fd, out + total, cap - total - 1, 0);
                if (n <= 0) {
                    break;
                }
                total += (size_t)n;
            }
            out[total] = '\0';
            rc = (int)total;
        }
    }
    close(fd);
    return rc;
}

static void external_checks(void)
{
    char resp[HTTP_RESP_MAX];
    size_t i;

    for (i = 0; i < NUM_EXTERNAL; i++) {
        int n = http_get(EXTERNAL_HOSTS[i], "/", resp, sizeof resp);
        if (n > 0) {
            int code = 0;
            sscanf(resp, "HTTP/%*d.%*d %d", &code);
            log_line("http get host=%s status=%d bytes=%d", EXTERNAL_HOSTS[i], code, n);
            g_ok++;
        } else {
            log_line("http get host=%s unreachable", EXTERNAL_HOSTS[i]);
            g_fail++;
        }
    }
}

static void internal_http_check(void)
{
    char resp[HTTP_RESP_MAX];
    int n = http_get(HTTP_LOCAL_IP, "/status", resp, sizeof resp);

    if (n > 0) {
        g_last_crc = crc32_update(g_last_crc, (const unsigned char *)resp, (size_t)n);
        log_line("local http status ip=%s bytes=%d", HTTP_LOCAL_IP, n);
    } else {
        log_line("local http status ip=%s no-response", HTTP_LOCAL_IP);
    }
}

static int count_log_lines(void)
{
    FILE *f = fopen(LOG_PATH, "r");
    char line[256];
    int lines = 0;

    if (!f) {
        return 0;
    }
    while (fgets(line, sizeof line, f)) {
        lines++;
    }
    fclose(f);
    return lines;
}

static void rotate_logs_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        unlink(LOG_ROTATED);
        rename(LOG_PATH, LOG_ROTATED);
        log_line("log rotated");
    }
}

static void disk_work(void)
{
    FILE *f;
    int lines;

    rotate_logs_if_needed();

    if (g_iter % 10 == 0) {
        unlink(LOG_ROTATED);
    }

    lines = count_log_lines();

    f = fopen(STATE_PATH, "w");
    if (f) {
        fprintf(f, "%u %08x %d\n", g_iter, g_last_crc, lines);
        fclose(f);
    }
}

static void load_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned it = 0, crc = 0;

    if (!f) {
        return;
    }
    if (fscanf(f, "%u %x", &it, &crc) == 2) {
        g_iter = it;
        g_last_crc = crc;
    }
    fclose(f);
}

static double cpu_work(void)
{
    double samples[NUM_SAMPLES];
    double sum = 0.0, mean, var = 0.0;
    unsigned char buf[NUM_SAMPLES * 2];
    size_t i;

    for (i = 0; i < NUM_SAMPLES; i++) {
        samples[i] = 20.0 + (double)lcg_next() / 100.0;
        sum += samples[i];
    }
    mean = sum / NUM_SAMPLES;

    for (i = 0; i < NUM_SAMPLES; i++) {
        double d = samples[i] - mean;
        var += d * d;
        buf[i * 2] = (unsigned char)((int)(samples[i] * 100.0) >> 8);
        buf[i * 2 + 1] = (unsigned char)((int)(samples[i] * 100.0) & 0xff);
    }
    var /= NUM_SAMPLES;

    g_last_crc = crc32_update(g_last_crc, buf, sizeof buf);
    log_line("stats mean=%.3f var=%.4f crc=%08x", mean, var, g_last_crc);
    return mean;
}

int main(void)
{
    time_t start = time(NULL);
    double mean = 0.0;
    size_t i;

    signal(SIGPIPE, SIG_IGN);
    load_state();
    log_line("gateway start iteration=%u", g_iter);

    while (1) {
        double elapsed = difftime(time(NULL), start);
        double remaining = RUN_SECONDS - elapsed;
        unsigned sleep_for;

        if (remaining <= 0) {
            break;
        }

        g_iter++;

        for (i = 0; i < NUM_CHILDREN; i++) {
            if (poll_child(CHILD_IPS[i]) == 0) {
                g_ok++;
            } else {
                g_fail++;
            }
        }

        mean = cpu_work();
        send_telemetry(g_iter, mean);
        tcp_probe(TCP_PROBE_IP, TCP_PROBE_PORT);
        internal_http_check();
        external_checks();
        disk_work();

        remaining = RUN_SECONDS - difftime(time(NULL), start);
        if (remaining <= 0) {
            break;
        }
        sleep_for = (remaining < LOOP_SLEEP_SEC) ? (unsigned)remaining : LOOP_SLEEP_SEC;
        sleep(sleep_for);
    }

    disk_work();
    log_line("gateway stop iterations=%u ok=%u fail=%u", g_iter, g_ok, g_fail);
    return 0;
}
