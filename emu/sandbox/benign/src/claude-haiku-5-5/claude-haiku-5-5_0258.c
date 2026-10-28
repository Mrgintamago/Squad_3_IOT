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

#define DEVICE_ID           "78d5be4b6fcf"
#define RUN_SECONDS         120
#define ITER_SLEEP_SECONDS  5
#define NET_TIMEOUT_SEC     2
#define MAX_MISSED          3

#define CTRL_IP             "172.50.0.1"
#define CTRL_UDP_PORT       5683
#define PEER_IP             "172.50.0.2"
#define PEER_TCP_PORT       1883
#define GATEWAY_IP          "192.168.1.1"
#define HTTP_PORT           80

#define LOG_PATH            "/tmp/iot_telemetry.log"
#define READ_PATH           "/tmp/iot_readings.dat"
#define STATE_PATH          "/tmp/iot_state.txt"
#define LOG_ROTATE_BYTES    4096
#define READINGS_PER_ITER   32

static const char *ext_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_EXT (sizeof(ext_hosts) / sizeof(ext_hosts[0]))

static unsigned long long g_seq = 0;
static int g_missed = 0;
static uint32_t g_rng = 0x78d5be4bu;

static uint32_t xorshift32(void)
{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 17;
    g_rng ^= g_rng << 5;
    return g_rng;
}

static void set_timeout(int fd, int sec)
{
    struct timeval tv;
    tv.tv_sec = sec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int make_addr(struct sockaddr_in *sa, const char *ip, int port)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons((uint16_t)port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static void append_log(const char *msg)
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
    char old[64];

    if (stat(LOG_PATH, &st) != 0 || st.st_size < LOG_ROTATE_BYTES)
        return;
    snprintf(old, sizeof old, "%s.1", LOG_PATH);
    remove(old);
    rename(LOG_PATH, old);
}

/* UDP heartbeat to the controller; returns 1 if a reply arrived. */
static int udp_heartbeat(void)
{
    struct sockaddr_in dst, from;
    socklen_t flen = sizeof from;
    char pkt[128], buf[128];
    int fd, n, ok = 0;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return 0;
    set_timeout(fd, NET_TIMEOUT_SEC);

    if (make_addr(&dst, CTRL_IP, CTRL_UDP_PORT) == 0) {
        n = snprintf(pkt, sizeof pkt, "HB dev=%s seq=%llu t=%ld missed=%d\n",
                     DEVICE_ID, g_seq, (long)time(NULL), g_missed);
        if (n > 0)
            sendto(fd, pkt, (size_t)n, 0, (struct sockaddr *)&dst, sizeof dst);
        n = (int)recvfrom(fd, buf, sizeof buf, 0, (struct sockaddr *)&from, &flen);
        ok = n > 0;
    }

    close(fd);
    g_seq++;
    if (ok)
        g_missed = 0;
    else
        g_missed++;
    return ok;
}

/* Non-blocking connect with a timeout; returns connected fd or -1. */
static int connect_timeout(const struct sockaddr_in *sa, int sec)
{
    int fd, flags, r, err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    r = connect(fd, (const struct sockaddr *)sa, sizeof *sa);
    if (r < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (r < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = sec;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    set_timeout(fd, sec);
    return fd;
}

/* TCP connection attempt to the peer; returns 1 if connected. */
static int tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd;

    if (make_addr(&sa, ip, port) != 0)
        return 0;
    fd = connect_timeout(&sa, NET_TIMEOUT_SEC);
    if (fd < 0)
        return 0;
    send(fd, "PING\r\n", 6, MSG_NOSIGNAL);
    close(fd);
    return 1;
}

/* Simple HTTP GET; returns number of response bytes read, or -1. */
static long http_get(const struct sockaddr_in *sa, const char *host, const char *path)
{
    char req[256], buf[512];
    long total = 0;
    int fd, n;

    fd = connect_timeout(sa, NET_TIMEOUT_SEC);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
                 "Connection: close\r\n\r\n", path, host);
    if (n > 0 && send(fd, req, (size_t)n, MSG_NOSIGNAL) == n) {
        while (total < 4096 && (n = (int)recv(fd, buf, sizeof buf, 0)) > 0)
            total += n;
    }

    close(fd);
    return total;
}

/* Resolve an IPv4 address for host on port 80. */
static int resolve_ipv4(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;
    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

static void generate_readings(void)
{
    FILE *f = fopen(READ_PATH, "w");
    int i;

    if (!f)
        return;
    for (i = 0; i < READINGS_PER_ITER; i++)
        fprintf(f, "%.3f\n", 18.0 + (double)(xorshift32() % 1500u) / 100.0);
    fclose(f);
}

static void process_readings(void)
{
    FILE *f = fopen(READ_PATH, "r");
    char line[64], msg[160];
    double v, sum = 0.0, sumsq = 0.0, mn = 1e9, mx = -1e9, mean, var;
    uint32_t hash = 2166136261u;
    int count = 0;
    const char *p;

    if (!f)
        return;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "%lf", &v) != 1)
            continue;
        sum += v;
        sumsq += v * v;
        if (v < mn) mn = v;
        if (v > mx) mx = v;
        count++;
        for (p = line; *p; p++) {
            hash ^= (unsigned char)*p;
            hash *= 16777619u;
        }
    }
    fclose(f);

    if (count > 0) {
        mean = sum / count;
        var = sumsq / count - mean * mean;
        snprintf(msg, sizeof msg,
                 "readings n=%d mean=%.3f var=%.4f min=%.3f max=%.3f crc=%08lx",
                 count, mean, var, mn, mx, (unsigned long)hash);
        append_log(msg);
    }
}

