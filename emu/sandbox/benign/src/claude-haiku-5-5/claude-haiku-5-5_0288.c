/*
 * iotdev_agent.c - benign IoT device telemetry agent (OpenWrt / musl).
 * Sends heartbeats, tracks missed replies, keeps local logs and state in /tmp.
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

#define RUN_SECONDS         120
#define LOOP_PAUSE_SEC      2
#define IO_TIMEOUT_MS      1000
#define CONNECT_TIMEOUT_MS 1500
#define SAMPLES             32
#define LOG_MAX_BYTES     4096
#define LOG_PATH          "/tmp/iotdev_telemetry.log"
#define LOG_ROTATED       "/tmp/iotdev_telemetry.log.1"
#define STATE_PATH        "/tmp/iotdev_state.dat"

#define CONTROLLER_IP     "172.50.0.1"
#define CONTROLLER_PORT   9000
#define PEER_IP           "172.50.0.2"
#define PEER_PORT         8080
#define GATEWAY_IP        "192.168.1.1"
#define HTTP_PORT         80

static const char *external_hosts[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

/* ---------- CPU helpers ---------- */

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

static void stats(const double *v, size_t n, double *mean, double *var)
{
    double s = 0.0, sq = 0.0;
    size_t i;

    for (i = 0; i < n; i++)
        s += v[i];
    *mean = s / (double)n;

    for (i = 0; i < n; i++) {
        double d = v[i] - *mean;
        sq += d * d;
    }
    *var = sq / (double)n;
}

/* ---------- socket helpers ---------- */

static void set_io_timeout(int fd, int ms)
{
    struct timeval tv;

    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0)
        return -1;

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, sa, len);

    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t el = sizeof err;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc > 0 && getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && err == 0)
            rc = 0;
        else
            rc = -1;
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

static int tcp_connect_ip(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0)
        return -1;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);

    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1 ||
        connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT_MS) != 0) {
        close(fd);
        return -1;
    }

    set_io_timeout(fd, IO_TIMEOUT_MS);
    return fd;
}

/* ---------- network tasks ---------- */

/* Returns 1 if the controller replied to the heartbeat, 0 otherwise. */
static int udp_heartbeat(unsigned seq, double mean, uint32_t crc)
{
    struct sockaddr_in sa;
    char msg[128];
    char reply[128];
    int n, ok = 0;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return 0;

    set_io_timeout(fd, IO_TIMEOUT_MS);

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(CONTROLLER_PORT);
    inet_pton(AF_INET, CONTROLLER_IP, &sa.sin_addr);

    n = snprintf(msg, sizeof msg, "HB seq=%u mean=%.2f crc=%08lx\n",
                 seq, mean, (unsigned long)crc);
    if (n > 0 && sendto(fd, msg, (size_t)n, 0,
                        (struct sockaddr *)&sa, sizeof sa) == n) {
        ssize_t r = recvfrom(fd, reply, sizeof reply - 1, 0, NULL, NULL);
        ok = (r > 0);
    }

    close(fd);
    return ok;
}

static void tcp_probe(void)
{
    static const char hello[] = "HELLO iotdev\n";
    int fd = tcp_connect_ip(PEER_IP, PEER_PORT);

    if (fd < 0)
        return;

    send(fd, hello, sizeof hello - 1, 0);
    close(fd);
}

/* Sends a GET on an already connected socket and drains the reply. */
static long http_get_fd(int fd, const char *host, const char *path)
{
    char req[256];
    char buf[512];
    long total = 0;
    int n;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iotdev/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n <= 0 || (size_t)n >= sizeof req)
        return -1;

    if (send(fd, req, (size_t)n, 0) != n)
        return -1;

    for (;;) {
        ssize_t r = recv(fd, buf, sizeof buf, 0);
        if (r <= 0)
            break;
        total += (long)r;
        if (total > 65536)
            break;
    }
    return total;
}

