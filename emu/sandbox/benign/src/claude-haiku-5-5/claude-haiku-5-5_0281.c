/*
 * iot_telemetry.c - benign sensor telemetry agent for an OpenWrt device.
 * Samples a simulated sensor, keeps a rotating local log under /tmp,
 * reports telemetry over UDP, and periodically syncs the log to a server.
 * Runs for about 120 seconds and exits with status 0.
 */
#define _POSIX_C_SOURCE 200809L

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#define VARIATION_SEED    0xf2b972d8627aULL
#define RUN_SECONDS       120
#define LOOP_PAUSE_MS    1500
#define NET_TIMEOUT_SEC     2
#define SYNC_EVERY          5
#define DNS_EVERY           4
#define HTTP_EVERY          3
#define WINDOW             32
#define LOG_ROTATE_BYTES   4096
#define DATA_ROTATE_BYTES  8192
#define SYNC_TAIL_BYTES    1024

#define DIR_PATH    "/tmp/iot_telemetry"
#define LOG_PATH    DIR_PATH "/device.log"
#define LOG_OLD     DIR_PATH "/device.log.1"
#define DATA_PATH   DIR_PATH "/readings.csv"
#define DATA_OLD    DIR_PATH "/readings.csv.1"
#define STATE_PATH  DIR_PATH "/state.dat"

#define UDP_PORT     5005
#define HTTP_PORT      80
#define SYNC_PORT    8080

static const char *INTERNAL_HOSTS[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
#define N_INTERNAL 3

static const char *EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_EXTERNAL 3

static uint64_t rng_state = VARIATION_SEED;
static double window_vals[WINDOW];
static unsigned long iteration = 0;
static uint32_t last_crc = 0;

/* ---------- small utilities ---------- */

static uint64_t xorshift(void)
{
    uint64_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    rng_state = x;
    return x;
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
    }
    return ~crc;
}

static double elapsed_sec(const struct timespec *t0)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)(t.tv_sec - t0->tv_sec) +
           (double)(t.tv_nsec - t0->tv_nsec) / 1e9;
}

static void pause_ms(long ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static void now_str(char *buf, size_t n)
{
    time_t t = time(NULL);
    struct tm tm;
    gmtime_r(&t, &tm);
    strftime(buf, n, "%Y-%m-%dT%H:%M:%SZ", &tm);
}

static void log_msg(const char *fmt, ...)
{
    char ts[32];
    now_str(ts, sizeof ts);

    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%s seq=%lu ", ts, iteration);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

/* ---------- filesystem (only under /tmp) ---------- */

static void ensure_dir(void)
{
    if (mkdir(DIR_PATH, 0755) != 0 && errno != EEXIST)
        return; /* logging will fail quietly */
}

static void ensure_data_header(void)
{
    FILE *f = fopen(DATA_PATH, "w");
    if (!f)
        return;
    fprintf(f, "seq,value,mean,var,crc\n");
    fclose(f);
}

static void load_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return;
    unsigned long it = 0;
    unsigned int crc = 0;
    if (fscanf(f, "iteration=%lu crc=%x", &it, &crc) == 2) {
        iteration = it;
        last_crc = crc;
    }
    fclose(f);
}

static void save_state(void)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iteration=%lu crc=%08x\n", iteration, last_crc);
    fclose(f);
}

static size_t read_tail(const char *path, char *buf, size_t max)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    long start = size > (long)max ? size - (long)max : 0;
    fseek(f, start, SEEK_SET);
    size_t n = fread(buf, 1, max, f);
    fclose(f);
    return n;
}

/* Read back the value field of the last CSV line written. */
static double read_back_reading(void)
{
    char buf[257];
    size_t n = read_tail(DATA_PATH, buf, 256);
    buf[n] = '\0';

    char *nl = strrchr(buf, '\n');
    if (!nl)
        return -1.0;
    *nl = '\0';

    char *start = strrchr(buf, '\n');
    start = start ? start + 1 : buf;

    char *comma = strchr(start, ',');
    if (!comma)
        return -1.0;
    return strtod(comma + 1, NULL);
}