static void write_state(void)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "device=%s\nseq=%llu\nmissed=%d\nupdated=%ld\n",
            DEVICE_ID, g_seq, g_missed, (long)time(NULL));
    fclose(f);
}

int main(void)
{
    time_t start = time(NULL);
    unsigned int iter = 0;
    char msg[160];
    struct sockaddr_in sa;
    long elapsed, remaining;
    size_t i;

    for (;;) {
        elapsed = (long)(time(NULL) - start);
        if (elapsed >= RUN_SECONDS)
            break;
        iter++;

        /* Heartbeat to controller */
        {
            int hb = udp_heartbeat();
            snprintf(msg, sizeof msg, "iter=%u heartbeat=%s missed=%d",
                     iter, hb ? "ok" : "timeout", g_missed);
            append_log(msg);
            if (g_missed >= MAX_MISSED)
                append_log("controller unreachable, backing off");
        }

        /* Internal UDP telemetry, TCP probe and gateway HTTP */
        {
            struct sockaddr_in tel;
            if (make_addr(&tel, CTRL_IP, CTRL_UDP_PORT) == 0) {
                int ufd = socket(AF_INET, SOCK_DGRAM, 0);
                if (ufd >= 0) {
                    char tbuf[96];
                    int n = snprintf(tbuf, sizeof tbuf, "TEL dev=%s seq=%llu\n",
                                     DEVICE_ID, g_seq);
                    if (n > 0)
                        sendto(ufd, tbuf, (size_t)n, 0, (struct sockaddr *)&tel, sizeof tel);
                    close(ufd);
                }
            }

            snprintf(msg, sizeof msg, "tcp peer %s:%d probe=%s",
                     PEER_IP, PEER_TCP_PORT,
                     tcp_probe(PEER_IP, PEER_TCP_PORT) ? "connected" : "failed");
            append_log(msg);

            if (make_addr(&sa, GATEWAY_IP, HTTP_PORT) == 0) {
                long n = http_get(&sa, GATEWAY_IP, "/");
                snprintf(msg, sizeof msg, "gateway http bytes=%ld", n);
                append_log(msg);
            }
        }

        /* External DNS lookup followed by HTTP GET */
        for (i = 0; i < N_EXT; i++) {
            if (resolve_ipv4(ext_hosts[i], &sa) == 0) {
                long n = http_get(&sa, ext_hosts[i], "/");
                snprintf(msg, sizeof msg, "external host=%s bytes=%ld", ext_hosts[i], n);
                append_log(msg);
            } else {
                snprintf(msg, sizeof msg, "external host=%s resolve=failed", ext_hosts[i]);
                append_log(msg);
            }
        }

        /* Local file activity and CPU work */
        generate_readings();
        process_readings();
        rotate_log_if_needed();
        write_state();
        if (iter % 5 == 0)
            remove(READ_PATH);

        elapsed = (long)(time(NULL) - start);
        remaining = RUN_SECONDS - elapsed;
        if (remaining <= 0)
            break;
        sleep((unsigned int)(remaining < ITER_SLEEP_SECONDS ? remaining : ITER_SLEEP_SECONDS));
    }

    append_log("run complete");
    return 0;
}
