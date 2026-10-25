#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdarg.h>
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
#define ITER_SLEEP_SEC    5
#define CONNECT_TMO_MS    1000
#define RECV_TMO_MS       500
#define HTTP_BODY_MAX     4096
#define LOG_PATH          "/tmp/gw_poll.log"
#define LOG_ROTATE_PATH   "/tmp/gw_poll.log.1"
#define LOG_ROTATE_BYTES  4096
#define READINGS_PATH     "/tmp/gw_readings.csv"
#define STATE_PATH       "/tmp/gw_state.cfg"
#define SEED              0x8a8310cbca68ULL

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

static uint64_t rng_state = SEED;

static uint32_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static void log_event(const char *fmt, ...)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

/* Non-blocking connect bounded by timeout_ms. Returns fd or -1. */
static int connect_timeout(int family, const struct sockaddr *sa, socklen_t len, int timeout_ms)
{
    int fd = socket(family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        return -1;
    }

    int rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        fd_set wf;
        FD_ZERO(&wf);
        FD_SET(fd, &wf);
        struct timeval tv;
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        if (select(fd + 1, NULL, &wf, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t el = sizeof err;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) < 0 || err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

/* CoAP-like confirmable GET /status over UDP port 5683. */
static void udp_coap_poll(const char *ip)
{
    struct sockaddr_in sin;
    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = htons(5683);
    if (inet_pton(AF_INET, ip, &sin.sin_addr) != 1)
        return;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    uint16_t mid = (uint16_t)(rng_next() & 0xFFFF);
    unsigned char pkt[13];
    pkt[0] = 0x42;                 /* ver=1, CON, TKL=2 */
    pkt[1] = 0x01;                 /* GET */
    pkt[2] = (unsigned char)(mid >> 8);
    pkt[3] = (unsigned char)(mid & 0xFF);
    pkt[4] = 0xCA;                 /* token */
    pkt[5] = 0xFE;
    pkt[6] = 0xB6;                 /* Uri-Path, length 6 */
    memcpy(pkt + 7, "status", 6);

    if (sendto(fd, pkt, sizeof pkt, 0, (struct sockaddr *)&sin, sizeof sin) < 0) {
        close(fd);
        return;
    }

    fd_set rf;
    FD_ZERO(&rf);
    FD_SET(fd, &rf);
    struct timeval tv;
    tv.tv_sec = RECV_TMO_MS / 1000;
    tv.tv_usec = (RECV_TMO_MS % 1000) * 1000;

    unsigned char resp[256];
    if (select(fd + 1, &rf, NULL, NULL, &tv) > 0) {
        ssize_t n = recv(fd, resp, sizeof resp, 0);
        if (n > 0)
            log_event("coap %s reply=%zd crc=%08x", ip, n, crc32_buf(resp, (size_t)n));
        else
            log_event("coap %s no-reply", ip);
    } else {
        log_event("coap %s timeout", ip);
    }
    close(fd);
}

/* Simple HTTP/1.0 GET; parses status line and checksums the body. */
static void http_get(const char *host, const struct sockaddr *sa, socklen_t len, const char *path)
{
    int fd = connect_timeout(sa->sa_family, sa, len, CONNECT_TMO_MS);
    if (fd < 0) {
        log_event("http %s unreachable", host);
        return;
    }

    char req[512];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: gw-poll/1.0\r\nConnection: close\r\n\r\n",
                     path, host);
    if (n <= 0 || n >= (int)sizeof req || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        log_event("http %s send-failed", host);
        return;
    }

    static unsigned char body[HTTP_BODY_MAX];
    size_t total = 0;
    while (total < HTTP_BODY_MAX - 1) {
        fd_set rf;
        FD_ZERO(&rf);
        FD_SET(fd, &rf);
        struct timeval tv;
        tv.tv_sec = 2;
        tv.tv_usec = 0;
        if (select(fd + 1, &rf, NULL, NULL, &tv) <= 0)
            break;
        ssize_t got = recv(fd, body + total, HTTP_BODY_MAX - 1 - total, 0);
        if (got <= 0)
            break;
        total += (size_t)got;
    }
    close(fd);

    if (total == 0) {
        log_event("http %s no-response", host);
        return;
    }
    body[total] = '\0';

    unsigned status = 0;
    sscanf((char *)body, "HTTP/%*d.%*d %u", &status);
    log_event("http %s status=%u bytes=%zu crc=%08x",
              host, status, total, crc32_buf(body, total));
}

static void tcp_probe_internal(const char *ip)
{
    struct sockaddr_in sin;
    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = htons(8080);
    if (inet_pton(AF_INET, ip, &sin.sin_addr) != 1)
        return;

    int fd = connect_timeout(AF_INET, (struct sockaddr *)&sin, sizeof sin, CONNECT_TMO_MS);
    if (fd < 0) {
        log_event("tcp %s:8080 unreachable", ip);
        return;
    }
    log_event("tcp %s:8080 connected", ip);
    close(fd);
}

static void http_internal(const char *ip)
{
    struct sockaddr_in sin;
    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = htons(80);
    if (inet_pton(AF_INET, ip, &sin.sin_addr) != 1)
        return;
    http_get(ip, (struct sockaddr *)&sin, sizeof sin, "/status");
}

static void dns_and_fetch(const char *host)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    int rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL) {
        log_event("dns %s failed", host);
        return;
    }
    log_event("dns %s resolved", host);
    http_get(host, res->ai_addr, res->ai_addrlen, "/");
    freeaddrinfo(res);
}

