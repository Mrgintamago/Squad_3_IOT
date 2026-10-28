/*
 * cgw_monitor.c - CoAP-style gateway status poller for OpenWrt (musl libc).
 *
 * Polls child devices, sends telemetry, checks reachability, keeps a small
 * state file and a rotating log under /tmp, then exits after ~120 seconds.
 */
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
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    5
#define COAP_PORT         5683
#define HTTP_PORT         80
#define TLS_PORT          8883
#define CONNECT_TIMEOUT   1
#define IO_TIMEOUT_SEC    1
#define DNS_TIMEOUT_SEC   2
#define LOG_PATH          "/tmp/cgw_telemetry.log"
#define LOG_BACKUP_PATH   "/tmp/cgw_telemetry.log.1"
#define STATE_PATH        "/tmp/cgw_state.dat"
#define LOG_ROTATE_BYTES  4096
#define WINDOW_SIZE       32
#define RX_BUF            512
#define LOG_READ_BUF      8192
#define VARIATION_SEED    0x3d31eace7924ULL

static const char *child_devices[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
#define N_CHILDREN (sizeof child_devices / sizeof child_devices[0])

static const char *ext_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_EXT (sizeof ext_hosts / sizeof ext_hosts[0])

typedef struct {
    uint32_t polls;
    uint32_t ok;
    uint32_t fail;
    uint32_t seq;
} gw_state_t;

typedef struct {
    int min;
    int max;
    long mean;
    long var;
} stats_t;

static uint64_t rng_state = VARIATION_SEED;

static uint32_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static void on_alarm(int sig)
{
    (void)sig;
}

static void log_line(const char *msg)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%ld %s\n", (long)time(NULL), msg);
    fclose(f);
}

static void rotate_log_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        unlink(LOG_BACKUP_PATH);
        rename(LOG_PATH, LOG_BACKUP_PATH);
    }
}

static void load_state(gw_state_t *s)
{
    unsigned p = 0, o = 0, fl = 0, sq = 0;
    memset(s, 0, sizeof *s);

    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return;
    if (fscanf(f, "polls=%u ok=%u fail=%u seq=%u", &p, &o, &fl, &sq) == 4) {
        s->polls = p;
        s->ok = o;
        s->fail = fl;
        s->seq = sq;
    }
    fclose(f);
}

static void save_state(const gw_state_t *s)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "polls=%u ok=%u fail=%u seq=%u\n",
            (unsigned)s->polls, (unsigned)s->ok,
            (unsigned)s->fail, (unsigned)s->seq);
    fclose(f);
}

static uint16_t fletcher16(const unsigned char *d, size_t n)
{
    uint32_t s1 = 0, s2 = 0;
    for (size_t i = 0; i < n; i++) {
        s1 = (s1 + d[i]) % 255;
        s2 = (s2 + s1) % 255;
    }
    return (uint16_t)((s2 << 8) | s1);
}

