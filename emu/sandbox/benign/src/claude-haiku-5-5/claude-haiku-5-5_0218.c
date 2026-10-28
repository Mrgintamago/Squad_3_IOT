/* iotdev_agent.c - benign IoT device heartbeat/telemetry agent for OpenWrt (musl libc). */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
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

#define RUN_SECONDS        120
#define LOOP_SLEEP_SEC     2
#define NET_TIMEOUT_SEC    2
#define MAX_MISSED_REPLIES 3
#define CONTROLLER_IP      "172.50.0.1"
#define CONTROLLER_PORT    5000
#define TELEMETRY_PORT     9999
#define HTTP_PORT          80
#define MAX_HTTP_BYTES     65536
#define DATA_DIR           "/tmp/iotdev"
#define LOG_PATH           DATA_DIR "/telemetry.log"
#define LOG_OLD_PATH       DATA_DIR "/telemetry.log.1"
#define STATE_PATH         DATA_DIR "/state.txt"
#define STATE_TMP_PATH     DATA_DIR "/state.tmp"
#define LOG_ROTATE_BYTES   4096
#define WINDOW             16
#define SEED               0x3a28b4bee384ULL

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    double mean;
    double var;
} stats_t;

static uint64_t rng_state = SEED;

static uint64_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 11) / (double)(1ULL << 53);
}

static time_t now_sec(void)
{
    return time(NULL);
}

/* ---------- CPU work: checksum and statistics ---------- */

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

static stats_t compute_stats(const double *v, size_t n)
{
    stats_t s;
    double sum = 0.0, acc = 0.0, d;
    size_t i;

    s.mean = 0.0;
    s.var = 0.0;
    if (n == 0)
        return s;

    for (i = 0; i < n; i++)
        sum += v[i];
    s.mean = sum / (double)n;

    for (i = 0; i < n; i++) {
        d = v[i] - s.mean;
        acc += d * d;
    }
    s.var = acc / (double)n;
    return s;
}

/* ---------- Local file handling (confined to DATA_DIR under /tmp) ---------- */

static void ensure_data_dir(void)
{
    if (mkdir(DATA_DIR, 0755) != 0 && errno != EEXIST) {
        /* Quiet failure: logging simply will not succeed. */
    }
}

static void append_line(const char *path, const char *line)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

static long file_size(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0)
        return 0;
    return (long)st.st_size;
}

static void rotate_log_if_needed(void)
{
    if (file_size(LOG_PATH) > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_OLD_PATH); /* replaces the previous rotation */
}

static uint32_t verify_log_readback(void)
{
    static unsigned char buf[8192];
    FILE *f = fopen(LOG_PATH, "r");
    size_t n;
    uint32_t crc;

    if (!f)
        return 0;
    n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    crc = crc32_buf(buf, n);
    return crc;
}

static void write_state(unsigned long seq, int missed, uint32_t crc)
{
    FILE *f = fopen(STATE_TMP_PATH, "w");
    if (!f)
        return;
    fprintf(f, "seq=%lu\nmissed=%d\ncrc=%08lx\nts=%ld\n",
            seq, missed, (unsigned long)crc, (long)now_sec());
    fclose(f);
    rename(STATE_TMP_PATH, STATE_PATH);
}

/* ---------- Networking helpers (all operations have timeouts) ---------- */

