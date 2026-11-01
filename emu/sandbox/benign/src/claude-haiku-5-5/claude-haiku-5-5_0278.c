/*
 * iot_agent.c - benign IoT device telemetry agent (OpenWrt / musl, C99, POSIX only)
 */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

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

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    2
#define IO_TIMEOUT_SEC    2
#define HB_TIMEOUT_SEC    1
#define MISS_LIMIT        3
#define READINGS_N        32
#define HTTP_BUF_SIZE     512
#define HTTP_DRAIN_MAX    4096
#define LOG_ROTATE_BYTES  4096
#define READINGS_MAX_BYTES 65536

#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_BACKUP_PATH   "/tmp/iot_telemetry.log.1"
#define STATE_PATH        "/tmp/iot_state.dat"
#define READINGS_PATH     "/tmp/iot_readings.csv"
#define DEVICE_ID         "ow-sensor-07"

#define HB_PORT           9000
#define TCP_PROBE_PORT    8080
#define HTTP_PORT         80

static const char *controller_ip = "172.50.0.1";
static const char *tcp_probe_ip  = "172.50.0.2";
static const char *gateway_ip    = "192.168.1.1";

static const char *external_hosts[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define EXTERNAL_COUNT (sizeof(external_hosts) / sizeof(external_hosts[0]))

static long elapsed_sec(time_t start)
{
    return (long)(time(NULL) - start);
}

static uint32_t lcg_next(uint32_t *state)
{
    *state = *state * 1103515245u + 12345u;
    return (*state >> 16) & 0x7fffu;
}

static uint16_t fletcher16(const unsigned char *data, size_t len)
{
    uint32_t s1 = 0, s2 = 0;
    size_t i;

    for (i = 0; i < len; i++) {
        s1 = (s1 + data[i]) % 255u;
        s2 = (s2 + s1) % 255u;
    }
    return (uint16_t)((s2 << 8) | s1);
}

static void compute_stats(const int *v, int n, long *mean, long *var)
{
    long sum = 0, sumsq = 0;
    int i;

    for (i = 0; i < n; i++) {
        sum += v[i];
        sumsq += (long)v[i] * v[i];
    }
    *mean = sum / n;
    *var = sumsq / n - (*mean) * (*mean);
}

static void append_log(const char *line)
{
    struct stat st;
    FILE *f;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_BACKUP_PATH);

    f = fopen(LOG_PATH, "a");
    if (f) {
        fputs(line, f);
        fputc('\n', f);
        fclose(f);
    }
}

static void append_readings(unsigned seq, long mean, long var, uint16_t crc)
{
    struct stat st;
    FILE *f;

    if (stat(READINGS_PATH, &st) == 0 && st.st_size > READINGS_MAX_BYTES)
        unlink(READINGS_PATH);

    f = fopen(READINGS_PATH, "a");
    if (f) {
        fprintf(f, "%u,%ld,%ld,%04x\n", seq, mean, var, (unsigned)crc);
        fclose(f);
    }
}

static int count_lines(const char *path)
{
    FILE *f;
    char line[128];
    int count = 0;

    f = fopen(path, "r");
    if (!f)
        return -1;
    while (fgets(line, sizeof line, f))
        count++;
    fclose(f);
    return count;
}

static int save_state(unsigned seq, int missed)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return -1;
    fprintf(f, "seq=%u\nmissed=%d\n", seq, missed);
    return fclose(f) == 0 ? 0 : -1;
}

static int load_state(unsigned *seq, int *missed)
{
    FILE *f = fopen(STATE_PATH, "r");
    int got;

    if (!f)
        return -1;
    got = fscanf(f, "seq=%u\nmissed=%d\n", seq, missed);
    fclose(f);
    return got == 2 ? 0 : -1;
}

static void set_io_timeout(int fd, int secs)
{
    struct timeval tv;

    tv.tv_sec = secs;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags, rc, err = 0, ok = -1;
    socklen_t el = sizeof err;
    fd_set wset;
    struct timeval tv;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, len);
    if (rc == 0) {
        ok = 0;
    } else if (errno == EINPROGRESS) {
        FD_ZERO(&wset);
        FD_SET(fd, &wset);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wset, NULL, &tv) > 0 &&
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) == 0 &&
            err == 0)
            ok = 0;
    }

    fcntl(fd, F_SETFL, flags);
    return ok;
}

static void make_sockaddr(const char *ip, unsigned short port, struct sockaddr_in *sin)
{
    memset(sin, 0, sizeof *sin);
    sin->sin_family = AF_INET;
    sin->sin_port = htons(port);
    inet_pton(AF_INET, ip, &sin->sin_addr);
}

static int resolve_ipv4(const char *name, unsigned short port, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(name, NULL, &hints, &res) != 0 || res == NULL)
        return -1;

    memset(out, 0, sizeof *out);
    memcpy(out, res->ai_addr, sizeof *out);
    out->sin_port = htons(port);
    freeaddrinfo(res);
    return 0;
}

static int tcp_open(const char *ip, unsigned short port)
{
    struct sockaddr_in sin;
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0)
        return -1;
    make_sockaddr(ip, port, &sin);
    if (connect_timeout(fd, (const struct sockaddr *)&sin, sizeof sin, IO_TIMEOUT_SEC) < 0) {
        close(fd);
        return -1;
    }
    set_io_timeout(fd, IO_TIMEOUT_SEC);
    return fd;
}

