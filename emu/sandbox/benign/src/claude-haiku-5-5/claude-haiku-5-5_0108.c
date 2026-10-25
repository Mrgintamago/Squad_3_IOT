/*
 * iot_agent.c - sensor telemetry agent for OpenWrt gateways (C99, musl).
 * Sends heartbeats to the controller, reports readings, and keeps a small
 * rotating log under /tmp. Runs for about 120 seconds, then exits with 0.
 */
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

#define DEVICE_SEED      "0db98b7ccb22"
#define RUN_SECONDS      120
#define LOOP_SLEEP_SEC   2
#define NET_TIMEOUT_SEC  1
#define MAX_MISSED       3
#define ROTATE_BYTES     2048

#define WORK_DIR         "/tmp/iot_agent"
#define READINGS_PATH    WORK_DIR "/readings.log"
#define ROTATED_PATH     WORK_DIR "/readings.log.1"
#define STATE_PATH       WORK_DIR "/state.dat"
#define STATE_TMP_PATH   WORK_DIR "/state.dat.tmp"
#define LOG_PATH         WORK_DIR "/agent.log"

#define CONTROLLER_IP    "172.50.0.1"
#define CONTROLLER_PORT  5683
#define TELEMETRY_PORT   5514
#define TCP_PROBE_IP     "172.50.0.2"
#define TCP_PROBE_PORT   80
#define GATEWAY_IP       "192.168.1.1"
#define HTTP_PORT        80

static const char *const ext_hosts[] = {
    "www.google.com", "www.bing.com", "example.com"
};
#define EXT_COUNT (sizeof(ext_hosts) / sizeof(ext_hosts[0]))

static uint32_t rng_state;

static uint32_t rng_next(void)
{
    rng_state = rng_state * 1103515245u + 12345u;
    return (rng_state >> 16) & 0x7fffu;
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    return ~crc;
}

static int append_file(const char *path, const char *data, size_t len)
{
    ssize_t w;
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);

    if (fd < 0)
        return -1;
    w = write(fd, data, len);
    close(fd);
    return (w == (ssize_t)len) ? 0 : -1;
}

static int write_state(const char *tmp, const char *final, const char *data, size_t len)
{
    ssize_t w;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);

    if (fd < 0)
        return -1;
    w = write(fd, data, len);
    close(fd);
    if (w != (ssize_t)len) {
        unlink(tmp);
        return -1;
    }
    return rename(tmp, final);
}

static long read_file(const char *path, char *buf, size_t cap)
{
    size_t used = 0;
    ssize_t n;
    int fd = open(path, O_RDONLY);

    if (fd < 0)
        return -1;
    while (used + 1 < cap) {
        n = read(fd, buf + used, cap - 1 - used);
        if (n <= 0)
            break;
        used += (size_t)n;
    }
    close(fd);
    buf[used] = '\0';
    return (long)used;
}

static void set_timeouts(int fd, int sec)
{
    struct timeval tv;

    tv.tv_sec = sec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int sec)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc, err = 0;
    socklen_t el = sizeof(err);
    fd_set wfds;
    struct timeval tv;

    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        fcntl(fd, F_SETFL, flags);
        return -1;
    }
    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = sec;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) {
            fcntl(fd, F_SETFL, flags);
            errno = err;
            return -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return 0;
}

static int udp_exchange(const char *ip, uint16_t port, const char *msg, size_t msglen,
                        char *reply, size_t replylen)
{
    struct sockaddr_in sa;
    ssize_t n;
    int fd, got = -1;

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    set_timeouts(fd, NET_TIMEOUT_SEC);

    n = sendto(fd, msg, msglen, 0, (struct sockaddr *)&sa, sizeof(sa));
    if (n != (ssize_t)msglen) {
        close(fd);
        return -1;
    }
    if (!reply) {
        close(fd);
        return (int)n;
    }
    n = recv(fd, reply, replylen - 1, 0);
    if (n > 0) {
        reply[n] = '\0';
        got = (int)n;
    }
    close(fd);
    return got;
}

static int tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sa;
    int fd, rc;

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_timeouts(fd, NET_TIMEOUT_SEC);
    rc = connect_timeout(fd, (struct sockaddr *)&sa, sizeof(sa), NET_TIMEOUT_SEC);
    close(fd);
    return rc;
}

static int http_get(const struct sockaddr_in *dst, const char *host, const char *path, int *status)
{
    char req[256], resp[512];
    int n, fd;
    ssize_t got;
    const char *sp;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_timeouts(fd, NET_TIMEOUT_SEC);

    if (connect_timeout(fd, (const struct sockaddr *)dst, sizeof(*dst), NET_TIMEOUT_SEC) < 0) {
        close(fd);
        return -1;
    }

    n = snprintf(req, sizeof(req),
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/1.0\r\n"
                 "Connection: close\r\n\r\n", path, host);
    if (n <= 0 || (size_t)n >= sizeof(req)) {
        close(fd);
        return -1;
    }
    if (send(fd, req, (size_t)n, 0) != (ssize_t)n) {
        close(fd);
        return -1;
    }

    got = recv(fd, resp, sizeof(resp) - 1, 0);
    close(fd);
    if (got <= 0)
        return -1;

    resp[got] = '\0';
    *status = 0;
    if (strncmp(resp, "HTTP/", 5) == 0) {
        sp = strchr(resp, ' ');
        if (sp)
            *status = atoi(sp + 1);
    }
    return 0;
}