static int make_addr(const char *ip, uint16_t port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static void send_udp_telemetry(const char *ip, const char *msg, size_t len)
{
    struct sockaddr_in sa;
    int fd;

    if (make_addr(ip, TELEMETRY_PORT, &sa) != 0)
        return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    sendto(fd, msg, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/* Non-blocking connect bounded by timeout_sec; returns connected fd or -1. */
static int connect_with_timeout(const struct sockaddr *sa, socklen_t len, int timeout_sec)
{
    int fd, flags, rc, err = 0;
    socklen_t el = sizeof err;
    fd_set wfds;
    struct timeval tv;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc != 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc != 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    /* Back to blocking mode; bound I/O with socket timeouts. */
    fcntl(fd, F_SETFL, flags);
    tv.tv_sec = timeout_sec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

/* Heartbeat over UDP; returns 1 if the controller replied in time. */
static int heartbeat(unsigned long seq)
{
    struct sockaddr_in sa;
    struct timeval tv;
    char msg[96], reply[128];
    int fd, n, got = 0;

    if (make_addr(CONTROLLER_IP, CONTROLLER_PORT, &sa) != 0)
        return 0;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return 0;

    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

    n = snprintf(msg, sizeof msg, "HB seq=%lu ts=%ld\n", seq, (long)now_sec());
    if (n > 0 && sendto(fd, msg, (size_t)n, 0, (struct sockaddr *)&sa, sizeof sa) == n) {
        if (recv(fd, reply, sizeof reply, 0) > 0)
            got = 1;
    }
    close(fd);
    return got;
}

static int tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sa;
    int fd;

    if (make_addr(ip, port, &sa) != 0)
        return 0;
    fd = connect_with_timeout((struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_SEC);
    if (fd < 0)
        return 0;
    close(fd);
    return 1;
}

/* Simple HTTP/1.0 GET on an already-resolved address; returns bytes received or -1. */
static long http_get(const struct sockaddr *sa, socklen_t len, const char *host, const char *path)
{
    char req[256], buf[512];
    long total = -1;
    ssize_t r;
    int n, fd;

    fd = connect_with_timeout(sa, len, NET_TIMEOUT_SEC);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iotdev-agent/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n > 0 && send(fd, req, (size_t)n, 0) == n) {
        total = 0;
        while ((r = recv(fd, buf, sizeof buf, 0)) > 0) {
            total += r;
            if (total >= MAX_HTTP_BYTES)
                break;
        }
    }
    close(fd);
    return total;
}

/* Resolve an external host by name, then fetch it on port 80. */
static long contact_external(const char *host)
{
    struct addrinfo hints, *res = NULL;
    long bytes = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return -1;

    bytes = http_get(res->ai_addr, res->ai_addrlen, host, "/");
    freeaddrinfo(res);
    return bytes;
}

/* ---------- Main loop ---------- */

int main(void)
{
    time_t start = now_sec();
    unsigned long seq = 0;
    int missed = 0;
    double window[WINDOW];
    size_t wcount = 0, wpos = 0, i;
    uint32_t last_crc = 0;

    ensure_data_dir();

    while ((now_sec() - start) < RUN_SECONDS) {
        char line[256], msg[96];
        double reading;
        stats_t st;
        int n;
        struct sockaddr_in sa;
        seq++;

        /* 1. Heartbeat and missed-reply tracking. */
        if (heartbeat(seq)) {
            missed = 0;
        } else {
            missed++;
            if (missed >= MAX_MISSED_REPLIES)
                append_line(LOG_PATH, "WARN controller not responding\n");
        }

        /* 2. Sensor reading, rolling statistics and checksum. */
        reading = 20.0 + 5.0 * rng_unit();
        window[wpos] = reading;
        wpos = (wpos + 1) % WINDOW;
        if (wcount < WINDOW)
            wcount++;
        st = compute_stats(window, wcount);

        n = snprintf(line, sizeof line,
                     "seq=%lu ts=%ld temp=%.2f mean=%.3f var=%.4f missed=%d\n",
                     seq, (long)now_sec(), reading, st.mean, st.var, missed);
        if (n > 0) {
            append_line(LOG_PATH, line);
            last_crc = crc32_buf((const unsigned char *)line, (size_t)n);
        }

        /* 3. UDP telemetry, TCP probe and HTTP request to internal hosts. */
        for (i = 0; i < N_INTERNAL; i++) {
            n = snprintf(msg, sizeof msg, "TELEM seq=%lu temp=%.2f\n", seq, reading);
            if (n > 0)
                send_udp_telemetry(internal_hosts[i], msg, (size_t)n);

            tcp_probe(internal_hosts[i], HTTP_PORT);

            if (make_addr(internal_hosts[i], HTTP_PORT, &sa) == 0) {
                http_get((struct sockaddr *)&sa, sizeof sa, internal_hosts[i], "/status");
            }
        }

        /* 4. DNS lookup and HTTP GET for external hosts. */
        for (i = 0; i < N_EXTERNAL; i++) {
            long bytes = contact_external(external_hosts[i]);
            n = snprintf(line, sizeof line, "ext host=%s bytes=%ld\n", external_hosts[i], bytes);
            if (n > 0)
                append_line(LOG_PATH, line);
        }

        /* 5. File maintenance: rotate, read back, prune old rotation. */
        rotate_log_if_needed();
        if (seq % 5 == 0)
            last_crc = verify_log_readback();
        if (seq % 10 == 0)
            remove(LOG_OLD_PATH);

        write_state(seq, missed, last_crc);

        sleep(LOOP_SLEEP_SEC);
    }

    write_state(seq, missed, last_crc);
    return 0;
}