static uint32_t crc32_bytes(const unsigned char *d, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        crc ^= d[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void window_stats(const int *w, size_t n, stats_t *st)
{
    long sum = 0;
    int mn = w[0], mx = w[0];

    for (size_t i = 0; i < n; i++) {
        sum += w[i];
        if (w[i] < mn)
            mn = w[i];
        if (w[i] > mx)
            mx = w[i];
    }
    st->mean = sum / (long)n;

    long acc = 0;
    for (size_t i = 0; i < n; i++) {
        long d = (long)w[i] - st->mean;
        acc += d * d;
    }
    st->var = acc / (long)n;
    st->min = mn;
    st->max = mx;
}

static void set_io_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int make_addr(const char *ip, uint16_t port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

/* Non-blocking connect bounded by timeout_sec; returns fd or -1. */
static int connect_with_timeout(const char *ip, uint16_t port, int timeout_sec)
{
    struct sockaddr_in sa;
    if (make_addr(ip, port, &sa) != 0)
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
        fd_set wf;
        FD_ZERO(&wf);
        FD_SET(fd, &wf);
        struct timeval tv;
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wf, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }

        int err = 0;
        socklen_t el = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    set_io_timeouts(fd);
    return fd;
}

/* CoAP-like confirmable GET; returns 1 if the child answered with a 2.xx code. */
static int coap_poll(const char *ip, uint16_t mid)
{
    struct sockaddr_in sa;
    unsigned char req[6];
    unsigned char rsp[RX_BUF];
    int ok = 0;

    if (make_addr(ip, COAP_PORT, &sa) != 0)
        return 0;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return 0;
    set_io_timeouts(fd);

    req[0] = 0x42;                         /* ver 1, CON, token length 2 */
    req[1] = 0x01;                         /* code GET */
    req[2] = (unsigned char)(mid >> 8);
    req[3] = (unsigned char)(mid & 0xFF);
    req[4] = 0xA0;
    req[5] = 0x5A;

    if (sendto(fd, req, sizeof req, 0, (struct sockaddr *)&sa, sizeof sa)
        == (ssize_t)sizeof req) {
        ssize_t n = recv(fd, rsp, sizeof rsp, 0);
        if (n >= 4 && (rsp[0] >> 6) == 1 && (rsp[1] >> 5) == 2)
            ok = 1;
    }

    close(fd);
    return ok;
}

static void udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    if (make_addr(ip, COAP_PORT, &sa) != 0)
        return;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    set_io_timeouts(fd);

    sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/* Sends a minimal GET and returns the HTTP status code, or -1. */
static int http_get(int fd, const char *host, uint16_t *csum_out)
{
    char req[256];
    char rx[RX_BUF];
    size_t total = 0;

    int len = snprintf(req, sizeof req,
                       "GET / HTTP/1.0\r\nHost: %s\r\n"
                       "User-Agent: cgw-monitor/1.0\r\n"
                       "Connection: close\r\n\r\n", host);
    if (len <= 0 || len >= (int)sizeof req)
        return -1;
    if (send(fd, req, (size_t)len, 0) != len)
        return -1;

    for (;;) {
        ssize_t n = recv(fd, rx + total, (sizeof rx - 1) - total, 0);
        if (n <= 0)
            break;
        total += (size_t)n;
        if (total >= sizeof rx - 1)
            break;
    }
    rx[total] = '\0';

    if (csum_out)
        *csum_out = fletcher16((unsigned char *)rx, total);

    if (total >= 12 && strncmp(rx, "HTTP/1.", 7) == 0)
        return atoi(rx + 9);
    return -1;
}

/* DNS lookup guarded by SIGALRM so a stuck resolver cannot block forever. */
static int resolve_host(const char *name, char *out, size_t outlen)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    alarm(DNS_TIMEOUT_SEC);
    int rc = getaddrinfo(name, NULL, &hints, &res);
    alarm(0);

    if (rc != 0 || res == NULL)
        return -1;

    struct sockaddr_in *sin = (struct sockaddr_in *)res->ai_addr;
    if (!inet_ntop(AF_INET, &sin->sin_addr, out, (socklen_t)outlen)) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

static int check_external(const char *host, uint16_t *csum)
{
    char ip[INET_ADDRSTRLEN];

    if (resolve_host(host, ip, sizeof ip) != 0)
        return -1;

    int fd = connect_with_timeout(ip, HTTP_PORT, CONNECT_TIMEOUT);
    if (fd < 0)
        return -1;

    int status = http_get(fd, host, csum);
    close(fd);
    return status;
}

/* Re-reads the log file and checksums it, to verify what was written. */
static uint32_t log_readback_crc(void)
{
    static unsigned char buf[LOG_READ_BUF];
    FILE *f = fopen(LOG_PATH, "r");
    if (!f)
        return 0;
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    return crc32_bytes(buf, n);
}

int main(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_alarm;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;                       /* no SA_RESTART: interrupt stuck DNS */
    sigaction(SIGALRM, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    time_t start = time(NULL);
    gw_state_t state;
    load_state(&state);

    int window[WINDOW_SIZE];
    size_t wn = 0;
    uint16_t mid = 1;
    unsigned iter = 0;

    log_line("gateway monitor start");

    for (;;) {
        time_t elapsed = time(NULL) - start;
        if (elapsed >= RUN_SECONDS)
            break;

        iter++;

        /* Simulated sensor reading (tenths of a degree). */
        int reading = 200 + (int)(rng_next() % 800);
        window[wn % WINDOW_SIZE] = reading;
        wn++;
        size_t have = wn < WINDOW_SIZE ? wn : WINDOW_SIZE;

        /* CPU work: statistics and checksum over the window. */
        stats_t st;
        window_stats(window, have, &st);
        uint32_t crc = 0;
        for (int pass = 0; pass < 4; pass++)
            crc ^= crc32_bytes((const unsigned char *)window, have * sizeof(int));

        /* Poll and report to child devices. */
        for (size_t i = 0; i < N_CHILDREN; i++) {
            const char *dev = child_devices[i];
            int ok = coap_poll(dev, mid++);

            char payload[96];
            snprintf(payload, sizeof payload, "dev=%s seq=%u temp=%d.%d",
                     dev, (unsigned)state.seq, reading / 10, reading % 10);
            udp_telemetry(dev, payload);

            /* Parse the payload back as a sanity step. */
            int t_int = 0, t_frac = 0;
            unsigned sq = 0;
            if (sscanf(payload, "dev=%*s seq=%u temp=%d.%d", &sq, &t_int, &t_frac) != 3)
                t_int = t_frac = 0;

            int fd = connect_with_timeout(dev, TLS_PORT, CONNECT_TIMEOUT);
            if (fd >= 0)
                close(fd);

            fd = connect_with_timeout(dev, HTTP_PORT, CONNECT_TIMEOUT);
            if (fd >= 0) {
                http_get(fd, dev, NULL);
                close(fd);
            }

            state.polls++;
            if (ok)
                state.ok++;
            else
                state.fail++;

            (void)sq;
            (void)t_int;
            (void)t_frac;
        }

        /* Check external reachability (DNS then HTTP GET). */
        for (size_t i = 0; i < N_EXT; i++) {
            uint16_t csum = 0;
            int status = check_external(ext_hosts[i], &csum);
            state.polls++;
            if (status > 0)
                state.ok++;
            else
                state.fail++;
        }

        char line[200];
        snprintf(line, sizeof line,
                 "iter=%u mean=%ld var=%ld min=%d max=%d crc=%08lx "
                 "polls=%u ok=%u fail=%u",
                 iter, st.mean, st.var, st.min, st.max, (unsigned long)crc,
                 (unsigned)state.polls, (unsigned)state.ok, (unsigned)state.fail);
        log_line(line);

        state.seq++;

        /* Periodic maintenance: rotate, persist, verify, clean up. */
        if (iter % 10 == 0) {
            rotate_log_if_needed();
            save_state(&state);
        }
        if (iter % 15 == 0) {
            char vb[64];
            snprintf(vb, sizeof vb, "readback crc=%08lx",
                     (unsigned long)log_readback_crc());
            log_line(vb);
        }
        if (iter % 30 == 0)
            unlink(LOG_BACKUP_PATH);

        /* Sleep until the next iteration, but not past the run budget. */
        elapsed = time(NULL) - start;
        if (elapsed >= RUN_SECONDS)
            break;
        unsigned remain = (unsigned)(RUN_SECONDS - elapsed);
        sleep(remain < LOOP_SLEEP_SEC ? remain : LOOP_SLEEP_SEC);
    }

    alarm(0);
    save_state(&state);
    log_line("gateway monitor stop");
    return 0;
}
