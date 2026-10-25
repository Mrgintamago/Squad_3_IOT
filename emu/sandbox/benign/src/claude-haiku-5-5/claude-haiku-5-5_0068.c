/* iot_telemetry.c - benign IoT device telemetry agent for OpenWrt (musl libc) */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define VARIATION_SEED    307564579362ULL
#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    5
#define IO_TIMEOUT_MS     1500
#define HTTP_BUF_SIZE     1024
#define LOG_ROTATE_BYTES  16384
#define READ_WINDOW       32
#define APPEND_PER_LOOP   4

#define CONTROLLER_IP     "172.50.0.1"
#define PEER_IP           "172.50.0.2"
#define GATEWAY_IP        "192.168.1.1"
#define HEARTBEAT_PORT    7000
#define TELEMETRY_PORT    9000
#define PEER_TCP_PORT    8080
#define HTTP_PORT         80

#define LOG_PATH          "/tmp/iot_device.log"
#define STATE_PATH       "/tmp/iot_device.state"
#define READINGS_PATH     "/tmp/iot_readings.csv"

static const char *external_hosts[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

typedef struct {
    unsigned long seq;
    unsigned int  missed;
} hb_state_t;

static uint64_t rng_state = VARIATION_SEED;

static uint32_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static time_t now_sec(void)
{
    return time(NULL);
}

static void log_event(const char *fmt, ...)
{
    struct stat st;
    va_list ap;
    FILE *f;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        char old[64];
        snprintf(old, sizeof old, "%s.1", LOG_PATH);
        rename(LOG_PATH, old);
    }

    f = fopen(LOG_PATH, "a");
    if (!f)
        return;

    fprintf(f, "[%ld] ", (long)now_sec());
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static uint16_t fletcher16(const unsigned char *d, size_t n)
{
    uint16_t s1 = 0, s2 = 0;
    size_t i;

    for (i = 0; i < n; i++) {
        s1 = (uint16_t)((s1 + d[i]) % 255);
        s2 = (uint16_t)((s2 + s1) % 255);
    }
    return (uint16_t)((s2 << 8) | s1);
}

static void load_state(hb_state_t *s)
{
    FILE *f = fopen(STATE_PATH, "r");

    s->seq = 0;
    s->missed = 0;
    if (!f)
        return;
    (void)fscanf(f, "%lu %u", &s->seq, &s->missed);
    fclose(f);
}

static void save_state(const hb_state_t *s)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "%lu %u\n", s->seq, s->missed);
    fclose(f);
}

static int fill_addr(struct sockaddr_in *sa, const char *ip, unsigned short port)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static void set_io_timeout(int fd, int ms)
{
    struct timeval tv;

    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int wait_writable(int fd, int ms)
{
    fd_set set;
    struct timeval tv;

    FD_ZERO(&set);
    FD_SET(fd, &set);
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    return select(fd + 1, NULL, &set, NULL, &tv);
}

/* Non-blocking connect bounded by ms; returns connected fd or -1. */
static int tcp_connect_timeout(const char *ip, unsigned short port, int ms)
{
    struct sockaddr_in sa;
    socklen_t len = sizeof(int);
    int fd, flags, err = 0, connected = 0;

    if (fill_addr(&sa, ip, port) != 0)
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) == 0) {
        connected = 1;
    } else if (errno == EINPROGRESS) {
        if (wait_writable(fd, ms) > 0 &&
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) == 0 &&
            err == 0)
            connected = 1;
    }

    if (!connected) {
        close(fd);
        return -1;
    }

    fcntl(fd, F_SETFL, flags);
    set_io_timeout(fd, IO_TIMEOUT_MS);
    return fd;
}

static int heartbeat(hb_state_t *hs)
{
    struct sockaddr_in sa, from;
    socklen_t fl = sizeof from;
    char msg[96], reply[64];
    ssize_t n;
    int fd, len, ok = 0;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return 0;
    if (fill_addr(&sa, CONTROLLER_IP, HEARTBEAT_PORT) != 0) {
        close(fd);
        return 0;
    }
    set_io_timeout(fd, IO_TIMEOUT_MS);

    hs->seq++;
    len = snprintf(msg, sizeof msg, "HB seq=%lu uptime=%ld\n",
                   hs->seq, (long)now_sec());
    (void)sendto(fd, msg, (size_t)len, 0, (struct sockaddr *)&sa, sizeof sa);

    n = recvfrom(fd, reply, sizeof reply - 1, 0, (struct sockaddr *)&from, &fl);
    if (n > 0) {
        reply[n] = '\0';
        if (strncmp(reply, "ACK", 3) == 0)
            ok = 1;
    }
    close(fd);

    if (ok)
        hs->missed = 0;
    else
        hs->missed++;
    return ok;
}

static void send_telemetry(double mean, double var, uint16_t ck)
{
    struct sockaddr_in sa;
    char msg[96];
    int fd, len;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    if (fill_addr(&sa, GATEWAY_IP, TELEMETRY_PORT) == 0) {
        len = snprintf(msg, sizeof msg, "TEL mean=%.3f var=%.3f ck=%04x\n",
                       mean, var, (unsigned)ck);
        (void)sendto(fd, msg, (size_t)len, 0, (struct sockaddr *)&sa, sizeof sa);
    }
    close(fd);
}

