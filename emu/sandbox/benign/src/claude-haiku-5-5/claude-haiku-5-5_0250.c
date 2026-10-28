/*
 * iot_telemetry.c - simulated environmental sensor node for OpenWrt (musl).
 *
 * Reads simulated temperature/humidity, keeps rolling statistics, logs
 * readings to /tmp, sends telemetry over UDP and makes short network
 * connections to fixed internal and external endpoints. All network
 * operations use bounded timeouts and fail quietly.
 */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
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
#define LOOP_SLEEP_SEC     5
#define CONNECT_TIMEOUT_MS 2000
#define IO_TIMEOUT_SEC     2
#define TELEMETRY_PORT     8125
#define TCP_PROBE_PORT     1883
#define HTTP_PORT          80
#define LOG_FILE           "/tmp/iot_readings.log"
#define LOG_ROLL_FILE      "/tmp/iot_readings.log.1"
#define STATE_FILE         "/tmp/iot_state.dat"
#define LOG_ROLL_BYTES     4096L
#define WINDOW             32
#define SEED               0x5dc9eef73d95ULL

static const char *const INTERNAL_HOSTS[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *const EXTERNAL_HOSTS[] = {"www.google.com", "www.bing.com", "example.com"};
#define N_INTERNAL (sizeof INTERNAL_HOSTS / sizeof INTERNAL_HOSTS[0])
#define N_EXTERNAL (sizeof EXTERNAL_HOSTS / sizeof EXTERNAL_HOSTS[0])

/* ---------- simulated sensors ---------- */

static unsigned int rng_state;

static unsigned int next_rand(void)
{
    rng_state = rng_state * 1103515245u + 12345u;
    return (rng_state >> 16) & 0x7fffu;
}

/* Uniform noise in [-1.0, 1.0] */
static double noise(void)
{
    return ((double)(next_rand() % 2001u) - 1000.0) / 1000.0;
}

typedef struct {
    double temp_c;
    double humidity;
} reading_t;

static double clampd(double v, double lo, double hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void read_sensors(reading_t *r)
{
    r->temp_c = clampd(r->temp_c + 0.3 * noise(), 10.0, 40.0);
    r->humidity = clampd(r->humidity + 1.0 * noise(), 20.0, 90.0);
}

/* ---------- computation ---------- */

static unsigned short fletcher16(const unsigned char *data, size_t len)
{
    unsigned int s1 = 0, s2 = 0;
    for (size_t i = 0; i < len; i++) {
        s1 = (s1 + data[i]) % 255u;
        s2 = (s2 + s1) % 255u;
    }
    return (unsigned short)((s2 << 8) | s1);
}

typedef struct {
    double buf[WINDOW];
    int count;
    int head;
} window_t;

static void window_push(window_t *w, double v)
{
    w->buf[w->head] = v;
    w->head = (w->head + 1) % WINDOW;
    if (w->count < WINDOW)
        w->count++;
}

static void window_stats(const window_t *w, double *mean, double *var,
                         double *mn, double *mx)
{
    if (w->count == 0) {
        *mean = *var = *mn = *mx = 0.0;
        return;
    }
    double sum = 0.0, sq = 0.0;
    *mn = *mx = w->buf[0];
    for (int i = 0; i < w->count; i++) {
        double v = w->buf[i];
        sum += v;
        sq += v * v;
        if (v < *mn) *mn = v;
        if (v > *mx) *mx = v;
    }
    *mean = sum / w->count;
    *var = sq / w->count - (*mean) * (*mean);
}

/* ---------- networking helpers ---------- */

static void set_io_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Connect with a bounded timeout. Returns a blocking fd with I/O timeouts, or -1. */
static int connect_timeout(const struct sockaddr *sa, socklen_t salen)
{
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, sa, salen);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv;
        tv.tv_sec = CONNECT_TIMEOUT_MS / 1000;
        tv.tv_usec = (CONNECT_TIMEOUT_MS % 1000) * 1000;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t el = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);   /* back to blocking; I/O is bounded by timeouts */
    set_io_timeouts(fd);
    return fd;
}

static int make_ipv4_addr(struct sockaddr_in *sa, const char *ip, int port)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons((unsigned short)port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static void send_udp_telemetry(const char *json, size_t len)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    set_io_timeouts(fd);

    for (size_t i = 0; i < N_INTERNAL; i++) {
        struct sockaddr_in dst;
        if (make_ipv4_addr(&dst, INTERNAL_HOSTS[i], TELEMETRY_PORT) == 0)
            sendto(fd, json, len, 0, (struct sockaddr *)&dst, sizeof dst);
    }
    close(fd);
}

static void tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    if (make_ipv4_addr(&sa, ip, port) != 0)
        return;
    int fd = connect_timeout((struct sockaddr *)&sa, sizeof sa);
    if (fd >= 0)
        close(fd);
}