static void rotate_files(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_OLD);
        rename(LOG_PATH, LOG_OLD);
    }
    if (stat(DATA_PATH, &st) == 0 && st.st_size > DATA_ROTATE_BYTES) {
        remove(DATA_OLD);
        rename(DATA_PATH, DATA_OLD);
        ensure_data_header();
    }
}

/* ---------- networking with short timeouts ---------- */

static int make_addr(struct sockaddr_in *sa, const char *ip, unsigned short port)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1;
}

static int connect_timeout(const struct sockaddr *sa, socklen_t len, int secs)
{
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, sa, len);
    if (rc < 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { secs, 0 };
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t el = sizeof err;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) < 0 || err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);

    struct timeval io = { secs, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
    return fd;
}

static int send_all(int fd, const char *buf, size_t len)
{
    size_t off = 0;
    while (off < len) {
        ssize_t n = send(fd, buf + off, len - off, MSG_NOSIGNAL);
        if (n <= 0)
            return -1;
        off += (size_t)n;
    }
    return 0;
}

/* Sends a GET (body == NULL) or POST, reads up to rlen-1 bytes of response. */
static long http_request(int fd, const char *host, const char *path,
                         const char *body, char *resp, size_t rlen)
{
    char req[2048];
    int n;

    if (body) {
        n = snprintf(req, sizeof req,
                     "POST %s HTTP/1.1\r\nHost: %s\r\n"
                     "User-Agent: iot-telemetry/1.0\r\n"
                     "Content-Type: text/plain\r\n"
                     "Content-Length: %zu\r\nConnection: close\r\n\r\n%s",
                     path, host, strlen(body), body);
    } else {
        n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.1\r\nHost: %s\r\n"
                     "User-Agent: iot-telemetry/1.0\r\n"
                     "Connection: close\r\n\r\n",
                     path, host);
    }
    if (n < 0 || (size_t)n >= sizeof req)
        return -1;
    if (send_all(fd, req, (size_t)n) < 0)
        return -1;

    size_t total = 0;
    for (;;) {
        ssize_t r = recv(fd, resp + total, rlen - 1 - total, 0);
        if (r <= 0)
            break;
        total += (size_t)r;
        if (total >= rlen - 1)
            break;
    }
    resp[total] = '\0';
    return (long)total;
}

/* ---------- workload cycles ---------- */

static void cycle_sensor(void)
{
    double v = 20.0 + (double)(xorshift() % 1000) / 100.0; /* 20.00 .. 29.99 */
    window_vals[(iteration - 1) % WINDOW] = v;

    size_t n = iteration < WINDOW ? (size_t)iteration : WINDOW;
    double sum = 0.0, mn = 1e9, mx = -1e9, var = 0.0;
    for (size_t i = 0; i < n; i++) {
        double x = window_vals[i];
        sum += x;
        if (x < mn) mn = x;
        if (x > mx) mx = x;
    }
    double mean = sum / (double)n;
    for (size_t i = 0; i < n; i++) {
        double d = window_vals[i] - mean;
        var += d * d;
    }
    var /= (double)n;

    char line[160];
    int len = snprintf(line, sizeof line, "%lu,%.2f,%.3f,%.4f",
                       iteration, v, mean, var);
    if (len < 0)
        return;
    uint32_t crc = crc32_buf((const unsigned char *)line, (size_t)len);
    last_crc = crc;

    FILE *f = fopen(DATA_PATH, "a");
    if (f) {
        fprintf(f, "%s,%08x\n", line, crc);
        fclose(f);
    }

    double back = read_back_reading();
    log_msg("sample value=%.2f mean=%.3f var=%.4f min=%.2f max=%.2f readback=%.2f",
            v, mean, var, mn, mx, back);
}

static void cycle_udp(void)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    char msg[160];
    snprintf(msg, sizeof msg, "TELEM dev=iot-node seq=%lu crc=%08x ts=%ld",
             iteration, last_crc, (long)time(NULL));

    for (size_t i = 0; i < N_INTERNAL; i++) {
        struct sockaddr_in sa;
        if (!make_addr(&sa, INTERNAL_HOSTS[i], UDP_PORT))
            continue;
        sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof sa);
    }
    close(fd);
}