/* Generate synthetic readings, parse them back, compute stats, persist. */
static uint32_t process_readings(unsigned iter)
{
    double samples[32];
    char text[512];
    size_t off = 0;

    for (int i = 0; i < 32; i++) {
        samples[i] = 20.0 + (double)(rng_next() % 1000) / 100.0;
        int w = snprintf(text + off, sizeof text - off, "%.2f;", samples[i]);
        if (w < 0 || (size_t)w >= sizeof text - off)
            break;
        off += (size_t)w;
    }

    /* Parse back */
    double parsed[32];
    int count = 0;
    char *p = text;
    while (count < 32 && *p) {
        char *end = NULL;
        double v = strtod(p, &end);
        if (end == p)
            break;
        parsed[count++] = v;
        p = end;
        if (*p == ';')
            p++;
    }

    double mean = 0.0, var = 0.0;
    for (int i = 0; i < count; i++)
        mean += parsed[i];
    if (count > 0)
        mean /= count;
    for (int i = 0; i < count; i++)
        var += (parsed[i] - mean) * (parsed[i] - mean);
    double sd = (count > 1) ? __builtin_sqrt(var / (count - 1)) : 0.0;

    uint32_t crc = crc32_buf((const unsigned char *)text, off);

    FILE *f = fopen(READINGS_PATH, "a");
    if (f) {
        fprintf(f, "%u,%ld,%.3f,%.3f,%08x\n", iter, (long)time(NULL), mean, sd, crc);
        fclose(f);
    }
    return crc;
}

static void maybe_rotate_log(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        unlink(LOG_ROTATE_PATH);
        rename(LOG_PATH, LOG_ROTATE_PATH);
    }
}

/* Read back the readings file, then delete it (occasional cleanup). */
static void readback_and_cleanup(void)
{
    FILE *f = fopen(READINGS_PATH, "r");
    if (!f)
        return;
    char line[128];
    int lines = 0;
    unsigned long sum = 0;
    while (fgets(line, sizeof line, f)) {
        lines++;
        for (char *c = line; *c; c++)
            sum += (unsigned char)*c;
    }
    fclose(f);
    log_event("readback lines=%d checksum=%lu", lines, sum);
    unlink(READINGS_PATH);
}

static unsigned load_state(void)
{
    unsigned iter = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return 0;
    char line[64];
    while (fgets(line, sizeof line, f))
        sscanf(line, "iter=%u", &iter);
    fclose(f);
    return iter;
}

static void save_state(unsigned iter, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iter=%u\nlast_crc=%08x\nseed=%llx\n",
            iter, crc, (unsigned long long)SEED);
    fclose(f);
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);

    time_t start = time(NULL);
    unsigned iter = load_state();
    rng_state ^= (uint64_t)iter;

    while ((long)(time(NULL) - start) < RUN_SECONDS) {
        iter++;
        log_event("iteration %u begin", iter);

        /* Gateway polling of child devices */
        for (size_t i = 0; i < N_INTERNAL; i++) {
            udp_coap_poll(internal_hosts[i]);
            tcp_probe_internal(internal_hosts[i]);
            http_internal(internal_hosts[i]);
        }

        /* External reachability checks */
        for (size_t i = 0; i < N_EXTERNAL; i++)
            dns_and_fetch(external_hosts[i]);

        /* Local data handling */
        uint32_t crc = process_readings(iter);
        maybe_rotate_log();
        if (iter % 6 == 5)
            readback_and_cleanup();

        save_state(iter, crc);

        long elapsed = (long)(time(NULL) - start);
        long remaining = RUN_SECONDS - elapsed;
        if (remaining <= 0)
            break;
        sleep((unsigned)(remaining < ITER_SLEEP_SEC ? remaining : ITER_SLEEP_SEC));
    }

    log_event("gateway poll finished after %u iterations", iter);
    return 0;
}
