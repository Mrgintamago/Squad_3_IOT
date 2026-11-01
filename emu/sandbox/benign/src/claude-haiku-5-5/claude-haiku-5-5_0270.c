#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS       120
#define SEED              0xce5120a68a00ULL
#define NET_TIMEOUT_MS    2000
#define TELEMETRY_PORT    5005
#define WINDOW            8
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_ROTATED       "/tmp/iot_telemetry.log.1"
#define READINGS_PATH     "/tmp/iot_readings.csv"
#define STATE_PATH        "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES  16384

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    double values[WINDOW];
    int count;
    int next;
} window_t;

typedef struct {
    double temp;
    double hum;
} reading_t;

/* ---------- simulated sensors and statistics ---------- */

static double rand_unit(void)
{
    return (double)rand() / (double)RAND_MAX;
}

static reading_t read_sensors(void)
{
    static double temp = 21.5;
    static double hum = 45.0;
    reading_t r;

    temp += (rand_unit() - 0.5) * 0.4;
    hum += (rand_unit() - 0.5) * 1.2;
    if (temp < 10.0) temp = 10.0;
    if (temp > 35.0) temp = 35.0;
    if (hum < 20.0) hum = 20.0;
    if (hum > 90.0) hum = 90.0;

    r.temp = temp;
    r.hum = hum;
    return r;
}

static void window_push(window_t *w, double v)
{
    w->values[w->next] = v;
    w->next = (w->next + 1) % WINDOW;
    if (w->count < WINDOW)
        w->count++;
}

static void window_stats(const window_t *w, double *mean, double *lo, double *hi, double *mad)
{
    double sum = 0.0, mn = 0.0, mx = 0.0, dev = 0.0;
    int i;

    if (w->count == 0) {
        *mean = *lo = *hi = *mad = 0.0;
        return;
    }
    for (i = 0; i < w->count; i++) {
        double v = w->values[i];
        sum += v;
        if (i == 0 || v < mn) mn = v;
        if (i == 0 || v > mx) mx = v;
    }
    *mean = sum / w->count;
    for (i = 0; i < w->count; i++) {
        double d = w->values[i] - *mean;
        dev += d < 0 ? -d : d;
    }
    *lo = mn;
    *hi = mx;
    *mad = dev / w->count;
}

/* Fletcher-16 checksum over a byte buffer */
static uint16_t fletcher16(const unsigned char *data, size_t len)
{
    uint32_t c0 = 0, c1 = 0;
    size_t i;

    for (i = 0; i < len; i++) {
        c0 = (c0 + data[i]) % 255;
        c1 = (c1 + c0) % 255;
    }
    return (uint16_t)((c1 << 8) | c0);
}

static int parse_telemetry(const char *line, double *t, double *h)
{
    return sscanf(line, "temp=%lf;hum=%lf", t, h) == 2;
}

/* ---------- networking (all operations time-bounded) ---------- */

static int make_addr(struct sockaddr_in *a, const char *ip, unsigned short port)
{
    memset(a, 0, sizeof *a);
    a->sin_family = AF_INET;
    a->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &a->sin_addr) == 1 ? 0 : -1;
}

static void set_socket_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = NET_TIMEOUT_MS / 1000;
    tv.tv_usec = (NET_TIMEOUT_MS % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_with_timeout(int fd, const struct sockaddr_in *addr)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, (const struct sockaddr *)addr, sizeof *addr);
    if (rc < 0 && errno != EINPROGRESS)
        return -1;

    if (rc < 0) {
        struct pollfd pfd;
        int err = 0;
        socklen_t len = sizeof err;

        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;
        if (poll(&pfd, 1, NET_TIMEOUT_MS) <= 0)
            return -1;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0 || err != 0)
            return -1;
    }

    fcntl(fd, F_SETFL, flags);
    return 0;
}

static void send_udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in dst;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;
    if (make_addr(&dst, ip, TELEMETRY_PORT) == 0)
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&dst, sizeof dst);
    close(fd);
}

static void tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in addr;
    int fd;

    if (make_addr(&addr, ip, port) < 0)
        return;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return;
    set_socket_timeouts(fd);
    connect_with_timeout(fd, &addr);
    close(fd);
}

static void http_get_addr(const struct sockaddr_in *addr, const char *host, const char *path)
{
    char req[512];
    char buf[512];
    size_t total = 0;
    ssize_t r;
    int n, fd;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return;
    set_socket_timeouts(fd);

    if (connect_with_timeout(fd, addr) < 0) {
        close(fd);
        return;
    }

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n > 0 && n < (int)sizeof req)
        send(fd, req, (size_t)n, 0);

    while (total < 2048 && (r = recv(fd, buf, sizeof buf, 0)) > 0)
        total += (size_t)r;

    close(fd);
}

