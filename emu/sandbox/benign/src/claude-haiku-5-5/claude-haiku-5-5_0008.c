/*
 * iot_heartbeat.c - heartbeat, telemetry and log-maintenance task for an
 * OpenWrt (musl) embedded device. Runs for about RUN_SECONDS and exits 0.
 *
 * Build: <toolchain>-gcc -std=c99 -Wall -Wextra -O2 -o iot_heartbeat iot_heartbeat.c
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
#define DEVICE_SEED         0x721cc8ba1d1bULL
#define CONNECT_TIMEOUT_S   2
#define IO_TIMEOUT_S        2
#define HB_TIMEOUT_S        1
#define MAX_MISSED          3
#define HB_MAGIC            0x49545648u   /* "ITVH" */
#define READINGS_PER_CYCLE  32
#define LOG_ROTATE_BYTES    4096L
#define LOG_PATH            "/tmp/iot_telemetry.log"
#define LOG_ROTATED_PATH    "/tmp/iot_telemetry.log.1"
#define STATE_PATH          "/tmp/iot_state.dat"
#define CONTROLLER_IP       "172.50.0.1"
#define CONTROLLER_PORT     5005
#define TELEMETRY_PORT      5006
#define HTTP_PORT           80

static const char *telemetry_ips[] = { "172.50.0.2", "192.168.1.1" };
static const char *tcp_probe_ips[] = { "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static uint64_t rng_state = DEVICE_SEED;

struct dev_state {
    uint32_t seq;
    uint32_t missed;
};

/* ---------- small utilities ---------- */

static uint32_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state & 0xffffffffu);
}

static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t crc = 0xffffffffu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= buf[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void pack_u32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
}

static uint32_t unpack_u32(const unsigned char *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static time_t now_sec(void)
{
    return time(NULL);
}

static int time_left(time_t start)
{
    return RUN_SECONDS - (int)(now_sec() - start);
}

/* ---------- networking ---------- */

static void set_socket_timeouts(int fd, int seconds)
{
    struct timeval tv;

    tv.tv_sec = seconds;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int make_addr(struct sockaddr_in *sin, const char *ip, uint16_t port)
{
    memset(sin, 0, sizeof *sin);
    sin->sin_family = AF_INET;
    sin->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sin->sin_addr) == 1 ? 0 : -1;
}

/* Connect with a bounded timeout. Returns a blocking socket or -1. */
static int connect_bounded(const struct sockaddr *sa, socklen_t salen, int seconds)
{
    int fd, flags, err = 0;
    socklen_t errlen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, sa, salen) < 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = seconds;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &errlen);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    set_socket_timeouts(fd, IO_TIMEOUT_S);
    return fd;
}

/* Heartbeat: send a 16-byte frame to the controller and expect an echo. */
static int heartbeat(uint32_t seq, uint32_t uptime)
{
    struct sockaddr_in sin;
    unsigned char out[16], in[16];
    ssize_t n;
    int fd, ok = 0;

    if (make_addr(&sin, CONTROLLER_IP, CONTROLLER_PORT) != 0)
        return 0;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return 0;
    set_socket_timeouts(fd, HB_TIMEOUT_S);

    pack_u32(out, HB_MAGIC);
    pack_u32(out + 4, seq);
    pack_u32(out + 8, uptime);
    pack_u32(out + 12, crc32_buf(out, 12));

    if (sendto(fd, out, sizeof out, 0, (struct sockaddr *)&sin, sizeof sin)
            == (ssize_t)sizeof out) {
        n = recvfrom(fd, in, sizeof in, 0, NULL, NULL);
        if (n == (ssize_t)sizeof in &&
            unpack_u32(in) == HB_MAGIC &&
            unpack_u32(in + 4) == seq &&
            unpack_u32(in + 12) == crc32_buf(in, 12))
            ok = 1;
    }

    close(fd);
    return ok;
}

/* Fire-and-forget UDP telemetry datagram. */
static void send_telemetry(const char *ip, const char *payload, size_t len)
{
    struct sockaddr_in sin;
    int fd;

    if (make_addr(&sin, ip, TELEMETRY_PORT) != 0)
        return;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    set_socket_timeouts(fd, IO_TIMEOUT_S);
    sendto(fd, payload, len, 0, (struct sockaddr *)&sin, sizeof sin);
    close(fd);
}