/* Sends a GET and drains up to ~4 KiB of response. Returns bytes read or -1. */
static long http_get(int fd, const char *host, const char *path)
{
    char req[512];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: iot-node/1.0\r\n"
                     "Connection: close\r\n\r\n",
                     path, host);
    if (n < 0 || (size_t)n >= sizeof req)
        return -1;
    if (send(fd, req, (size_t)n, 0) != n)
        return -1;

    char resp[512];
    long total = 0;
    ssize_t r;
    while (total < 4096 && (r = recv(fd, resp, sizeof resp, 0)) > 0)
        total += (long)r;
    return total;
}

static void http_internal(const char *ip)
{
    struct sockaddr_in sa;
    if (make_ipv4_addr(&sa, ip, HTTP_PORT) != 0)
        return;
    int fd = connect_timeout((struct sockaddr *)&sa, sizeof sa);
    if (fd < 0)
        return;
    http_get(fd, ip, "/status");
    close(fd);
}

/* DNS lookup, then HTTP GET on port 80. Lookup failures are ignored. */
static void fetch_external(const char *host)
{
    struct addrinfo hints, *res = NULL, *ai;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return;

    int fd = -1;
    for (ai = res; ai != NULL && fd < 0; ai = ai->ai_next)
        fd = connect_timeout(ai->ai_addr, ai->ai_addrlen);
    freeaddrinfo(res);

    if (fd < 0)
        return;
    http_get(fd, host, "/");
    close(fd);
}

/* ---------- disk activity (confined to /tmp) ---------- */

static void log_reading(long iter, const reading_t *r, double mean, double var,
                        unsigned short ck)
{
    struct stat st;
    if (stat(LOG_FILE, &st) == 0 && st.st_size > LOG_ROLL_BYTES)
        rename(LOG_FILE, LOG_ROLL_FILE);      /* rotate */

    if (iter % 4 == 0)
        remove(LOG_ROLL_FILE);                /* occasionally delete old rotation */

    FILE *f = fopen(LOG_FILE, "a");
    if (!f)
        return;
    fprintf(f, "%ld,%.2f,%.2f,%.3f,%.3f,%04x\n",
            iter, r->temp_c, r->humidity, mean, var, (unsigned int)ck);
    fclose(f);
}

/* Reads back the tail of the log and returns a checksum of it. */
static unsigned short verify_log_tail(void)
{
    FILE *f = fopen(LOG_FILE, "r");
    if (!f)
        return 0;

    unsigned char buf[256];
    size_t n = 0;
    if (fseek(f, 0, SEEK_END) == 0) {
        long size = ftell(f);
        long start = size > (long)sizeof buf ? size - (long)sizeof buf : 0;
        if (fseek(f, start, SEEK_SET) == 0)
            n = fread(buf, 1, sizeof buf, f);
    }
    fclose(f);
    return fletcher16(buf, n);
}

static void save_state(long iter, const reading_t *r)
{
    FILE *f = fopen(STATE_FILE, "w");
    if (!f)
        return;
    fprintf(f, "iteration=%ld\nlast_temp=%.2f\nlast_humidity=%.2f\n",
            iter, r->temp_c, r->humidity);
    fclose(f);
}

static long load_state(reading_t *r)
{
    long iter = 0;
    FILE *f = fopen(STATE_FILE, "r");
    if (!f)
        return 0;
    int got = fscanf(f, "iteration=%ld\nlast_temp=%lf\nlast_humidity=%lf",
                     &iter, &r->temp_c, &r->humidity);
    fclose(f);
    if (got != 3) {
        iter = 0;
        r->temp_c = 22.0;
        r->humidity = 45.0;
    }
    return iter;
}

/* ---------- main loop ---------- */

int main(void)
{
    rng_state = (unsigned int)(SEED ^ (SEED >> 32));

    reading_t r = {22.0, 45.0};
    window_t win;
    memset(&win, 0, sizeof win);

    long iter = load_state(&r);

    time_t end = time(NULL) + RUN_SECONDS;

    while (time(NULL) < end) {
        iter++;

        read_sensors(&r);
        window_push(&win, r.temp_c);

        double mean, var, mn, mx;
        window_stats(&win, &mean, &var, &mn, &mx);

        char json[256];
        int n = snprintf(json, sizeof json,
                         "{\"node\":\"iot-node-01\",\"seq\":%ld,\"temp\":%.2f,"
                         "\"hum\":%.2f,\"mean\":%.2f,\"min\":%.2f,\"max\":%.2f}",
                         iter, r.temp_c, r.humidity, mean, mn, mx);
        if (n < 0 || (size_t)n >= sizeof json)
            n = 0;
        unsigned short ck = fletcher16((const unsigned char *)json, (size_t)n);

        log_reading(iter, &r, mean, var, ck);
        (void)verify_log_tail();
        save_state(iter, &r);

        send_udp_telemetry(json, (size_t)n);

        for (size_t i = 0; i < N_INTERNAL; i++)
            tcp_probe(INTERNAL_HOSTS[i], TCP_PROBE_PORT);

        http_internal("192.168.1.1");

        for (size_t i = 0; i < N_EXTERNAL; i++)
            fetch_external(EXTERNAL_HOSTS[i]);

        if (time(NULL) >= end)
            break;

        sleep(LOOP_SLEEP_SEC);
    }

    return 0;
}
