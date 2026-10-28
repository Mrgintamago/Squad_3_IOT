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
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS      120
#define LOOP_SLEEP_SEC   2
#define NET_TIMEOUT_SEC  2
#define DNS_TIMEOUT_SEC  3
#define SYNC_EVERY       3
#define ROTATE_BYTES     4096
#define SEED_TAG         0xc155aac22b7cULL

#define LOG_PATH         "/tmp/dev_telemetry.log"
#define LOG_BACKUP       "/tmp/dev_telemetry.log.1"
#define STATE_PATH       "/tmp/dev_state.cfg"
#define READINGS_PATH    "/tmp/dev_readings.csv"

#define TELEMETRY_IP     "172.50.0.1"
#define TELEMETRY_PORT   5140
#define HTTP_PORT        80
#define GATEWAY_IP       "192.168.1.1"
#define PEER_IP          "172.50.0.2"
#define PEER_TCP_PORT    8080

#define MAX_VALUES       256
#define HTTP_BUF         1024

static const char *external_hosts[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};

typedef struct {
    unsigned long iter;
    uint32_t last_crc;
} state_t;

typedef struct {
    double mean;
    double variance;
    double min;
    double max;
} stats_t;

static volatile sig_atomic_t alarm_fired = 0;

static void on_alarm(int sig)
{
    (void)sig;
    alarm_fired = 1;
}

/* ---------- time and log helpers ---------- */

static void now_string(char *buf, size_t len)
{
    time_t t = time(NULL);
    struct tm tmv;
    localtime_r(&t, &tmv);
    strftime(buf, len, "%Y-%m-%d %H:%M:%S", &tmv);
}

static void append_file(const char *path, const char *data, size_t len)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    fwrite(data, 1, len, f);
    fclose(f);
}

static void log_line(const char *msg)
{
    char ts[32], line[512];
    now_string(ts, sizeof ts);
    int n = snprintf(line, sizeof line, "[%s] %s\n", ts, msg);
    if (n > 0 && (size_t)n < sizeof line)
        append_file(LOG_PATH, line, (size_t)n);
}

static void rotate_if_needed(const char *path, const char *backup)
{
    struct stat st;
    if (stat(path, &st) == 0 && st.st_size >= ROTATE_BYTES) {
        remove(backup);
        rename(path, backup);
    }
}

static void rotate_readings(void)
{
    struct stat st;
    if (stat(READINGS_PATH, &st) == 0 && st.st_size >= ROTATE_BYTES)
        remove(READINGS_PATH);
}

/* ---------- state file ---------- */

static void save_state(const state_t *s)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iter=%lu\ncrc=%08lx\n", s->iter, (unsigned long)s->last_crc);
    fclose(f);
}

static void load_state(state_t *s)
{
    char line[64];
    unsigned long v;

    s->iter = 0;
    s->last_crc = 0;

    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "iter=%lu", &v) == 1)
            s->iter = v;
        else if (sscanf(line, "crc=%lx", &v) == 1)
            s->last_crc = (uint32_t)v;
    }
    fclose(f);
}

/* ---------- readings, stats, checksum ---------- */

static void record_readings(unsigned long iter)
{
    char buf[1024];
    size_t off = 0;

    for (int i = 0; i < 8; i++) {
        double v = 20.0 + (double)rand() / RAND_MAX * 15.0;
        int n = snprintf(buf + off, sizeof buf - off, "%lu,%d,%.3f\n", iter, i, v);
        if (n <= 0 || (size_t)n >= sizeof buf - off)
            break;
        off += (size_t)n;
    }
    append_file(READINGS_PATH, buf, off);
}

static size_t read_back_values(double *vals, size_t max)
{
    char line[128];
    size_t n = 0;

    FILE *f = fopen(READINGS_PATH, "r");
    if (!f)
        return 0;
    while (n < max && fgets(line, sizeof line, f)) {
        unsigned long it;
        int idx;
        double v;
        if (sscanf(line, "%lu,%d,%lf", &it, &idx, &v) == 3)
            vals[n++] = v;
    }
    fclose(f);
    return n;
}

static stats_t compute_stats(const double *v, size_t n)
{
    stats_t s = {0.0, 0.0, 0.0, 0.0};
    if (n == 0)
        return s;

    s.min = s.max = v[0];
    double sum = 0.0;
    for (size_t i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < s.min)
            s.min = v[i];
        if (v[i] > s.max)
            s.max = v[i];
    }
    s.mean = sum / (double)n;

    double var = 0.0;
    for (size_t i = 0; i < n; i++) {
        double d = v[i] - s.mean;
        var += d * d;
    }
    s.variance = var / (double)n;
    return s;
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

static size_t read_log_tail(char *out, size_t cap)
{
    FILE *f = fopen(LOG_PATH, "rb");
    if (!f)
        return 0;

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    long start = size > (long)cap - 1 ? size - ((long)cap - 1) : 0;
    fseek(f, start, SEEK_SET);

    size_t n = fread(out, 1, cap - 1, f);
    fclose(f);
    out[n] = '\0';
    return n;
}

/* ---------- networking ---------- */

static int connect_sockaddr(const struct sockaddr *sa, socklen_t salen, int timeout_sec)
{
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, sa, salen);
    if (rc != 0) {
        if (errno != EINPROGRESS)
            goto fail;

        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { timeout_sec, 0 };
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0)
            goto fail;

        int err = 0;
        socklen_t el = sizeof err;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) != 0 || err != 0)
            goto fail;
    }

    fcntl(fd, F_SETFL, flags);

    struct timeval io = { timeout_sec, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
    return fd;

fail:
    close(fd);
    return -1;
}