static void cycle_tcp(void)
{
    const char *host = INTERNAL_HOSTS[iteration % N_INTERNAL];
    struct sockaddr_in sa;
    if (!make_addr(&sa, host, SYNC_PORT))
        return;

    int fd = connect_timeout((const struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_SEC);
    if (fd < 0) {
        log_msg("tcp %s:%d unreachable", host, SYNC_PORT);
        return;
    }
    send_all(fd, "HELLO iot-node\n", 15);
    close(fd);
    log_msg("tcp %s:%d connected", host, SYNC_PORT);
}

static void cycle_http(void)
{
    const char *host = INTERNAL_HOSTS[(iteration / HTTP_EVERY) % N_INTERNAL];
    struct sockaddr_in sa;
    char resp[512];
    if (!make_addr(&sa, host, HTTP_PORT))
        return;

    int fd = connect_timeout((const struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_SEC);
    if (fd < 0) {
        log_msg("http %s unreachable", host);
        return;
    }
    long n = http_request(fd, host, "/status", NULL, resp, sizeof resp);
    close(fd);
    log_msg("http %s bytes=%ld", host, n);
}

static void cycle_external(void)
{
    char resp[512];

    for (size_t i = 0; i < N_EXTERNAL; i++) {
        const char *host = EXTERNAL_HOSTS[i];
        struct addrinfo hints, *res = NULL, *ai;

        memset(&hints, 0, sizeof hints);
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;

        if (getaddrinfo(host, "80", &hints, &res) != 0) {
            log_msg("dns %s failed", host);
            continue;
        }

        int fd = -1;
        for (ai = res; ai && fd < 0; ai = ai->ai_next)
            fd = connect_timeout(ai->ai_addr, ai->ai_addrlen, NET_TIMEOUT_SEC);
        freeaddrinfo(res);

        if (fd < 0) {
            log_msg("ext %s unreachable", host);
            continue;
        }

        long n = http_request(fd, host, "/", NULL, resp, sizeof resp);
        close(fd);
        log_msg("ext %s bytes=%ld status=%.12s", host, n, n > 0 ? resp : "none");
    }
}

static void cycle_sync(void)
{
    char tail[SYNC_TAIL_BYTES + 1];
    size_t tl = read_tail(LOG_PATH, tail, SYNC_TAIL_BYTES);
    tail[tl] = '\0';

    const char *host = INTERNAL_HOSTS[0];
    struct sockaddr_in sa;
    if (!make_addr(&sa, host, SYNC_PORT))
        return;

    int fd = connect_timeout((const struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_SEC);
    if (fd < 0) {
        log_msg("sync %s unreachable", host);
        return;
    }

    char resp[256];
    long n = http_request(fd, host, "/sync", tail, resp, sizeof resp);
    close(fd);
    log_msg("sync bytes=%zu resp=%ld", tl, n);
}

/* ---------- main ---------- */

int main(void)
{
    struct timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);

    signal(SIGPIPE, SIG_IGN);

    ensure_dir();
    load_state();
    rng_state ^= (uint64_t)iteration;

    struct stat st;
    if (stat(DATA_PATH, &st) != 0)
        ensure_data_header();

    log_msg("start seed=%016llx resumed_iteration=%lu",
            (unsigned long long)VARIATION_SEED, iteration);

    for (;;) {
        if (elapsed_sec(&t0) >= RUN_SECONDS)
            break;

        iteration++;

        cycle_sensor();
        cycle_udp();
        cycle_tcp();

        if (iteration % HTTP_EVERY == 0)
            cycle_http();
        if (iteration % DNS_EVERY == 0)
            cycle_external();
        if (iteration % SYNC_EVERY == 0)
            cycle_sync();

        rotate_files();
        save_state();
        pause_ms(LOOP_PAUSE_MS);
    }

    log_msg("done iterations=%lu", iteration);
    return 0;
}
