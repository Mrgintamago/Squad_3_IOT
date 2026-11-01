/* telemetry_agent.c - OpenWrt IoT device telemetry agent (benign device task) */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS      120
#define VARIATION_SEED   0x3bee7db4764bULL
#define LOG_DIR          "/tmp/telemetry"
#define LOG_FILE         "/tmp/telemetry/device.log"
#define STATE_FILE       "/tmp/telemetry/state.dat"
#define LOG_ROTATE_BYTES 16384
#define IO_TIMEOUT_SEC   2
#define SAMPLE_COUNT     64

/* ---------- logging ---------- */

static void log_line(const char *fmt, ...)
{
    char msg[256];
    char ts[32];
    char line[400];
    struct tm tmv;
    time_t now = time(NULL);
    va_list ap;
    int fd, n;

    localtime_r(&now, &tmv);
    strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", &tmv);

    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);

    fd = open(LOG_FILE, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0)
        return;
    n = snprintf(line, sizeof line, "[%s] %s\n", ts, msg);
    if (n > 0)
        (void)write(fd, line, (size_t)n);
    close(fd);
}

static void ensure_dir(const char *path)
{
    if (mkdir(path, 0755) != 0 && errno != EEXIST)
        return;
}

static void rotate_log_if_needed(void)
{
    struct stat st;

    if (stat(LOG_FILE, &st) != 0 || st.st_size < LOG_ROTATE_BYTES)
        return;
    remove(LOG_FILE ".1");
    rename(LOG_FILE, LOG_FILE ".1");
    log_line("log rotated");
}

/* ---------- state file ---------- */

static unsigned load_state(unsigned *csum)
{
    unsigned iter = 0;
    FILE *f = fopen(STATE_FILE, "r");

    *csum = 0;
    if (f) {
        if (fscanf(f, "%u %u", &iter, csum) != 2) {
            iter = 0;
            *csum = 0;
        }
        fclose(f);
    }
    return iter;
}

static void save_state(unsigned iter, unsigned csum)
{
    FILE *f = fopen(STATE_FILE, "w");

    if (!f)
        return;
    fprintf(f, "%u %u\n", iter, csum);
    fclose(f);
}

/* ---------- sensor simulation and CPU work ---------- */

static uint32_t lcg_next(uint32_t *s)
{
    *s = *s * 1103515245u + 12345u;
    return (*s >> 16) & 0x7fffu;
}

static void compute_stats(const int *v, int n, double *mean, double *var)
{
    double sum = 0.0, sq = 0.0;
    int i;

    for (i = 0; i < n; i++) {
        sum += v[i];
        sq += (double)v[i] * (double)v[i];
    }
    *mean = sum / n;
    *var = sq / n - (*mean) * (*mean);
}

static uint16_t fletcher16(const unsigned char *d, size_t n)
{
    uint32_t s1 = 0, s2 = 0;
    size_t i;

    for (i = 0; i < n; i++) {
        s1 = (s1 + d[i]) % 255;
        s2 = (s2 + s1) % 255;
    }
    return (uint16_t)((s2 << 8) | s1);
}

/* ---------- socket helpers ---------- */

static int wait_readable(int fd, int secs)
{
    fd_set rfds;
    struct timeval tv;

    FD_ZERO(&rfds);
    FD_SET(fd, &rfds);
    tv.tv_sec = secs;
    tv.tv_usec = 0;
    return select(fd + 1, &rfds, NULL, NULL, &tv) > 0;
}

static int connect_timeout(const struct sockaddr *sa, socklen_t len, int secs)
{
    int fd, flags, rc, err;
    socklen_t el = sizeof err;
    fd_set wfds;
    struct timeval tv;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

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
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        err = 0;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

static void udp_send(const char *ip, unsigned short port, const void *buf, size_t len)
{
    struct sockaddr_in sa;
    ssize_t r;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        r = sendto(fd, buf, len, 0, (struct sockaddr *)&sa, sizeof sa);
        if (r < 0)
            log_line("udp %s:%u send failed", ip, port);
        else
            log_line("udp %s:%u sent %zd bytes", ip, port, r);
    }
    close(fd);
}

static int tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = connect_timeout((struct sockaddr *)&sa, sizeof sa, IO_TIMEOUT_SEC);
    if (fd < 0) {
        log_line("tcp %s:%u unreachable", ip, port);
        return -1;
    }
    log_line("tcp %s:%u connected", ip, port);
    close(fd);
    return 0;
}