/* Attempt a TCP connection and close it immediately. */
static int tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sin;
    int fd;

    if (make_addr(&sin, ip, port) != 0)
        return -1;

    fd = connect_bounded((struct sockaddr *)&sin, sizeof sin, CONNECT_TIMEOUT_S);
    if (fd < 0)
        return -1;
    close(fd);
    return 0;
}

/* Send a minimal HTTP/1.0 GET and return the status code, or -1. */
static int http_get(int fd, const char *host, const char *path)
{
    char req[256];
    char resp[512];
    int len, n, total = 0, status = -1;

    len = snprintf(req, sizeof req,
                   "GET %s HTTP/1.0\r\nHost: %s\r\n"
                   "User-Agent: iot-agent/1.0\r\nConnection: close\r\n\r\n",
                   path, host);
    if (len < 0 || (size_t)len >= sizeof req)
        return -1;
    if (send(fd, req, (size_t)len, 0) != len)
        return -1;

    while (total < (int)sizeof resp) {
        n = (int)recv(fd, resp + total, sizeof resp - (size_t)total, 0);
        if (n <= 0)
            break;
        total += n;
    }

    if (total >= 12 && memcmp(resp, "HTTP/1.", 7) == 0)
        status = atoi(resp + 9);
    return status;
}

static int fetch_internal(const char *ip)
{
    struct sockaddr_in sin;
    int fd, status;

    if (make_addr(&sin, ip, HTTP_PORT) != 0)
        return -1;

    fd = connect_bounded((struct sockaddr *)&sin, sizeof sin, CONNECT_TIMEOUT_S);
    if (fd < 0)
        return -1;
    status = http_get(fd, ip, "/");
    close(fd);
    return status;
}

/* Resolve a host, then fetch "/" over plain HTTP on port 80. */
static int fetch_external(const char *host)
{
    struct addrinfo hints, *res = NULL;
    int fd, status, rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;

    fd = connect_bounded(res->ai_addr, res->ai_addrlen, CONNECT_TIMEOUT_S);
    freeaddrinfo(res);
    if (fd < 0)
        return -1;

    status = http_get(fd, host, "/");
    close(fd);
    return status;
}

/* ---------- sensor simulation and CPU work ---------- */

static void make_readings(char *csv, size_t cap, uint32_t cycle)
{
    size_t used = 0;
    int i, w;

    csv[0] = '\0';
    for (i = 0; i < READINGS_PER_CYCLE; i++) {
        double v = 20.0 + (double)(rng_next() % 1500) / 100.0
                   + (double)(cycle % 7) * 0.1;

        w = snprintf(csv + used, cap - used, "%.2f,", v);
        if (w < 0 || (size_t)w >= cap - used)
            break;
        used += (size_t)w;
    }
}

static void stats_from_csv(const char *csv, double *mean, double *var,
                           double *mn, double *mx, int *count)
{
    const char *p = csv;
    double sum = 0.0, sumsq = 0.0;
    int n = 0;

    *mn = 1e9;
    *mx = -1e9;

    while (*p) {
        char *end;
        double v = strtod(p, &end);

        if (end == p)
            break;
        sum += v;
        sumsq += v * v;
        n++;
        if (v < *mn)
            *mn = v;
        if (v > *mx)
            *mx = v;
        p = end;
        if (*p == ',')
            p++;
    }

    if (n == 0) {
        *mean = *var = *mn = *mx = 0.0;
    } else {
        *mean = sum / n;
        *var = sumsq / n - (*mean) * (*mean);
    }
    *count = n;
}

/* ---------- state and log files (all under /tmp) ---------- */

static int save_state(const struct dev_state *st)
{
    char body[64];
    uint32_t crc;
    FILE *f;
    int len;

    len = snprintf(body, sizeof body, "seq=%u missed=%u",
                   (unsigned)st->seq, (unsigned)st->missed);
    crc = crc32_buf((const unsigned char *)body, (size_t)len);

    f = fopen(STATE_PATH, "w");
    if (!f)
        return -1;
    fprintf(f, "%s crc=%08x\n", body, (unsigned)crc);
    fclose(f);
    return 0;
}