static int http_get(const char *ip, const char *host, const char *path,
                    unsigned short port)
{
    char req[512], buf[HTTP_BUF_SIZE];
    int fd, len, status = -1;
    ssize_t n;

    len = snprintf(req, sizeof req,
                   "GET %s HTTP/1.0\r\nHost: %s\r\n"
                   "User-Agent: iot-agent/1.0\r\nConnection: close\r\n\r\n",
                   path, host);

    fd = tcp_connect_timeout(ip, port, IO_TIMEOUT_MS);
    if (fd < 0)
        return -1;

    if (send(fd, req, (size_t)len, 0) == len) {
        n = recv(fd, buf, sizeof buf - 1, 0);
        if (n > 0) {
            buf[n] = '\0';
            if (sscanf(buf, "HTTP/%*d.%*d %d", &status) != 1)
                status = -1;
        }
    }
    close(fd);
    return status;
}

static void external_checks(void)
{
    size_t i;

    for (i = 0; i < N_EXTERNAL; i++) {
        struct addrinfo hints, *res = NULL;
        char ip[INET_ADDRSTRLEN];
        int rc, st;

        memset(&hints, 0, sizeof hints);
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;

        rc = getaddrinfo(external_hosts[i], "80", &hints, &res);
        if (rc != 0 || !res) {
            log_event("dns %s failed", external_hosts[i]);
            continue;
        }

        inet_ntop(AF_INET, &((struct sockaddr_in *)res->ai_addr)->sin_addr,
                  ip, sizeof ip);
        freeaddrinfo(res);

        st = http_get(ip, external_hosts[i], "/", HTTP_PORT);
        log_event("dns %s -> %s http=%d", external_hosts[i], ip, st);
    }
}

static double sample_reading(void)
{
    return 20.0 + (double)(rng_next() % 1000) / 100.0;
}

static void append_readings(int count)
{
    FILE *f = fopen(READINGS_PATH, "a");
    int i;

    if (!f)
        return;
    for (i = 0; i < count; i++) {
        long ts = (long)now_sec();
        double v = sample_reading();
        fprintf(f, "%ld,%.2f\n", ts, v);
    }
    fclose(f);
}

/* Reads back the most recent READ_WINDOW values from the readings file. */
static size_t read_back_window(double *out)
{
    FILE *f = fopen(READINGS_PATH, "r");
    double ring[READ_WINDOW];
    char line[128];
    size_t total = 0, n, i;

    if (!f)
        return 0;

    while (fgets(line, sizeof line, f)) {
        long ts;
        double v;
        if (sscanf(line, "%ld,%lf", &ts, &v) == 2) {
            ring[total % READ_WINDOW] = v;
            total++;
        }
    }
    fclose(f);

    n = total < READ_WINDOW ? total : READ_WINDOW;
    for (i = 0; i < n; i++)
        out[i] = ring[(total - n + i) % READ_WINDOW];
    return n;
}

static void compute_stats(const double *v, size_t n, double *mean, double *var)
{
    double sum = 0.0, ss = 0.0;
    size_t i;

    if (n == 0) {
        *mean = 0.0;
        *var = 0.0;
        return;
    }
    for (i = 0; i < n; i++)
        sum += v[i];
    *mean = sum / (double)n;

    for (i = 0; i < n; i++) {
        double d = v[i] - *mean;
        ss += d * d;
    }
    *var = ss / (double)n;
}

int main(void)
{
    time_t start = now_sec();
    time_t deadline = start + RUN_SECONDS;
    hb_state_t hs;
    unsigned long iter = 0;
    double window[READ_WINDOW];

    load_state(&hs);
    log_event("agent start seed=%llu", (unsigned long long)VARIATION_SEED);

    while (now_sec() < deadline) {
        double mean, var;
        uint16_t ck;
        size_t n;
        time_t remaining;

        iter++;

        heartbeat(&hs);
        if (hs.missed >= 3)
            log_event("missed heartbeats: %u", hs.missed);
        save_state(&hs);

        append_readings(APPEND_PER_LOOP);
        n = read_back_window(window);
        compute_stats(window, n, &mean, &var);
        ck = fletcher16((const unsigned char *)window, n * sizeof window[0]);
        log_event("iter=%lu n=%lu mean=%.3f var=%.3f ck=%04x",
                  iter, (unsigned long)n, mean, var, (unsigned)ck);

        send_telemetry(mean, var, ck);

        if (iter % 3 == 0) {
            int fd = tcp_connect_timeout(PEER_IP, PEER_TCP_PORT, IO_TIMEOUT_MS);
            log_event("peer tcp %s:%d %s", PEER_IP, PEER_TCP_PORT,
                      fd >= 0 ? "up" : "unreachable");
            if (fd >= 0)
                close(fd);
        }

        if (iter % 4 == 0) {
            int st = http_get(CONTROLLER_IP, CONTROLLER_IP, "/api/status", HTTP_PORT);
            log_event("controller http status=%d", st);
        }

        if (iter % 5 == 0)
            external_checks();

        if (iter % 10 == 0) {
            remove(READINGS_PATH);
            log_event("rotated readings file");
        }

        remaining = deadline - now_sec();
        if (remaining <= 0)
            break;
        sleep((unsigned int)(remaining < LOOP_SLEEP_SEC ? remaining : LOOP_SLEEP_SEC));
    }

    log_event("agent stop");
    return 0;
}
