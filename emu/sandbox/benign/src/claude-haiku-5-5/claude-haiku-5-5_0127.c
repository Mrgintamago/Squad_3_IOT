#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <math.h>
#include <time.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>

#define RUN_SECONDS       120
#define SAMPLES           32
#define LOG_PATH          "/tmp/telemetry.log"
#define LOG_ROTATE_PATH   "/tmp/telemetry.log.1"
#define LOG_ROTATE_BYTES  (64 * 1024)
#define STATE_PATH        "/tmp/telemetry_state.txt"
#define IO_TIMEOUT_SEC    3
#define CONNECT_TIMEOUT   2
#define SEED_TEXT         "2a008c10c571"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

/* ---------- checksums and statistics ---------- */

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

static uint32_t hash_text(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    return h;
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a;
    double y = *(const double *)b;
    return (x > y) - (x < y);
}

/* ---------- simulated sensor input ---------- */

static void read_sensors(double *vals, int n)
{
    int i;
    for (i = 0; i < n; i++)
        vals[i] = 20.0 + (double)(rand() % 1000) / 50.0;
}

static void compute_stats(const double *vals, int n,
                          double *mean, double *stddev,
                          double *median, double *min, double *max)
{
    double sorted[SAMPLES];
    double sum = 0.0, var = 0.0;
    int i;

    memcpy(sorted, vals, sizeof(double) * n);
    qsort(sorted, n, sizeof(double), cmp_double);

    *min = sorted[0];
    *max = sorted[n - 1];
    *median = (n % 2) ? sorted[n / 2]
                      : (sorted[n / 2 - 1] + sorted[n / 2]) / 2.0;

    for (i = 0; i < n; i++)
        sum += vals[i];
    *mean = sum / n;

    for (i = 0; i < n; i++)
        var += (vals[i] - *mean) * (vals[i] - *mean);
    *stddev = sqrt(var / n);
}

/* ---------- local state and logs ---------- */

static void load_state(uint32_t *iteration, uint32_t *last_crc)
{
    FILE *fp = fopen(STATE_PATH, "r");
    unsigned int it = 0, crc = 0;

    if (!fp)
        return;
    if (fscanf(fp, "%u %x", &it, &crc) == 2) {
        *iteration = it;
        *last_crc = crc;
    }
    fclose(fp);
}

static void save_state(uint32_t iteration, uint32_t crc)
{
    FILE *fp = fopen(STATE_PATH, "w");

    if (!fp)
        return;
    fprintf(fp, "%u %08x\n", iteration, crc);
    fclose(fp);
}

static void rotate_log_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) != 0 || st.st_size < LOG_ROTATE_BYTES)
        return;
    unlink(LOG_ROTATE_PATH);
    rename(LOG_PATH, LOG_ROTATE_PATH);
}

static void append_log(const char *line)
{
    int fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);

    if (fd < 0)
        return;
    if (write(fd, line, strlen(line)) < 0) {
        /* ignore: logging is best effort */
    }
    close(fd);
}

static int count_log_lines(void)
{
    FILE *fp = fopen(LOG_PATH, "r");
    char buf[512];
    int lines = 0;

    if (!fp)
        return 0;
    while (fgets(buf, sizeof buf, fp))
        lines++;
    fclose(fp);
    return lines;
}

/* ---------- networking helpers (all bounded by timeouts) ---------- */

static int tcp_connect_addr(const struct sockaddr *sa, socklen_t salen, int timeout_sec)
{
    int fd, flags, rc, err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, salen);
    if (rc != 0 && errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) == 1) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }

    if (rc != 0) {
        close(fd);
        return -1;
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

static int tcp_connect_ipv4(const char *ip, int port, int timeout_sec)
{
    struct sockaddr_in sa;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;
    return tcp_connect_addr((struct sockaddr *)&sa, sizeof sa, timeout_sec);
}

static void set_io_timeout(int fd, int sec)
{
    struct timeval tv;

    tv.tv_sec = sec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static void send_udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(9999);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        sendto(fd, payload, strlen(payload), 0,
               (struct sockaddr *)&sa, sizeof sa);
    }
    close(fd);
}

static void probe_internal_tcp(const char *ip)
{
    int fd = tcp_connect_ipv4(ip, 8080, CONNECT_TIMEOUT);
    char req[] = "GET /status HTTP/1.0\r\nHost: device\r\n\r\n";
    char resp[256];
    ssize_t n;

    if (fd < 0)
        return;
    set_io_timeout(fd, IO_TIMEOUT_SEC);
    send(fd, req, strlen(req), 0);
    n = recv(fd, resp, sizeof resp, 0);
    (void)n;
    close(fd);
}

static size_t http_get_external(const char *host)
{
    struct addrinfo hints, *res = NULL, *ai;
    char req[512];
    char buf[1024];
    size_t total = 0;
    ssize_t n;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res)
        return 0;

    for (ai = res; ai && fd < 0; ai = ai->ai_next)
        fd = tcp_connect_addr(ai->ai_addr, ai->ai_addrlen, CONNECT_TIMEOUT);
    freeaddrinfo(res);
    if (fd < 0)
        return 0;

    set_io_timeout(fd, IO_TIMEOUT_SEC);
    snprintf(req, sizeof req,
             "GET / HTTP/1.1\r\nHost: %s\r\n"
             "User-Agent: telemetry-client/1.0\r\n"
             "Connection: close\r\n\r\n", host);
    send(fd, req, strlen(req), 0);

    while ((n = recv(fd, buf, sizeof buf, 0)) > 0)
        total += (size_t)n;

    close(fd);
    return total;
}

/* ---------- main loop ---------- */

static void sleep_seconds(unsigned int s)
{
    sleep(s);
}

int main(void)
{
    time_t start = time(NULL);
    uint32_t iteration = 0;
    uint32_t last_crc = 0;
    int i;

    srand(hash_text(SEED_TEXT));
    load_state(&iteration, &last_crc);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        double vals[SAMPLES];
        double mean, stddev, median, mn, mx;
        char payload[512];
        char line[640];
        uint32_t crc;
        int lines;

        /* sensor acquisition and statistics */
        read_sensors(vals, SAMPLES);
        compute_stats(vals, SAMPLES, &mean, &stddev, &median, &mn, &mx);

        snprintf(payload, sizeof payload,
                 "dev=iot-node iter=%u mean=%.3f std=%.3f med=%.3f min=%.3f max=%.3f\n",
                 (unsigned)iteration, mean, stddev, median, mn, mx);
        crc = crc32_buf((const unsigned char *)payload, strlen(payload));

        /* local persistence */
        rotate_log_if_needed();
        snprintf(line, sizeof line, "%s crc=%08x prev=%08x\n",
                 payload, crc, last_crc);
        append_log(line);
        save_state(iteration, crc);
        last_crc = crc;

        if (iteration % 5 == 4) {
            lines = count_log_lines();
            (void)lines;
        }
        if (iteration % 10 == 9)
            unlink(LOG_ROTATE_PATH);

        /* telemetry to internal endpoints */
        for (i = 0; i < (int)(sizeof internal_hosts / sizeof internal_hosts[0]); i++) {
            send_udp_telemetry(internal_hosts[i], payload);
            probe_internal_tcp(internal_hosts[i]);
        }

        /* DNS lookup and HTTP GET to external hosts */
        for (i = 0; i < (int)(sizeof external_hosts / sizeof external_hosts[0]); i++)
            http_get_external(external_hosts[i]);

        iteration++;
        sleep_seconds(4);
    }

    return 0;
}
