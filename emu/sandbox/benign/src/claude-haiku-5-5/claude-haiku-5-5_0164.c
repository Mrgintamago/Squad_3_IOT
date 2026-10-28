/* gateway_poll.c - CoAP-style status poller for child devices (OpenWrt/musl) */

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

#define RUN_SECONDS       120
#define IO_TIMEOUT_SEC    2
#define CONNECT_TIMEOUT   2
#define HTTP_PORT         80
#define COAP_PORT         5683
#define LOG_PATH          "/tmp/gw_poll.log"
#define LOG_PATH_OLD      "/tmp/gw_poll.log.1"
#define READINGS_PATH     "/tmp/gw_readings.csv"
#define STATE_PATH        "/tmp/gw_state.dat"
#define LOG_ROTATE_BYTES  8192
#define READINGS_MAX_BYTES 16384
#define SEED_TEXT         "cc06c5ab67f5"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

typedef struct {
    unsigned int iterations;
    unsigned int polls_ok;
    unsigned int polls_fail;
    unsigned int log_rotations;
} gw_state_t;

typedef struct {
    unsigned long n;
    double sum;
    double sumsq;
    double min;
    double max;
} stats_t;

static gw_state_t g_st;
static uint32_t rng_state;

static uint32_t seed_from_text(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    return h ? h : 1u;
}

static uint32_t rnd(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}

static void stats_init(stats_t *s)
{
    memset(s, 0, sizeof *s);
    s->min = 1e300;
    s->max = -1e300;
}

static void stats_add(stats_t *s, double v)
{
    s->n++;
    s->sum += v;
    s->sumsq += v * v;
    if (v < s->min) s->min = v;
    if (v > s->max) s->max = v;
}

static double stats_mean(const stats_t *s)
{
    return s->n ? s->sum / (double)s->n : 0.0;
}

static double stats_variance(const stats_t *s)
{
    double m;
    double var;
    if (!s->n) return 0.0;
    m = stats_mean(s);
    var = s->sumsq / (double)s->n - m * m;
    return var < 0.0 ? 0.0 : var;
}

static uint16_t fletcher16(const uint8_t *d, size_t n)
{
    uint32_t s1 = 0, s2 = 0;
    size_t i;
    for (i = 0; i < n; i++) {
        s1 = (s1 + d[i]) % 255;
        s2 = (s2 + s1) % 255;
    }
    return (uint16_t)((s2 << 8) | s1);
}

static void rotate_log_if_needed(void)
{
    struct stat sb;
    if (stat(LOG_PATH, &sb) == 0 && sb.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_PATH_OLD);
        if (rename(LOG_PATH, LOG_PATH_OLD) == 0)
            g_st.log_rotations++;
    }
}

static void log_event(const char *tag, const char *msg)
{
    FILE *f;
    rotate_log_if_needed();
    f = fopen(LOG_PATH, "a");
    if (!f) return;
    fprintf(f, "%ld %s %s\n", (long)time(NULL), tag, msg);
    fclose(f);
}

static void load_state(void)
{
    unsigned int a, b, c, d;
    FILE *f = fopen(STATE_PATH, "r");
    if (!f) return;
    if (fscanf(f, "%u %u %u %u", &a, &b, &c, &d) == 4) {
        g_st.iterations = a;
        g_st.polls_ok = b;
        g_st.polls_fail = c;
        g_st.log_rotations = d;
    }
    fclose(f);
}

static void save_state(void)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) return;
    fprintf(f, "%u %u %u %u\n", g_st.iterations, g_st.polls_ok,
            g_st.polls_fail, g_st.log_rotations);
    fclose(f);
}

/* Non-blocking connect bounded by 'sec' seconds. Returns 0 on success. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int sec)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t el = sizeof err;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = sec;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return rc;
}

static ssize_t recv_timeout(int fd, void *buf, size_t len, int sec)
{
    fd_set rfds;
    struct timeval tv;
    int rc;

    FD_ZERO(&rfds);
    FD_SET(fd, &rfds);
    tv.tv_sec = sec;
    tv.tv_usec = 0;
    rc = select(fd + 1, &rfds, NULL, NULL, &tv);
    if (rc <= 0) return -1;
    return recv(fd, buf, len, 0);
}

/* Builds a minimal CoAP GET request with one Uri-Path option. */
static size_t build_coap_get(uint8_t *buf, size_t cap, uint16_t msgid, const char *uri)
{
    size_t n = 0;
    size_t ulen = strlen(uri);
    int i;

    if (ulen > 12 || cap < 8 + ulen) return 0;

    buf[n++] = 0x44;                       /* ver 1, CON, token length 4 */
    buf[n++] = 0x01;                       /* GET */
    buf[n++] = (uint8_t)(msgid >> 8);
    buf[n++] = (uint8_t)(msgid & 0xff);
    for (i = 0; i < 4; i++)
        buf[n++] = (uint8_t)rnd();         /* token */
    buf[n++] = (uint8_t)(0xB0 | ulen);     /* option 11 (Uri-Path) */
    memcpy(buf + n, uri, ulen);
    n += ulen;
    return n;
}

static int coap_poll_udp(const char *ip, uint16_t msgid)
{
    uint8_t pkt[64];
    uint8_t rbuf[128];
    struct sockaddr_in sa;
    size_t n = build_coap_get(pkt, sizeof pkt, msgid, "status");
    int fd;
    int rc = -1;

    if (!n) return -1;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(COAP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) return -1;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;

    if (sendto(fd, pkt, n, 0, (struct sockaddr *)&sa, sizeof sa) == (ssize_t)n) {
        if (recv_timeout(fd, rbuf, sizeof rbuf, IO_TIMEOUT_SEC) > 0)
            rc = 0;
    }
    close(fd);
    return rc;
}