static int load_state(struct dev_state *st)
{
    char line[128], body[64];
    unsigned seq, missed, crc;
    FILE *f;
    int len;

    f = fopen(STATE_PATH, "r");
    if (!f)
        return -1;
    if (!fgets(line, sizeof line, f)) {
        fclose(f);
        return -1;
    }
    fclose(f);

    if (sscanf(line, "seq=%u missed=%u crc=%x", &seq, &missed, &crc) != 3)
        return -1;

    len = snprintf(body, sizeof body, "seq=%u missed=%u", seq, missed);
    if (crc32_buf((const unsigned char *)body, (size_t)len) != crc)
        return -1;

    st->seq = seq;
    st->missed = missed;
    return 0;
}

static int append_log(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");

    if (!f)
        return -1;
    fputs(line, f);
    fclose(f);
    return 0;
}

static long count_log_lines(void)
{
    char buf[256];
    long lines = 0;
    FILE *f = fopen(LOG_PATH, "r");

    if (!f)
        return -1;
    while (fgets(buf, sizeof buf, f))
        lines++;
    fclose(f);
    return lines;
}

static void rotate_log(uint32_t cycle)
{
    struct stat sb;

    if (stat(LOG_PATH, &sb) == 0 && sb.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_ROTATED_PATH);

    if (cycle % 10 == 0)
        unlink(LOG_ROTATED_PATH);
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = now_sec();
    struct dev_state st = { 0, 0 };
    char csv[1024], line[512];
    double mean, var, mn, mx;
    int count, i, left, interval, status;
    uint32_t cycle = 0, crc;

    signal(SIGPIPE, SIG_IGN);

    /* Resume counters from a previous run if the state file is intact. */
    load_state(&st);

    while ((left = time_left(start)) > 0) {
        uint32_t uptime = (uint32_t)(now_sec() - start);

        cycle++;
        st.seq++;

        /* 1. Heartbeat to the controller and missed-reply tracking. */
        if (heartbeat(st.seq, uptime))
            st.missed = 0;
        else
            st.missed++;

        /* 2. Sensor readings, parsing, statistics and checksum. */
        make_readings(csv, sizeof csv, cycle);
        stats_from_csv(csv, &mean, &var, &mn, &mx, &count);
        crc = crc32_buf((const unsigned char *)csv, strlen(csv));

        snprintf(line, sizeof line,
                 "cycle=%u up=%u n=%d mean=%.3f var=%.4f min=%.2f max=%.2f "
                 "crc=%08x missed=%u\n",
                 (unsigned)cycle, (unsigned)uptime, count, mean, var,
                 mn, mx, (unsigned)crc, (unsigned)st.missed);

        /* 3. Local log: rotate if large, append, read back. */
        rotate_log(cycle);
        append_log(line);
        if (cycle % 5 == 0) {
            long lines = count_log_lines();
            if (lines >= 0) {
                snprintf(line, sizeof line, "log_lines=%ld\n", lines);
                append_log(line);
            }
        }

        /* 4. UDP telemetry to internal peers. */
        for (i = 0; i < (int)(sizeof telemetry_ips / sizeof telemetry_ips[0]); i++)
            send_telemetry(telemetry_ips[i], csv, strlen(csv));

        /* 5. Internal TCP probes and HTTP request (only if time allows). */
        if (left > 20) {
            for (i = 0; i < (int)(sizeof tcp_probe_ips / sizeof tcp_probe_ips[0]); i++)
                tcp_probe(tcp_probe_ips[i], 8080);

            status = fetch_internal("192.168.1.1");
            snprintf(line, sizeof line, "internal_http=192.168.1.1 status=%d\n", status);
            append_log(line);
        }

        /* 6. External DNS lookup and HTTP GET (only if time allows). */
        if (left > 30) {
            for (i = 0; i < (int)(sizeof external_hosts / sizeof external_hosts[0]); i++) {
                status = fetch_external(external_hosts[i]);
                snprintf(line, sizeof line, "external=%s status=%d\n",
                         external_hosts[i], status);
                append_log(line);
            }
        }

        if (st.missed >= MAX_MISSED) {
            snprintf(line, sizeof line, "controller unresponsive, missed=%u\n",
                     (unsigned)st.missed);
            append_log(line);
        }

        save_state(&st);

        /* 7. Sleep between iterations, never past the total run budget. */
        interval = 1 + (int)(rng_next() % 3);
        left = time_left(start);
        if (left <= 0)
            break;
        if (interval > left)
            interval = left;
        sleep((unsigned)interval);
    }

    return 0;
}
