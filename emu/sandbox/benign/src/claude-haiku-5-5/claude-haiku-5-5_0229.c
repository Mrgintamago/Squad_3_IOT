#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <math.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS          120
#define VARIATION_SEED       0xb8a359754549ULL
#define CONF_PATH            "/tmp/telemetry_sync.conf"
#define CONF_TMP_PATH        "/tmp/telemetry_sync.conf.tmp"
#define STATE_PATH           "/tmp/telemetry_state.dat"
#define LOG_PATH             "/tmp/telemetry.log"
#define LOG_ROTATED_PATH     "/tmp/telemetry.log.1"
#define LOG_ROTATE_BYTES     (32 * 1024)
#define READINGS_PER_CYCLE   16
#define IO_TIMEOUT_SEC       2
#define UDP_TELEMETRY_PORT   5140
#define TCP_CHECKIN_PORT     8080
#define HTTP_PORT            80
#define HTTP_RECV_MAX        512
#define LINE_MAX_LEN         256

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static uint64_t rng_state;

static uint64_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 11) / 9007199254740992.0;
}

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int b;
    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (b = 0; b < 8; b++) {
            if (crc & 1u)
                crc = (crc >> 1) ^ 0xEDB88320u;
            else
                crc >>= 1;
        }
    }
    return ~crc;
}

static void set_socket_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static int connect_with_timeout(int fd, const struct sockaddr *sa, socklen_t len)
{
    int flags, rc, err;
    socklen_t elen;
    fd_set wfds;
    struct timeval tv;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = IO_TIMEOUT_SEC;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc > 0) {
            err = 0;
            elen = sizeof(err);
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
            rc = (err != 0) ? -1 : 0;
        } else {
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

static int http_get_on_fd(int fd, const char *host_header)
{
    char req[512];
    char resp[HTTP_RECV_MAX];
    ssize_t n;
    int len;

    len = snprintf(req, sizeof(req),
                   "GET / HTTP/1.1\r\nHost: %s\r\nUser-Agent: telemetry-agent/1.0\r\n"
                   "Connection: close\r\n\r\n", host_header);
    if (len <= 0 || (size_t)len >= sizeof(req))
        return -1;

    if (send(fd, req, (size_t)len, 0) < 0)
        return -1;

    n = recv(fd, resp, sizeof(resp) - 1, 0);
    if (n <= 0)
        return -1;
    resp[n] = '\0';
    return (strncmp(resp, "HTTP/", 5) == 0) ? 0 : -1;
}

static void send_udp_telemetry(const char *payload)
{
    int fd;
    size_t i;
    struct sockaddr_in dst;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    set_socket_timeouts(fd);

    for (i = 0; i < sizeof(internal_hosts) / sizeof(internal_hosts[0]); i++) {
        memset(&dst, 0, sizeof(dst));
        dst.sin_family = AF_INET;
        dst.sin_port = htons(UDP_TELEMETRY_PORT);
        if (inet_pton(AF_INET, internal_hosts[i], &dst.sin_addr) != 1)
            continue;
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&dst, sizeof(dst));
    }
    close(fd);
}

static void internal_tcp_checkin(const char *ip, int do_http)
{
    int fd;
    struct sockaddr_in dst;
    int ok;

    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(do_http ? HTTP_PORT : TCP_CHECKIN_PORT);
    if (inet_pton(AF_INET, ip, &dst.sin_addr) != 1)
        return;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return;
    set_socket_timeouts(fd);

    ok = connect_with_timeout(fd, (struct sockaddr *)&dst, sizeof(dst));
    if (ok == 0 && do_http)
        http_get_on_fd(fd, ip);

    close(fd);
}

static void external_dns_and_get(const char *host)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd, rc;

    /* Resolver timeouts are bounded by the system resolver configuration. */
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL)
        return;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        set_socket_timeouts(fd);
        if (connect_with_timeout(fd, ai->ai_addr, ai->ai_addrlen) == 0) {
            http_get_on_fd(fd, host);
            close(fd);
            break;
        }
        close(fd);
    }
    freeaddrinfo(res);
}

static void sync_config(unsigned long cycle, double mean)
{
    FILE *fp;
    char line[LINE_MAX_LEN];
    char device_id[64] = "obsv-node-01";
    char server[64] = "172.50.0.2";
    unsigned long sync_count = 0;
    unsigned long sync_interval = 5;
    double threshold = 22.0;
    FILE *out;
    time_t now = time(NULL);

    fp = fopen(CONF_PATH, "r");
    if (fp) {
        while (fgets(line, sizeof(line), fp)) {
            line[strcspn(line, "\r\n")] = '\0';
            if (strncmp(line, "device_id=", 10) == 0)
                snprintf(device_id, sizeof(device_id), "%s", line + 10);
            else if (strncmp(line, "server=", 7) == 0)
                snprintf(server, sizeof(server), "%s", line + 7);
            else if (strncmp(line, "sync_count=", 11) == 0)
                sync_count = strtoul(line + 11, NULL, 10);
            else if (strncmp(line, "sync_interval=", 14) == 0)
                sync_interval = strtoul(line + 14, NULL, 10);
            else if (strncmp(line, "threshold=", 10) == 0)
                threshold = strtod(line + 10, NULL);
        }
        fclose(fp);
    }

    sync_count++;
    if (mean > threshold)
        threshold += 0.05;
    else
        threshold -= 0.01;
    if (threshold < 15.0)
        threshold = 15.0;
    if (threshold > 30.0)
        threshold = 30.0;

    out = fopen(CONF_TMP_PATH, "w");
    if (!out)
        return;
    fprintf(out, "device_id=%s\n", device_id);
    fprintf(out, "server=%s\n", server);
    fprintf(out, "sync_interval=%lu\n", sync_interval);
    fprintf(out, "sync_count=%lu\n", sync_count);
    fprintf(out, "last_sync_epoch=%lu\n", (unsigned long)now);
    fprintf(out, "last_cycle=%lu\n", cycle);
    fprintf(out, "threshold=%.2f\n", threshold);
    fclose(out);

    rename(CONF_TMP_PATH, CONF_PATH);
}

