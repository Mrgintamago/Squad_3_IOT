#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS      120
#define LOOP_PAUSE_SEC   2
#define COAP_PORT        5683
#define HTTP_PORT        80
#define CONNECT_TIMEOUT  1
#define IO_TIMEOUT_SEC   2
#define DNS_TIMEOUT_SEC  3
#define LOG_PATH         "/tmp/gw_readings.log"
#define ROTATED_PATH     "/tmp/gw_readings.log.1"
#define LOG_ROTATE_BYTES 4096
#define STATE_PATH      "/tmp/gw_state.dat"
#define SEED             0x7c82e4621d43ULL

static const char *internal_hosts[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

static volatile sig_atomic_t alarm_fired = 0;
static uint64_t rng_state = SEED;

static void on_alarm(int sig)
{
    (void)sig;
    alarm_fired = 1;
}

static uint64_t lcg_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return rng_state >> 33;
}

static int time_up(time_t start)
{
    return difftime(time(NULL), start) >= RUN_SECONDS;
}

/* Mean and variance of a reading window (simple statistics). */
static void compute_stats(const double *v, size_t n, double *mean, double *var)
{
    double sum = 0.0, sq = 0.0;
    size_t i;

    for (i = 0; i < n; i++)
        sum += v[i];
    *mean = sum / (double)n;

    for (i = 0; i < n; i++) {
        double d = v[i] - *mean;
        sq += d * d;
    }
    *var = sq / (double)n;
}

/* Fletcher-16 checksum over a buffer. */
static uint16_t fletcher16(const unsigned char *d, size_t n)
{
    uint32_t a = 0, b = 0;
    size_t i;

    for (i = 0; i < n; i++) {
        a = (a + d[i]) % 255;
        b = (b + a) % 255;
    }
    return (uint16_t)((b << 8) | a);
}

static void set_io_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Non-blocking connect bounded by timeout_sec. Returns fd or -1. */
static int open_connection(struct sockaddr_in *dst, int port, int timeout_sec)
{
    struct timeval tv;
    fd_set wfds;
    socklen_t len = sizeof(int);
    int fd, flags, err = 0, rc = -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    dst->sin_port = htons((uint16_t)port);
    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, (struct sockaddr *)dst, sizeof *dst) == 0) {
        rc = 0;
    } else if (errno == EINPROGRESS) {
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0 &&
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) == 0 &&
            err == 0)
            rc = 0;
    }

    if (rc != 0) {
        close(fd);
        return -1;
    }

    fcntl(fd, F_SETFL, flags);
    set_io_timeouts(fd);
    return fd;
}

static int make_addr(const char *ip, struct sockaddr_in *out)
{
    memset(out, 0, sizeof *out);
    out->sin_family = AF_INET;
    return inet_pton(AF_INET, ip, &out->sin_addr) == 1 ? 0 : -1;
}

/* DNS lookup with a hard time limit via SIGALRM. */
static int resolve_ipv4(const char *name, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    alarm_fired = 0;
    alarm(DNS_TIMEOUT_SEC);
    rc = getaddrinfo(name, "80", &hints, &res);
    alarm(0);

    if (rc != 0 || res == NULL || alarm_fired) {
        if (res)
            freeaddrinfo(res);
        return -1;
    }

    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

/* Minimal CoAP-style CON GET for "/status". Returns 0 if any reply came back. */
static int coap_poll(const char *ip, uint16_t mid)
{
    unsigned char msg[13] = {0x42, 0x01, 0, 0, 0x7c, 0x21, 0xB6,
                             's', 't', 'a', 't', 'u', 's'};
    unsigned char reply[64];
    struct sockaddr_in dst;
    struct timeval tv;
    int fd;
    ssize_t n;

    msg[2] = (unsigned char)(mid >> 8);
    msg[3] = (unsigned char)(mid & 0xff);

    if (make_addr(ip, &dst) != 0)
        return -1;
    dst.sin_port = htons(COAP_PORT);

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;

    tv.tv_sec = CONNECT_TIMEOUT;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

    if (sendto(fd, msg, sizeof msg, 0, (struct sockaddr *)&dst, sizeof dst) < 0) {
        close(fd);
        return -1;
    }

    n = recv(fd, reply, sizeof reply, 0);
    close(fd);
    return n > 0 ? 0 : -1;
}

/* Simple HTTP/1.0 GET. Returns bytes received, or -1 on failure. */
static long http_get(struct sockaddr_in *dst, const char *host,
                     const char *path, char *buf, size_t cap)
{
    char req[256];
    size_t total = 0;
    ssize_t n;
    int fd;

    fd = open_connection(dst, HTTP_PORT, CONNECT_TIMEOUT);
    if (fd < 0)
        return -1;

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: gw-poller/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);

    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    while (total + 1 < cap &&
           (n = recv(fd, buf + total, cap - total - 1, 0)) > 0)
        total += (size_t)n;

    buf[total] = '\0';
    close(fd);
    return (long)total;
}

