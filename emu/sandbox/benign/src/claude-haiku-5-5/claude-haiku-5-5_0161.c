#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdarg.h>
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
#define ITER_SLEEP_SEC     5
#define CONNECT_TIMEOUT    2
#define IO_TIMEOUT         3
#define DNS_EVERY          6
#define SYNC_EVERY         4
#define CLEANUP_EVERY      10
#define SAMPLES_PER_ITER   32
#define LOG_ROTATE_BYTES   4096
#define SYNC_TAIL_BYTES    2048
#define RESP_CAP           512
#define UDP_PORT           9000
#define SYNC_PORT          8080

#define LOG_PATH       "/tmp/iot_device.log"
#define READINGS_PATH  "/tmp/iot_readings.csv"
#define STATE_PATH     "/tmp/iot_device.state"

#define DEVICE_SEED    0x98434de54414ULL

static const char *internal_telemetry_hosts[] = { "172.50.0.1", "172.50.0.2" };
static const char *internal_probe_host = "192.168.1.1";
static const char *internal_tcp_host = "172.50.0.1";
static const char *sync_server_host = "172.50.0.2";
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

#define N_TELEMETRY (sizeof(internal_telemetry_hosts) / sizeof(internal_telemetry_hosts[0]))
#define N_EXTERNAL  (sizeof(external_hosts) / sizeof(external_hosts[0]))

static void log_line(const char *fmt, ...)
{
    char ts[32];
    time_t now = time(NULL);
    struct tm tmv;
    FILE *f;
    va_list ap;

    localtime_r(&now, &tmv);
    strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", &tmv);

    f = fopen(LOG_PATH, "a");
    if (!f)
        return;

    fprintf(f, "[%s] ", ts);
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static void rotate_log_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        rename(LOG_PATH, LOG_PATH ".1");
        log_line("log rotated");
    }
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static int count_lines(const char *path)
{
    FILE *f = fopen(path, "r");
    int c, n = 0;

    if (!f)
        return 0;
    while ((c = fgetc(f)) != EOF)
        if (c == '\n')
            n++;
    fclose(f);
    return n;
}

static double sensor_value(double base, double span)
{
    return base + span * ((double)rand() / RAND_MAX);
}

static void sample_and_store(int iter, double *mean_out, uint32_t *crc_out)
{
    double vals[SAMPLES_PER_ITER];
    double sum = 0.0, var = 0.0, mean;
    char csv[SAMPLES_PER_ITER * 16];
    size_t len = 0;
    FILE *f;
    int i;

    for (i = 0; i < SAMPLES_PER_ITER; i++) {
        vals[i] = (i % 2) ? sensor_value(40.0, 30.0)   /* humidity-like */
                          : sensor_value(20.0, 15.0);  /* temperature-like */
        sum += vals[i];
    }

    mean = sum / SAMPLES_PER_ITER;
    for (i = 0; i < SAMPLES_PER_ITER; i++)
        var += (vals[i] - mean) * (vals[i] - mean);
    var /= SAMPLES_PER_ITER;

    for (i = 0; i < SAMPLES_PER_ITER; i++) {
        len += (size_t)snprintf(csv + len, sizeof csv - len, "%.2f%c",
                                vals[i], (i == SAMPLES_PER_ITER - 1) ? '\n' : ',');
    }

    f = fopen(READINGS_PATH, "a");
    if (f) {
        fprintf(f, "%d,", iter);
        fwrite(csv, 1, len, f);
        fclose(f);
    }

    *crc_out = crc32_buf((const unsigned char *)csv, len);
    *mean_out = mean;

    log_line("iter %d: mean=%.3f var=%.3f crc=%08x readings_lines=%d",
             iter, mean, var, *crc_out, count_lines(READINGS_PATH));
}

static void cleanup_readings(void)
{
    log_line("cleanup: removing %s (%d lines)", READINGS_PATH, count_lines(READINGS_PATH));
    remove(READINGS_PATH);
}

static int load_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    int iter = 0;

    if (!f)
        return 0;
    if (fscanf(f, "iter=%d", &iter) != 1)
        iter = 0;
    fclose(f);
    return iter;
}

static void save_state(int iter, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "iter=%d\ncrc=%08x\n", iter, crc);
    fclose(f);
}

static int make_addr(const char *ip, unsigned short port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static void set_io_timeouts(int fd, int sec)
{
    struct timeval tv;

    tv.tv_sec = sec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_with_timeout(const struct sockaddr_in *sa, int sec)
{
    int fd, flags, rc, err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)sa, sizeof *sa);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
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
    set_io_timeouts(fd, IO_TIMEOUT);
    return fd;
}

static int http_exchange(const struct sockaddr_in *sa, const char *req, size_t reqlen,
                         char *resp, size_t cap)
{
    int fd;
    size_t total = 0;
    ssize_t n;

    fd = connect_with_timeout(sa, CONNECT_TIMEOUT);
    if (fd < 0)
        return -1;

    if (send(fd, req, reqlen, 0) < 0) {
        close(fd);
        return -1;
    }

    while (total < cap - 1) {
        n = recv(fd, resp + total, cap - 1 - total, 0);
        if (n <= 0)
            break;
        total += (size_t)n;
    }

    resp[total] = '\0';
    close(fd);
    return (int)total;
}