static void rotate_log_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) != 0)
        return;
    if (st.st_size < LOG_ROTATE_BYTES)
        return;

    remove(LOG_ROTATED_PATH);
    rename(LOG_PATH, LOG_ROTATED_PATH);
}

static void append_log(const char *line)
{
    FILE *fp = fopen(LOG_PATH, "a");
    if (!fp)
        return;
    fputs(line, fp);
    fputc('\n', fp);
    fclose(fp);
}

static void write_state(unsigned long seq, double mean, double stddev, uint32_t crc)
{
    FILE *fp = fopen(STATE_PATH, "w");
    if (!fp)
        return;
    fprintf(fp, "seq=%lu\nmean=%.4f\nstddev=%.4f\ncrc=%08lx\n",
            seq, mean, stddev, (unsigned long)crc);
    fclose(fp);
}

static void verify_state_readback(void)
{
    FILE *fp = fopen(STATE_PATH, "r");
    char buf[LINE_MAX_LEN];
    if (!fp)
        return;
    while (fgets(buf, sizeof(buf), fp) != NULL) {
        /* Parsed only to confirm the state file is readable. */
    }
    fclose(fp);
}

static void cleanup_tmp_artifacts(unsigned long cycle)
{
    if (cycle % 5 != 0)
        return;
    remove(LOG_ROTATED_PATH);
    remove(CONF_TMP_PATH);
}

static void nap_seconds(int secs)
{
    struct timespec ts;
    ts.tv_sec = secs;
    ts.tv_nsec = 0;
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR)
        ;
}

int main(void)
{
    time_t start, now;
    unsigned long cycle = 0;
    double readings[READINGS_PER_CYCLE];
    double sum, mean, var, stddev;
    char payload[LINE_MAX_LEN];
    char logline[LINE_MAX_LEN];
    uint32_t crc;
    size_t i, h;
    int remaining, nap;

    rng_state = VARIATION_SEED ^ (uint64_t)time(NULL);
    if (rng_state == 0)
        rng_state = 0x9E3779B97F4A7C15ULL;

    start = time(NULL);

    while (1) {
        now = time(NULL);
        if (now - start >= RUN_SECONDS)
            break;
        cycle++;

        /* Sample synthetic sensor readings and compute simple statistics. */
        sum = 0.0;
        for (i = 0; i < READINGS_PER_CYCLE; i++) {
            readings[i] = 21.5 + (rng_unit() - 0.5) * 4.0;
            sum += readings[i];
        }
        mean = sum / READINGS_PER_CYCLE;

        var = 0.0;
        for (i = 0; i < READINGS_PER_CYCLE; i++)
            var += (readings[i] - mean) * (readings[i] - mean);
        stddev = sqrt(var / READINGS_PER_CYCLE);

        snprintf(payload, sizeof(payload),
                 "dev=obsv-node-01;seq=%lu;t=%ld;mean=%.4f;stddev=%.4f",
                 cycle, (long)now, mean, stddev);
        crc = crc32_buf((const unsigned char *)payload, strlen(payload));

        snprintf(logline, sizeof(logline), "%s;crc=%08lx",
                 payload, (unsigned long)crc);

        /* Local persistence: log append, rotation, state file write and readback. */
        rotate_log_if_needed();
        append_log(logline);
        write_state(cycle, mean, stddev, crc);
        verify_state_readback();

        /* Config synchronization with the server. */
        sync_config(cycle, mean);

        /* Telemetry to internal addresses. */
        send_udp_telemetry(logline);
        for (h = 0; h < sizeof(internal_hosts) / sizeof(internal_hosts[0]); h++) {
            internal_tcp_checkin(internal_hosts[h], 0);
        }
        internal_tcp_checkin("192.168.1.1", 1);

        /* DNS lookup and HTTP GET to external hosts. */
        for (h = 0; h < sizeof(external_hosts) / sizeof(external_hosts[0]); h++) {
            external_dns_and_get(external_hosts[h]);
        }

        cleanup_tmp_artifacts(cycle);

        /* Sleep between iterations, never past the total run window. */
        now = time(NULL);
        remaining = (int)(RUN_SECONDS - (now - start));
        if (remaining <= 0)
            break;
        nap = remaining < 5 ? remaining : 5;
        nap_seconds(nap);
    }

    return 0;
}