/* Append one line to the log, rotating when it grows too big. Returns line count. */
static long count_log_lines(void);

static long append_log(const char *line, unsigned iter)
{
    struct stat st;
    FILE *f;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, ROTATED_PATH);

    if (iter % 10 == 0)
        remove(ROTATED_PATH);

    f = fopen(LOG_PATH, "a");
    if (f) {
        fputs(line, f);
        fclose(f);
    }

    return count_log_lines();
}

static long count_log_lines(void)
{
    FILE *f = fopen(LOG_PATH, "r");
    long lines = 0;
    int c;

    if (!f)
        return 0;

    while ((c = fgetc(f)) != EOF)
        if (c == '\n')
            lines++;

    fclose(f);
    return lines;
}

static void load_state(unsigned *iter, unsigned *ok, long *lines)
{
    FILE *f = fopen(STATE_PATH, "r");

    if (!f)
        return;

    if (fscanf(f, "iter=%u ok=%u lines=%ld", iter, ok, lines) != 3) {
        *iter = 0;
        *ok = 0;
        *lines = 0;
    }
    fclose(f);
}

static void save_state(unsigned iter, unsigned ok, long lines)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;

    fprintf(f, "iter=%u ok=%u lines=%ld\n", iter, ok, lines);
    fclose(f);
}

int main(void)
{
    struct sigaction act;
    time_t start = time(NULL);
    unsigned iter = 0, ok = 0;
    long lines = 0;
    size_t i;

    memset(&act, 0, sizeof act);
    act.sa_handler = on_alarm;
    sigaction(SIGALRM, &act, NULL);
    signal(SIGPIPE, SIG_IGN);

    load_state(&iter, &ok, &lines);

    while (!time_up(start)) {
        double readings[32], mean, var;
        char body[160], line[224];
        char buf[1024];

        iter++;

        /* CPU work: generate a window of readings and summarise it. */
        for (i = 0; i < 32; i++)
            readings[i] = 20.0 + (double)(lcg_next() % 1000) / 100.0;
        compute_stats(readings, 32, &mean, &var);

        snprintf(body, sizeof body, "t=%ld iter=%u mean=%.2f var=%.3f",
                 (long)time(NULL), iter, mean, var);
        snprintf(line, sizeof line, "%s cksum=%04x\n", body,
                 fletcher16((const unsigned char *)body, strlen(body)));

        lines = append_log(line, iter);

        /* Poll child devices on the internal network. */
        for (i = 0; i < N_INTERNAL && !time_up(start); i++) {
            struct sockaddr_in dst;
            uint16_t mid = (uint16_t)(iter * 7 + i);

            if (coap_poll(internal_hosts[i], mid) == 0)
                ok++;

            if (make_addr(internal_hosts[i], &dst) == 0) {
                int fd = open_connection(&dst, 80, CONNECT_TIMEOUT);
                if (fd >= 0) {
                    close(fd);
                    ok++;
                }
                if (http_get(&dst, internal_hosts[i], "/status",
                             buf, sizeof buf) > 0) {
                    int code = 0;
                    if (sscanf(buf, "HTTP/%*s %d", &code) == 1 && code == 200)
                        ok++;
                }
            }
        }

        /* Resolve and query external hosts. Failures are silent. */
        for (i = 0; i < N_EXTERNAL && !time_up(start); i++) {
            struct sockaddr_in dst;

            if (resolve_ipv4(external_hosts[i], &dst) != 0)
                continue;
            if (http_get(&dst, external_hosts[i], "/", buf, sizeof buf) > 0)
                ok++;
        }

        save_state(iter, ok, lines);
        sleep(LOOP_PAUSE_SEC);
    }

    save_state(iter, ok, lines);
    return 0;
}