static void udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    int fd;

    if (make_addr(ip, UDP_PORT, &sa) < 0)
        return;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    (void)sendto(fd, payload, strlen(payload), 0, (const struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static void probe_tcp(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    int fd;

    if (make_addr(ip, port, &sa) < 0)
        return;

    fd = connect_with_timeout(&sa, CONNECT_TIMEOUT);
    if (fd >= 0) {
        close(fd);
        log_line("tcp %s:%u open", ip, (unsigned)port);
    } else {
        log_line("tcp %s:%u unreachable", ip, (unsigned)port);
    }
}

static void probe_internal(void)
{
    struct sockaddr_in sa;
    char resp[RESP_CAP];
    const char *req = "GET /status HTTP/1.0\r\nHost: 192.168.1.1\r\nConnection: close\r\n\r\n";

    if (make_addr(internal_probe_host, 80, &sa) < 0)
        return;

    if (http_exchange(&sa, req, strlen(req), resp, sizeof resp) > 0)
        log_line("internal probe %s: %.12s", internal_probe_host, resp);
    else
        log_line("internal probe %s: no answer", internal_probe_host);
}

static void fetch_external(const char *host)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in sa;
    char req[256];
    char resp[RESP_CAP];
    int n;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res) {
        log_line("dns lookup failed: %s", host);
        return;
    }
    memcpy(&sa, res->ai_addr, sizeof sa);
    freeaddrinfo(res);

    snprintf(req, sizeof req,
             "GET / HTTP/1.1\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
             host);

    n = http_exchange(&sa, req, strlen(req), resp, sizeof resp);
    if (n <= 0)
        log_line("http get failed: %s", host);
    else
        log_line("http get %s: %.12s", host, resp);
}

static void sync_log(void)
{
    FILE *f = fopen(LOG_PATH, "rb");
    long size, start;
    size_t got, hdr_len;
    char tail[SYNC_TAIL_BYTES];
    char req[SYNC_TAIL_BYTES + 256];
    char resp[RESP_CAP];
    struct sockaddr_in sa;
    int n;

    if (!f)
        return;

    fseek(f, 0, SEEK_END);
    size = ftell(f);
    start = size > SYNC_TAIL_BYTES ? size - SYNC_TAIL_BYTES : 0;
    fseek(f, start, SEEK_SET);
    got = fread(tail, 1, sizeof tail, f);
    fclose(f);

    hdr_len = (size_t)snprintf(req, sizeof req,
                               "POST /api/sync HTTP/1.1\r\nHost: %s:%d\r\n"
                               "Content-Type: text/plain\r\nContent-Length: %lu\r\n"
                               "Connection: close\r\n\r\n",
                               sync_server_host, SYNC_PORT, (unsigned long)got);
    memcpy(req + hdr_len, tail, got);

    if (make_addr(sync_server_host, SYNC_PORT, &sa) < 0)
        return;

    n = http_exchange(&sa, req, hdr_len + got, resp, sizeof resp);
    if (n > 0)
        log_line("sync ok: %lu bytes sent, reply %.12s", (unsigned long)got, resp);
    else
        log_line("sync failed: no server at %s:%d", sync_server_host, SYNC_PORT);
}

int main(void)
{
    time_t start = time(NULL);
    int iter, i;
    uint32_t crc = 0;
    double mean = 0.0;
    char telemetry[128];

    signal(SIGPIPE, SIG_IGN);
    srand((unsigned int)(DEVICE_SEED ^ (DEVICE_SEED >> 32)));

    iter = load_state();
    log_line("device start, resuming at iter %d", iter);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        int remaining;

        iter++;

        sample_and_store(iter, &mean, &crc);

        snprintf(telemetry, sizeof telemetry, "dev=gw01 seq=%d mean=%.3f crc=%08x",
                 iter, mean, crc);
        for (i = 0; i < (int)N_TELEMETRY; i++)
            udp_telemetry(internal_telemetry_hosts[i], telemetry);

        probe_tcp(internal_tcp_host, 7000);
        probe_internal();

        if (iter % DNS_EVERY == 0) {
            for (i = 0; i < (int)N_EXTERNAL; i++)
                fetch_external(external_hosts[i]);
        }

        if (iter % SYNC_EVERY == 0)
            sync_log();

        rotate_log_if_needed();

        if (iter % CLEANUP_EVERY == 0)
            cleanup_readings();

        save_state(iter, crc);

        remaining = RUN_SECONDS - (int)difftime(time(NULL), start);
        if (remaining <= 0)
            break;
        sleep(remaining < ITER_SLEEP_SEC ? (unsigned)remaining : ITER_SLEEP_SEC);
    }

    log_line("run complete after %d iterations", iter);
    return 0;
}
