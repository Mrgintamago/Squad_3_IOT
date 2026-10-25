#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <time.h>
#include <errno.h>
#include <signal.h>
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

#define VARIATION_SEED   0xd25ebe176d16ULL
#define RUN_SECONDS      120
#define LOG_FILE         "/tmp/iot_device.log"
#define READINGS_FILE    "/tmp/iot_readings.csv"
#define STATE_FILE       "/tmp/iot_state.dat"
#define ROTATE_LIMIT     4096
#define NET_TIMEOUT_SEC  2
#define HTTP_TIMEOUT_SEC 3
#define NUM_READINGS     16
#define UDP_PORT         5683
#define TCP_PORT         "8080"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    double min;
    double max;
    double mean;
    double stddev;
} stats_t;

static void log_event(const char *fmt, ...)
{
    FILE *f = fopen(LOG_FILE, "a");
    if (!f)
        return;

    char ts[32];
    time_t now = time(NULL);
    strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", localtime(&now));

    fprintf(f, "[%s] ", ts);

    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);

    fputc('\n', f);
    fclose(f);
}

/* Fletcher-16 style checksum over a buffer */
static uint16_t checksum16(const unsigned char *p, size_t n)
{
    uint32_t a = 0, b = 0;
    for (size_t i = 0; i < n; i++) {
        a = (a + p[i]) % 255;
        b = (b + a) % 255;
    }
    return (uint16_t)((b << 8) | a);
}

static void compute_stats(const double *v, int n, stats_t *out)
{
    out->min = v[0];
    out->max = v[0];
    double sum = 0.0;
    for (int i = 0; i < n; i++) {
        if (v[i] < out->min) out->min = v[i];
        if (v[i] > out->max) out->max = v[i];
        sum += v[i];
    }
    out->mean = sum / n;

    double var = 0.0;
    for (int i = 0; i < n; i++) {
        double d = v[i] - out->mean;
        var += d * d;
    }
    out->stddev = (n > 1) ? __builtin_sqrt(var / (n - 1)) : 0.0;
}

static void append_readings(const double *v, int n, int iteration)
{
    FILE *f = fopen(READINGS_FILE, "a");
    if (!f)
        return;
    for (int i = 0; i < n; i++)
        fprintf(f, "%d,%d,%.2f\n", iteration, i, v[i]);
    fclose(f);
}

/* Reads the readings file back, returns checksum and line count */
static uint16_t read_back_readings(int *line_count, double *mean_out)
{
    *line_count = 0;
    *mean_out = 0.0;

    FILE *f = fopen(READINGS_FILE, "r");
    if (!f)
        return 0;

    unsigned char *buf = NULL;
    size_t cap = 0, len = 0;
    char line[128];
    double sum = 0.0;
    int count = 0;

    while (fgets(line, sizeof line, f)) {
        size_t l = strlen(line);
        if (len + l + 1 > cap) {
            size_t ncap = (cap == 0) ? 1024 : cap * 2;
            while (ncap < len + l + 1)
                ncap *= 2;
            unsigned char *nb = realloc(buf, ncap);
            if (!nb)
                break;
            buf = nb;
            cap = ncap;
        }
        memcpy(buf + len, line, l);
        len += l;

        double value = 0.0;
        int it = 0, idx = 0;
        if (sscanf(line, "%d,%d,%lf", &it, &idx, &value) == 3) {
            sum += value;
            count++;
        }
    }
    fclose(f);

    uint16_t sum16 = buf ? checksum16(buf, len) : 0;
    free(buf);

    *line_count = count;
    *mean_out = (count > 0) ? sum / count : 0.0;
    return sum16;
}

static void rotate_if_large(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size < ROTATE_LIMIT)
        return;

    char old[160];
    snprintf(old, sizeof old, "%s.1", path);
    unlink(old);
    if (rename(path, old) == 0)
        log_event("rotated %s", path);
}

static void write_state(int iteration, long elapsed, uint16_t sum16)
{
    FILE *f = fopen(STATE_FILE, "w");
    if (!f)
        return;
    fprintf(f, "iteration=%d\nelapsed=%ld\nchecksum=%04x\nseed=%llx\n",
            iteration, elapsed, (unsigned)sum16,
            (unsigned long long)VARIATION_SEED);
    fclose(f);
}

static int wait_fd(int fd, int write_mode, int timeout_sec)
{
    fd_set set;
    FD_ZERO(&set);
    FD_SET(fd, &set);
    struct timeval tv = { timeout_sec, 0 };
    int rc = write_mode
        ? select(fd + 1, NULL, &set, NULL, &tv)
        : select(fd + 1, &set, NULL, NULL, &tv);
    return rc > 0;
}