static int http_get(const char *host, const char *path)
{
    struct addrinfo hints, *res = NULL;
    char req[256];
    char resp[256];
    size_t got = 0;
    int fd, n, status = 0;
    ssize_t r;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res) {
        log_line("http resolve failed host=%s", host);
        return -1;
    }

    fd = connect_timeout(res->ai_addr, res->ai_addrlen, IO_TIMEOUT_SEC);
    freeaddrinfo(res);
    if (fd < 0) {
        log_line("http connect failed host=%s", host);
        return -1;
    }

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: telemetry-agent/1.2\r\n"
                 "Connection: close\r\n\r\n", path, host);
    if (send(fd, req, (size_t)n, 0) < 0) {
        close(fd);
        return -1;
    }

    while (got < sizeof resp - 1) {
        if (!wait_readable(fd, IO_TIMEOUT_SEC))
            break;
        r = recv(fd, resp + got, sizeof resp - 1 - got, 0);
        if (r <= 0)
            break;
        got += (size_t)r;
    }
    resp[got] = '\0';
    close(fd);

    if (sscanf(resp, "HTTP/%*d.%*d %d", &status) == 1)
        log_line("http %s%s -> %d", host, path, status);
    else
        log_line("http %s%s no response", host, path);
    return status;
}

static void dns_lookup(const char *host)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;
    char ip[INET_ADDRSTRLEN] = "?";

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res) {
        log_line("dns %s unresolved", host);
        return;
    }
    sin = (struct sockaddr_in *)res->ai_addr;
    inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof ip);
    log_line("dns %s -> %s", host, ip);
    freeaddrinfo(res);
}

/* ---------- log sync ---------- */

static void sync_log_tail(void)
{
    unsigned char buf[1024];
    long size, off;
    size_t n;
    FILE *f = fopen(LOG_FILE, "rb");

    if (!f)
        return;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    off = size > (long)sizeof buf ? size - (long)sizeof buf : 0;
    fseek(f, off, SEEK_SET);
    n = fread(buf, 1, sizeof buf, f);
    fclose(f);

    if (n == 0)
        return;
    udp_send("172.50.0.1", 5140, buf, n);
    tcp_probe("172.50.0.2", 1883);
}

/* ---------- main ---------- */

int main(void)
{
    time_t start = time(NULL);
    unsigned csum_prev = 0;
    unsigned iter, csum;
    uint32_t rng;
    int readings[SAMPLE_COUNT];
    unsigned char raw[sizeof readings];
    double mean, var, left;
    char summary[128];
    static const char *ext_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
    size_t i;
    int n;

    rng = (uint32_t)(VARIATION_SEED & 0xffffffffu) ^ (uint32_t)(VARIATION_SEED >> 32);
    ensure_dir(LOG_DIR);
    iter = load_state(&csum_prev);
    log_line("agent start iter=%u", iter);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        iter++;

        /* sample readings and compute statistics */
        for (i = 0; i < SAMPLE_COUNT; i++)
            readings[i] = (int)(lcg_next(&rng) % 1000);
        compute_stats(readings, SAMPLE_COUNT, &mean, &var);

        /* checksum over packed readings */
        memcpy(raw, readings, sizeof raw);
        csum = fletcher16(raw, sizeof raw);
        log_line("iter=%u mean=%.2f var=%.2f csum=%04x prev=%04x",
                 iter, mean, var, csum, csum_prev);

        /* internal endpoints */
        n = snprintf(summary, sizeof summary, "dev=gw-07 seq=%u mean=%.2f csum=%04x",
                     iter, mean, csum);
        udp_send("172.50.0.1", 5140, summary, (size_t)n);
        tcp_probe("172.50.0.2", 1883);
        tcp_probe("192.168.1.1", 80);
        http_get("192.168.1.1", "/status");

        /* external endpoints, every third iteration */
        if (iter % 3 == 0) {
            for (i = 0; i < sizeof ext_hosts / sizeof ext_hosts[0]; i++) {
                dns_lookup(ext_hosts[i]);
                http_get(ext_hosts[i], "/");
            }
        }

        /* sync, rotate, persist */
        sync_log_tail();
        rotate_log_if_needed();
        save_state(iter, csum);
        csum_prev = csum;

        left = RUN_SECONDS - difftime(time(NULL), start);
        if (left <= 0)
            break;
        sleep(left < 5.0 ? (unsigned int)left + 1u : 5u);
    }

    log_line("agent stop iter=%u", iter);
    return 0;
}