static int connect_ip(const char *ip, int port, int timeout_sec)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;
    return connect_sockaddr((struct sockaddr *)&sa, sizeof sa, timeout_sec);
}

static int http_request(int fd, const char *method, const char *host, const char *path,
                        const char *body, size_t body_len, char *out, size_t outlen)
{
    char head[512];
    int hn = snprintf(head, sizeof head,
        "%s %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: devtelemetry/1.0\r\n"
        "Content-Type: text/plain\r\nContent-Length: %lu\r\nConnection: close\r\n\r\n",
        method, path, host, (unsigned long)body_len);
    if (hn <= 0 || (size_t)hn >= sizeof head)
        return -1;

    if (send(fd, head, (size_t)hn, 0) != (ssize_t)hn)
        return -1;
    if (body_len > 0 && send(fd, body, body_len, 0) != (ssize_t)body_len)
        return -1;

    size_t got = 0;
    if (out && outlen > 0) {
        while (got + 1 < outlen) {
            ssize_t r = recv(fd, out + got, outlen - got - 1, 0);
            if (r <= 0)
                break;
            got += (size_t)r;
        }
        out[got] = '\0';
    }
    return (int)got;
}

static void send_udp_telemetry(const char *ip, int port, const char *msg)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    struct timeval tv = { NET_TIMEOUT_SEC, 0 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    (void)sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/* Resolve host with a bounded DNS wait, then send an HTTP GET on port 80. */
static int fetch_external(const char *host)
{
    struct sigaction sa, old;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_alarm;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;   /* no SA_RESTART, so a hung getaddrinfo gets interrupted */

    alarm_fired = 0;
    sigaction(SIGALRM, &sa, &old);
    alarm(DNS_TIMEOUT_SEC);

    struct addrinfo hints;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    struct addrinfo *res = NULL;
    int rc = getaddrinfo(host, "80", &hints, &res);

    alarm(0);
    sigaction(SIGALRM, &old, NULL);

    if (rc != 0 || alarm_fired || !res) {
        if (res)
            freeaddrinfo(res);
        return -1;
    }

    int fd = connect_sockaddr(res->ai_addr, res->ai_addrlen, NET_TIMEOUT_SEC);
    freeaddrinfo(res);
    if (fd < 0)
        return -1;

    char resp[HTTP_BUF];
    int got = http_request(fd, "GET", host, "/", NULL, 0, resp, sizeof resp);
    close(fd);
    return got;
}

/* ---------- main ---------- */

int main(void)
{
    srand((unsigned int)(SEED_TAG & 0xffffffffULL));

    state_t st;
    load_state(&st);
    log_line("device agent started");

    time_t start = time(NULL);
    char msg[256], line[384], udp[256], resp[HTTP_BUF], tail[HTTP_BUF];

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        st.iter++;

        rotate_if_needed(LOG_PATH, LOG_BACKUP);
        rotate_readings();

        /* sensor readings: append, read back, summarise */
        record_readings(st.iter);
        double vals[MAX_VALUES];
        size_t n = read_back_values(vals, MAX_VALUES);
        stats_t s = compute_stats(vals, n);

        snprintf(msg, sizeof msg,
                 "iter=%lu n=%lu mean=%.3f var=%.3f min=%.3f max=%.3f",
                 st.iter, (unsigned long)n, s.mean, s.variance, s.min, s.max);

        uint32_t crc = crc32_buf((const unsigned char *)msg, strlen(msg));
        st.last_crc = crc;

        snprintf(line, sizeof line, "%s crc=%08lx", msg, (unsigned long)crc);
        log_line(line);

        /* UDP telemetry to the internal collector */
        snprintf(udp, sizeof udp,
                 "{\"dev\":\"node\",\"seq\":%lu,\"crc\":\"%08lx\"}",
                 st.iter, (unsigned long)crc);
        send_udp_telemetry(TELEMETRY_IP, TELEMETRY_PORT, udp);

        /* TCP connection attempt to the internal peer */
        int fd = connect_ip(PEER_IP, PEER_TCP_PORT, NET_TIMEOUT_SEC);
        if (fd >= 0) {
            (void)send(fd, "HELLO\n", 6, 0);
            close(fd);
            log_line("peer tcp ok");
        } else {
            log_line("peer tcp unreachable");
        }

        /* simple HTTP GET to the gateway */
        fd = connect_ip(GATEWAY_IP, HTTP_PORT, NET_TIMEOUT_SEC);
        if (fd >= 0) {
            int got = http_request(fd, "GET", GATEWAY_IP, "/status", NULL, 0, resp, sizeof resp);
            close(fd);
            snprintf(line, sizeof line, "gateway status bytes=%d", got);
            log_line(line);
        } else {
            log_line("gateway unreachable");
        }

        /* external DNS lookups followed by HTTP GET */
        for (size_t h = 0; h < sizeof external_hosts / sizeof external_hosts[0]; h++) {
            int got = fetch_external(external_hosts[h]);
            snprintf(line, sizeof line, "external %s bytes=%d", external_hosts[h], got);
            log_line(line);
        }

        /* periodic sync of the log tail to the collector */
        if (st.iter % SYNC_EVERY == 0) {
            size_t tl = read_log_tail(tail, sizeof tail);
            int sfd = connect_ip(TELEMETRY_IP, HTTP_PORT, NET_TIMEOUT_SEC);
            if (sfd >= 0) {
                http_request(sfd, "POST", TELEMETRY_IP, "/api/logs", tail, tl, resp, sizeof resp);
                close(sfd);
                log_line("log sync attempted");
            }
        }

        save_state(&st);
        sleep(LOOP_SLEEP_SEC);
    }

    log_line("device agent stopping");
    save_state(&st);
    return 0;
}