static void http_get_internal(const char *ip, const char *path)
{
    struct sockaddr_in addr;

    if (make_addr(&addr, ip, 80) == 0)
        http_get_addr(&addr, ip, path);
}

/* getaddrinfo has no timeout of its own; the resolver config in /etc/resolv.conf governs it */
static int resolve_ipv4(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return -1;
    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

static void fetch_external(const char *host)
{
    struct sockaddr_in addr;

    if (resolve_ipv4(host, &addr) == 0)
        http_get_addr(&addr, host, "/");
}

/* ---------- local file handling (all paths under /tmp) ---------- */

static long file_size(const char *path)
{
    struct stat st;

    if (stat(path, &st) < 0)
        return 0;
    return (long)st.st_size;
}

static void rotate_log_if_needed(void)
{
    if (file_size(LOG_PATH) < LOG_ROTATE_BYTES)
        return;
    remove(LOG_ROTATED);
    rename(LOG_PATH, LOG_ROTATED);
}

static void append_line(const char *path, const char *line)
{
    FILE *f = fopen(path, "a");

    if (!f)
        return;
    fputs(line, f);
    fputc('\n', f);
    fclose(f);
}

static void append_csv(unsigned long iter, time_t now, reading_t r, double tmean, double hmean)
{
    FILE *f = fopen(READINGS_PATH, "a");

    if (!f)
        return;
    fprintf(f, "%lu,%ld,%.2f,%.2f,%.2f,%.2f\n",
            iter, (long)now, r.temp, r.hum, tmean, hmean);
    fclose(f);
}

/* Read the log back, counting lines that still parse and folding their checksums */
static void verify_log(const char *path, int *ok_lines, uint16_t *sum)
{
    char line[256];
    FILE *f = fopen(path, "r");

    *ok_lines = 0;
    *sum = 0;
    if (!f)
        return;

    while (fgets(line, sizeof line, f)) {
        double t, h;
        if (parse_telemetry(line, &t, &h)) {
            (*ok_lines)++;
            *sum ^= fletcher16((const unsigned char *)line, strlen(line));
        }
    }
    fclose(f);
}

static void write_state(unsigned long iter, reading_t r, int ok_lines, uint16_t sum)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "iteration=%lu\nlast_temp=%.2f\nlast_hum=%.2f\nlog_lines=%d\nlog_sum=%04x\n",
            iter, r.temp, r.hum, ok_lines, (unsigned)sum);
    fclose(f);
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    unsigned long iter = 0;
    window_t tw;
    window_t hw;
    size_t i;

    memset(&tw, 0, sizeof tw);
    memset(&hw, 0, sizeof hw);
    srand((unsigned int)(SEED & 0xffffffffULL));

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        reading_t r;
        double tmean, tlo, thi, tmad;
        double hmean, hlo, hhi, hmad;
        char line[160];
        char tagged[200];
        char payload[256];
        double pt, ph;
        uint16_t ck, rb_sum;
        int rb_ok;
        time_t now;

        iter++;
        now = time(NULL);

        /* sensing and CPU-side statistics */
        r = read_sensors();
        window_push(&tw, r.temp);
        window_push(&hw, r.hum);
        window_stats(&tw, &tmean, &tlo, &thi, &tmad);
        window_stats(&hw, &hmean, &hlo, &hhi, &hmad);

        snprintf(line, sizeof line, "temp=%.2f;hum=%.2f;t_mean=%.2f;h_mean=%.2f",
                 r.temp, r.hum, tmean, hmean);
        ck = fletcher16((const unsigned char *)line, strlen(line));
        snprintf(tagged, sizeof tagged, "%s;ck=%04x", line, (unsigned)ck);

        /* sanity-check the formatted record before it leaves the device */
        if (!parse_telemetry(tagged, &pt, &ph))
            continue;

        /* local storage: log, CSV, state, read-back verification */
        rotate_log_if_needed();
        append_line(LOG_PATH, tagged);
        append_csv(iter, now, r, tmean, hmean);
        if (iter % 25 == 0)
            remove(READINGS_PATH);

        verify_log(LOG_PATH, &rb_ok, &rb_sum);
        write_state(iter, r, rb_ok, rb_sum);

        /* telemetry to internal devices */
        snprintf(payload, sizeof payload, "dev=sensor-node;seq=%lu;%s", iter, tagged);
        for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++)
            send_udp_telemetry(internal_hosts[i], payload);

        /* TCP connection attempt and periodic HTTP status request */
        tcp_probe("172.50.0.2", 8080);
        if (iter % 3 == 0)
            http_get_internal("192.168.1.1", "/status");

        /* external DNS lookup and HTTP GET, one host per cycle, round robin */
        if (iter % 4 == 0)
            fetch_external(external_hosts[(iter / 4) % (sizeof external_hosts / sizeof external_hosts[0])]);

        sleep(1u + (unsigned int)(rand() % 2));
    }

    return 0;
}