/* Returns the HTTP status code, or -1 on any failure. */
static int http_get(const struct sockaddr_in *sin, const char *host, const char *path)
{
    char req[256], buf[HTTP_BUF_SIZE];
    int fd, n, status = -1;
    ssize_t r;
    size_t drained = 0;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    if (connect_timeout(fd, (const struct sockaddr *)sin, sizeof *sin, IO_TIMEOUT_SEC) < 0) {
        close(fd);
        return -1;
    }
    set_io_timeout(fd, IO_TIMEOUT_SEC);

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: ow-sensor-agent/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n <= 0 || (size_t)n >= sizeof req || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    r = recv(fd, buf, sizeof buf - 1, 0);
    if (r > 12) {
        buf[r] = '\0';
        if (strncmp(buf, "HTTP/", 5) == 0)
            status = atoi(buf + 9);
    }

    while (r > 0 && drained < HTTP_DRAIN_MAX) {
        r = recv(fd, buf, sizeof buf, 0);
        if (r > 0)
            drained += (size_t)r;
    }

    close(fd);
    return status;
}

int main(void)
{
    time_t start = time(NULL);
    uint32_t rng = (uint32_t)start ^ 0x5A17u;
    unsigned seq = 0;
    int missed = 0;
    int hb, i;
    struct sockaddr_in ctrl, gw, ext;

    load_state(&seq, &missed);

    hb = socket(AF_INET, SOCK_DGRAM, 0);
    if (hb < 0)
        return 0;
    set_io_timeout(hb, HB_TIMEOUT_SEC);
    make_sockaddr(controller_ip, HB_PORT, &ctrl);
    make_sockaddr(gateway_ip, HTTP_PORT, &gw);

    while (elapsed_sec(start) < RUN_SECONDS) {
        int temps[READINGS_N];
        long mean, var;
        uint16_t crc;
        char hb_msg[160], ack[64], line[256];
        ssize_t sent, got = -1;
        int tfd, status;
        unsigned chk_seq = 0;
        int chk_missed = 0;
        long left;

        seq++;

        /* Simulated sensor readings (tenths of a degree) and CPU work. */
        for (i = 0; i < READINGS_N; i++)
            temps[i] = 180 + (int)(lcg_next(&rng) % 150u);
        compute_stats(temps, READINGS_N, &mean, &var);
        crc = fletcher16((const unsigned char *)temps, sizeof temps);

        /* 1. UDP heartbeat to controller, track missed replies. */
        snprintf(hb_msg, sizeof hb_msg,
                 "HB dev=%s seq=%u ts=%ld mean=%ld var=%ld crc=%04x",
                 DEVICE_ID, seq, (long)time(NULL), mean, var, (unsigned)crc);
        sent = sendto(hb, hb_msg, strlen(hb_msg), 0,
                      (struct sockaddr *)&ctrl, sizeof ctrl);
        if (sent > 0)
            got = recvfrom(hb, ack, sizeof ack - 1, 0, NULL, NULL);
        if (got > 0) {
            missed = 0;
        } else {
            missed++;
            if (missed >= MISS_LIMIT)
                append_log("WARN controller heartbeat missed");
        }

        /* 2. TCP connection attempt to internal probe endpoint. */
        tfd = tcp_open(tcp_probe_ip, TCP_PROBE_PORT);
        if (tfd >= 0)
            close(tfd);

        /* 3. Simple HTTP request to gateway. */
        status = http_get(&gw, gateway_ip, "/status");

        /* 4. DNS lookup then HTTP GET for external hosts. */
        for (i = 0; i < (int)EXTERNAL_COUNT; i++) {
            if (elapsed_sec(start) >= RUN_SECONDS)
                break;
            if (resolve_ipv4(external_hosts[i], HTTP_PORT, &ext) == 0)
                http_get(&ext, external_hosts[i], "/");
        }

        /* 5. Local logs, readings, and state file on /tmp. */
        snprintf(line, sizeof line,
                 "seq=%u mean=%ld var=%ld crc=%04x missed=%d gw=%d",
                 seq, mean, var, (unsigned)crc, missed, status);
        append_log(line);
        append_readings(seq, mean, var, crc);

        if (save_state(seq, missed) == 0 &&
            load_state(&chk_seq, &chk_missed) == 0 &&
            chk_seq == seq && chk_missed == missed) {
            snprintf(line, sizeof line, "state verified seq=%u readings=%d",
                     chk_seq, count_lines(READINGS_PATH));
            append_log(line);
        }

        /* Occasionally delete the rotated log backup. */
        if (seq % 10u == 0u)
            unlink(LOG_BACKUP_PATH);

        /* Sleep between iterations without overrunning the budget. */
        left = RUN_SECONDS - elapsed_sec(start);
        if (left > 0)
            sleep((unsigned)(left < LOOP_SLEEP_SEC ? left : LOOP_SLEEP_SEC));
    }

    close(hb);
    printf("iot_agent: %u cycles completed\n", seq);
    return 0;
}