static void gateway_status(void)
{
    int fd = tcp_connect_ip(GATEWAY_IP, HTTP_PORT);

    if (fd < 0)
        return;

    http_get_fd(fd, GATEWAY_IP, "/status");
    close(fd);
}

/*
 * Resolves the host and performs an HTTP GET on port 80.
 * Note: getaddrinfo() is bounded by the resolver's own timeout settings
 * (resolv.conf), it cannot be given a per-call timeout here.
 */
static void fetch_external(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *p;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return;

    for (p = res; p && fd < 0; p = p->ai_next) {
        int s = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (s < 0)
            continue;
        if (connect_timeout(s, p->ai_addr, p->ai_addrlen, CONNECT_TIMEOUT_MS) == 0)
            fd = s;
        else
            close(s);
    }
    freeaddrinfo(res);

    if (fd < 0)
        return;

    set_io_timeout(fd, IO_TIMEOUT_MS);
    http_get_fd(fd, host, "/");
    close(fd);
}

/* ---------- local file helpers (all under /tmp) ---------- */

static void append_log(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");

    if (!f)
        return;
    fprintf(f, "%ld %s\n", (long)time(NULL), line);
    fclose(f);
}

static void rotate_log_if_big(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_MAX_BYTES)
        rename(LOG_PATH, LOG_ROTATED);
}

/* Reads the log back and returns a simple rolling checksum over its contents. */
static uint32_t log_checksum(void)
{
    FILE *f = fopen(LOG_PATH, "rb");
    unsigned char buf[512];
    uint32_t sum = 0;
    size_t n;

    if (!f)
        return 0;

    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        sum = sum * 31u + crc32_buf(buf, n);

    fclose(f);
    return sum;
}

static void save_state(unsigned seq, unsigned missed)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "%u %u\n", seq, missed);
    fclose(f);
}

static void load_state(unsigned *seq, unsigned *missed)
{
    FILE *f = fopen(STATE_PATH, "r");

    *seq = 0;
    *missed = 0;
    if (!f)
        return;
    if (fscanf(f, "%u %u", seq, missed) != 2) {
        *seq = 0;
        *missed = 0;
    }
    fclose(f);
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    unsigned seq, missed;
    unsigned iter = 0;

    signal(SIGPIPE, SIG_IGN);
    load_state(&seq, &missed);
    srand((unsigned)start);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        double readings[SAMPLES];
        double mean, var;
        uint32_t crc, lsum;
        char line[160];
        size_t i;
        int ok;

        /* Simulated sensor readings and their statistics. */
        for (i = 0; i < SAMPLES; i++)
            readings[i] = 18.0 + (double)(rand() % 1500) / 100.0;
        stats(readings, SAMPLES, &mean, &var);
        crc = crc32_buf((const unsigned char *)readings, sizeof readings);

        /* Heartbeat to controller and missed-reply tracking. */
        seq++;
        ok = udp_heartbeat(seq, mean, crc);
        missed = ok ? 0 : missed + 1;

        /* Peer and gateway traffic, then external lookups. */
        tcp_probe();
        gateway_status();
        for (i = 0; i < N_EXTERNAL; i++)
            fetch_external(external_hosts[i]);

        /* Local logging, rotation and read-back. */
        snprintf(line, sizeof line,
                 "seq=%u mean=%.2f var=%.3f crc=%08lx hb=%s missed=%u",
                 seq, mean, var, (unsigned long)crc,
                 ok ? "ok" : "timeout", missed);
        append_log(line);
        rotate_log_if_big();

        lsum = log_checksum();
        snprintf(line, sizeof line, "logsum=%08lx", (unsigned long)lsum);
        append_log(line);

        if (iter % 10 == 9)
            remove(LOG_ROTATED);

        save_state(seq, missed);
        iter++;

        sleep(LOOP_PAUSE_SEC);
    }

    return 0;
}