static int fetch_external(const char *host)
{
    struct addrinfo hints, *res = NULL, *ai;
    struct sockaddr_in *sa;
    int status = 0, result = -1;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        if (ai->ai_family != AF_INET || ai->ai_addrlen < sizeof(struct sockaddr_in))
            continue;
        sa = (struct sockaddr_in *)ai->ai_addr;
        sa->sin_port = htons(HTTP_PORT);
        if (http_get(sa, host, "/", &status) == 0) {
            result = status;
            break;
        }
    }
    freeaddrinfo(res);
    return result;
}

int main(void)
{
    char dev_id[32], line[192], report[256], reply[64];
    static char buf[4096];
    struct sockaddr_in gw;
    unsigned long long seed_val;
    uint32_t seq = 0;
    int missed = 0, replies = 0, iter = 0, n;
    time_t start = time(NULL);

    seed_val = strtoull(DEVICE_SEED, NULL, 16);
    rng_state = (uint32_t)(seed_val ^ (seed_val >> 32));
    snprintf(dev_id, sizeof(dev_id), "dev-%s", DEVICE_SEED);

    mkdir(WORK_DIR, 0755);
    n = snprintf(line, sizeof(line), "agent start dev=%s\n", dev_id);
    append_file(LOG_PATH, line, (size_t)n);

    memset(&gw, 0, sizeof(gw));
    gw.sin_family = AF_INET;
    gw.sin_port = htons(HTTP_PORT);
    inet_pton(AF_INET, GATEWAY_IP, &gw.sin_addr);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        time_t now = time(NULL);
        double temp = 20.0 + (rng_next() % 1500) / 100.0;
        double hum = 30.0 + (rng_next() % 4000) / 100.0;
        int status = 0;

        seq++;
        iter++;

        /* 1. heartbeat to controller, track missed replies */
        n = snprintf(report, sizeof(report), "HB dev=%s seq=%u ts=%ld temp=%.2f\n",
                     dev_id, seq, (long)now, temp);
        if (udp_exchange(CONTROLLER_IP, CONTROLLER_PORT, report, (size_t)n,
                         reply, sizeof(reply)) > 0 && strncmp(reply, "ACK", 3) == 0) {
            replies++;
            missed = 0;
        } else {
            missed++;
            if (missed >= MAX_MISSED) {
                n = snprintf(line, sizeof(line), "ts=%ld controller silent missed=%d\n",
                             (long)now, missed);
                append_file(LOG_PATH, line, (size_t)n);
            }
        }

        /* 2. telemetry datagram and internal probes */
        n = snprintf(report, sizeof(report), "TEL dev=%s seq=%u hum=%.2f\n",
                     dev_id, seq, hum);
        udp_exchange(CONTROLLER_IP, TELEMETRY_PORT, report, (size_t)n, NULL, 0);
        tcp_probe(TCP_PROBE_IP, TCP_PROBE_PORT);
        http_get(&gw, GATEWAY_IP, "/", &status);

        /* 3. external DNS lookup and HTTP GET, every 5th iteration */
        if (iter % 5 == 1) {
            size_t i;
            for (i = 0; i < EXT_COUNT; i++) {
                int st = fetch_external(ext_hosts[i]);
                n = snprintf(line, sizeof(line), "ts=%ld ext host=%s status=%d\n",
                             (long)now, ext_hosts[i], st);
                append_file(LOG_PATH, line, (size_t)n);
            }
        }

        /* 4. store reading, rotate when large, prune old rotation */
        n = snprintf(line, sizeof(line), "ts=%ld temp=%.2f hum=%.2f seq=%u\n",
                     (long)now, temp, hum, seq);
        append_file(READINGS_PATH, line, (size_t)n);

        {
            struct stat st;
            if (stat(READINGS_PATH, &st) == 0 && st.st_size > ROTATE_BYTES)
                rename(READINGS_PATH, ROTATED_PATH);
        }
        if (iter % 10 == 0)
            unlink(ROTATED_PATH);

        /* 5. read readings back, checksum and statistics */
        if (read_file(READINGS_PATH, buf, sizeof(buf)) > 0) {
            uint32_t crc = crc32_buf((const unsigned char *)buf, strlen(buf));
            double sum = 0.0, sumsq = 0.0, t, mean, var;
            int count = 0;
            char *p = buf, *nl;

            while (*p) {
                nl = strchr(p, '\n');
                if (nl)
                    *nl = '\0';
                if (sscanf(p, "ts=%*ld temp=%lf", &t) == 1) {
                    sum += t;
                    sumsq += t * t;
                    count++;
                }
                if (!nl)
                    break;
                p = nl + 1;
            }

            if (count > 0) {
                mean = sum / count;
                var = sumsq / count - mean * mean;
                if (var < 0.0)
                    var = 0.0;
                n = snprintf(line, sizeof(line),
                             "ts=%ld stats n=%d mean=%.3f var=%.4f crc=%08lx\n",
                             (long)now, count, mean, var, (unsigned long)crc);
                append_file(LOG_PATH, line, (size_t)n);
            }
        }

        /* 6. persist small state file atomically */
        n = snprintf(line, sizeof(line), "device=%s seq=%u replies=%d missed=%d\n",
                     dev_id, seq, replies, missed);
        write_state(STATE_TMP_PATH, STATE_PATH, line, (size_t)n);

        /* 7. sleep, bounded by the total run time */
        {
            time_t left = RUN_SECONDS - (time(NULL) - start);
            unsigned int nap = LOOP_SLEEP_SEC;

            if (left <= 0)
                break;
            if ((time_t)nap > left)
                nap = (unsigned int)left;
            sleep(nap);
        }
    }

    n = snprintf(line, sizeof(line), "agent stop seq=%u replies=%d\n", seq, replies);
    append_file(LOG_PATH, line, (size_t)n);
    unlink(STATE_TMP_PATH);
    return 0;
}