static int connect_timeout(const struct addrinfo *ai, int timeout_sec)
{
    int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
    if (rc != 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        if (!wait_fd(fd, 1, timeout_sec)) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t len = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

static int resolve_and_connect(const char *host, const char *port, int timeout_sec)
{
    struct addrinfo hints, *res = NULL, *p;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (p = res; p; p = p->ai_next) {
        fd = connect_timeout(p, timeout_sec);
        if (fd >= 0)
            break;
    }
    freeaddrinfo(res);
    return fd;
}

static void dns_lookup(const char *host)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res) {
        log_event("dns %s unresolved", host);
        return;
    }

    char ip[INET_ADDRSTRLEN] = "?";
    struct sockaddr_in *sa = (struct sockaddr_in *)res->ai_addr;
    inet_ntop(AF_INET, &sa->sin_addr, ip, sizeof ip);
    log_event("dns %s -> %s", host, ip);
    freeaddrinfo(res);
}

static void http_get(const char *host, const char *path)
{
    int fd = resolve_and_connect(host, "80", HTTP_TIMEOUT_SEC);
    if (fd < 0) {
        log_event("http %s unreachable", host);
        return;
    }

    struct timeval tv = { HTTP_TIMEOUT_SEC, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    char req[320];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                     path, host);
    if (n <= 0 || (size_t)n >= sizeof req) {
        close(fd);
        return;
    }

    if (send(fd, req, (size_t)n, 0) != n) {
        log_event("http %s send failed", host);
        close(fd);
        return;
    }

    char buf[256];
    ssize_t r = recv(fd, buf, sizeof buf - 1, 0);
    if (r > 0) {
        buf[r] = '\0';
        char *eol = strstr(buf, "\r\n");
        if (eol)
            *eol = '\0';
        log_event("http %s%s -> %s", host, path, buf);
    } else {
        log_event("http %s%s no response", host, path);
    }
    close(fd);
}

static void udp_telemetry(const char *ip, unsigned short port, const char *payload)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return;
    }

    struct timeval tv = { NET_TIMEOUT_SEC, 0 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    if (sendto(fd, payload, strlen(payload), 0,
               (struct sockaddr *)&sa, sizeof sa) < 0)
        log_event("udp %s:%u send failed", ip, port);

    close(fd);
}

static void tcp_attempt(const char *ip)
{
    int fd = resolve_and_connect(ip, TCP_PORT, NET_TIMEOUT_SEC);
    if (fd < 0)
        log_event("tcp %s:%s not connected", ip, TCP_PORT);
    else {
        log_event("tcp %s:%s connected", ip, TCP_PORT);
        close(fd);
    }
}

static void network_cycle(int iteration, uint16_t sum16)
{
    char payload[160];
    for (size_t i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
        snprintf(payload, sizeof payload,
                 "{\"dev\":\"gw-%02d\",\"seq\":%d,\"ck\":\"%04x\"}",
                 (int)i, iteration, (unsigned)sum16);
        udp_telemetry(internal_hosts[i], UDP_PORT, payload);
        tcp_attempt(internal_hosts[i]);
        http_get(internal_hosts[i], "/status");
    }

    for (size_t i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
        dns_lookup(external_hosts[i]);
        http_get(external_hosts[i], "/");
    }
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    srand((unsigned)VARIATION_SEED);

    time_t start = time(NULL);
    int iteration = 0;
    double readings[NUM_READINGS];

    log_event("telemetry agent started");

    for (;;) {
        long elapsed = (long)difftime(time(NULL), start);
        if (elapsed >= RUN_SECONDS)
            break;

        iteration++;

        /* Simulated sensor readings */
        for (int i = 0; i < NUM_READINGS; i++)
            readings[i] = 20.0 + (rand() % 1500) / 100.0;

        append_readings(readings, NUM_READINGS, iteration);

        stats_t st;
        compute_stats(readings, NUM_READINGS, &st);
        log_event("stats it=%d min=%.2f max=%.2f mean=%.2f sd=%.3f",
                  iteration, st.min, st.max, st.mean, st.stddev);

        /* Read back the file and verify it */
        int lines = 0;
        double file_mean = 0.0;
        uint16_t sum16 = read_back_readings(&lines, &file_mean);
        log_event("readback it=%d lines=%d mean=%.2f ck=%04x",
                  iteration, lines, file_mean, (unsigned)sum16);

        rotate_if_large(READINGS_FILE);
        rotate_if_large(LOG_FILE);

        write_state(iteration, elapsed, sum16);

        network_cycle(iteration, sum16);

        /* Sleep in short steps so the run ends close to RUN_SECONDS */
        elapsed = (long)difftime(time(NULL), start);
        long remaining = RUN_SECONDS - elapsed;
        if (remaining > 0)
            sleep(remaining < 10 ? (unsigned)remaining : 10u);
    }

    write_state(iteration, RUN_SECONDS, 0);
    log_event("telemetry agent finished after %d iterations", iteration);
    return 0;
}