static int tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd;
    int rc;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    rc = connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT);
    close(fd);
    return rc;
}

/* Resolves host (name or numeric IP), sends an HTTP/1.0 GET, returns status code or -1. */
static int http_fetch(const char *host, const char *path, size_t *bytes)
{
    struct addrinfo hints, *res = NULL, *ai;
    char req[256];
    char resp[512];
    int status = -1;
    int fd = -1;
    ssize_t n;

    *bytes = 0;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0) return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) continue;
        if (connect_timeout(fd, ai->ai_addr, ai->ai_addrlen, CONNECT_TIMEOUT) == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) return -1;

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: gw-poll/1.0\r\n"
             "Connection: close\r\n\r\n", path, host);

    if (send(fd, req, strlen(req), 0) >= 0) {
        n = recv_timeout(fd, resp, sizeof resp - 1, IO_TIMEOUT_SEC);
        if (n > 0) {
            char *sp;
            resp[n] = '\0';
            *bytes = (size_t)n;
            if (strncmp(resp, "HTTP/", 5) == 0 && (sp = strchr(resp, ' ')) != NULL)
                status = atoi(sp + 1);
        }
    }
    close(fd);
    return status;
}

static void append_reading(const char *host, int status, size_t bytes)
{
    FILE *f = fopen(READINGS_PATH, "a");
    if (!f) return;
    fprintf(f, "%ld,%s,%d,%lu\n", (long)time(NULL), host, status, (unsigned long)bytes);
    fclose(f);
}

static void record_fetch(const char *host, int status, size_t bytes)
{
    char msg[160];
    if (status > 0) g_st.polls_ok++;
    else g_st.polls_fail++;
    snprintf(msg, sizeof msg, "host=%s status=%d bytes=%lu",
             host, status, (unsigned long)bytes);
    log_event("HTTP", msg);
    append_reading(host, status, bytes);
}

static void poll_round(void)
{
    size_t i;
    char msg[160];

    for (i = 0; i < N_INTERNAL; i++) {
        const char *ip = internal_hosts[i];
        uint16_t mid = (uint16_t)(rnd() & 0xffff);
        int udp_ok = (coap_poll_udp(ip, mid) == 0);
        int tcp_ok = (tcp_probe(ip, HTTP_PORT) == 0);
        size_t bytes = 0;
        int status = http_fetch(ip, "/status", &bytes);

        snprintf(msg, sizeof msg, "host=%s udp=%d tcp=%d", ip, udp_ok, tcp_ok);
        log_event("CHILD", msg);
        record_fetch(ip, status, bytes);
    }

    for (i = 0; i < N_EXTERNAL; i++) {
        size_t bytes = 0;
        int status = http_fetch(external_hosts[i], "/", &bytes);
        record_fetch(external_hosts[i], status, bytes);
    }
}

static void cpu_work(void)
{
    uint8_t buf[256];
    stats_t s;
    char msg[192];
    int i;
    size_t j;

    stats_init(&s);
    for (i = 0; i < 1500; i++) {
        for (j = 0; j < sizeof buf; j++)
            buf[j] = (uint8_t)(rnd() ^ (uint8_t)j);
        stats_add(&s, (double)fletcher16(buf, sizeof buf));
    }
    snprintf(msg, sizeof msg, "checksum n=%lu mean=%.2f var=%.2f min=%.0f max=%.0f",
             s.n, stats_mean(&s), stats_variance(&s), s.min, s.max);
    log_event("CPU", msg);
}

/* Reads back the readings file, computes statistics, and rotates it when it grows too large. */
static void analyze_readings(void)
{
    struct stat sb;
    FILE *f;
    char line[128];
    char host[64];
    stats_t s;
    char msg[192];
    long ts;
    int status;
    unsigned long bytes;

    if (stat(READINGS_PATH, &sb) == 0 && sb.st_size > READINGS_MAX_BYTES) {
        remove(READINGS_PATH);
        return;
    }

    f = fopen(READINGS_PATH, "r");
    if (!f) return;

    stats_init(&s);
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "%ld,%63[^,],%d,%lu", &ts, host, &status, &bytes) == 4)
            stats_add(&s, (double)bytes);
    }
    fclose(f);

    if (s.n) {
        snprintf(msg, sizeof msg, "readings n=%lu mean=%.2f var=%.2f",
                 s.n, stats_mean(&s), stats_variance(&s));
        log_event("STAT", msg);
    }
}

int main(void)
{
    time_t start;
    unsigned int wait;

    signal(SIGPIPE, SIG_IGN);
    rng_state = seed_from_text(SEED_TEXT) | 1u;
    memset(&g_st, 0, sizeof g_st);
    load_state();

    log_event("START", "gateway poll begin");
    start = time(NULL);

    for (;;) {
        time_t elapsed = time(NULL) - start;
        if (elapsed >= RUN_SECONDS) break;

        g_st.iterations++;
        poll_round();
        cpu_work();
        analyze_readings();
        save_state();

        elapsed = time(NULL) - start;
        if (elapsed >= RUN_SECONDS) break;

        wait = 5;
        if ((unsigned long)(RUN_SECONDS - elapsed) < wait)
            wait = (unsigned int)(RUN_SECONDS - elapsed);
        sleep(wait);
    }

    save_state();
    log_event("DONE", "gateway poll complete");
    return 0;
}
