#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define DEVICE_SEED     0x5ded4154f34aULL
#define RUN_SECONDS     120
#define LOOP_PAUSE_S    5
#define LOG_DIR         "/tmp/iotdev"
#define LOG_PATH        LOG_DIR "/device.log"
#define LOG_OLD_PATH    LOG_DIR "/device.log.1"
#define STATE_PATH      LOG_DIR "/state.dat"
#define ROTATE_BYTES    4096L
#define NET_TIMEOUT_MS  800
#define READINGS        16
#define TELEMETRY_PORT  9000

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static uint64_t rng_state = DEVICE_SEED;

static uint64_t rng_next(void)
{
    /* xorshift64 */
    uint64_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    rng_state = x;
    return x;
}

static void ensure_dir(void)
{
    if (mkdir(LOG_DIR, 0755) != 0 && errno != EEXIST) {
        /* not fatal: logging will simply fail quietly */
    }
}

static void rotate_log(void)
{
    remove(LOG_OLD_PATH);
    rename(LOG_PATH, LOG_OLD_PATH);
}

static void log_line(const char *fmt, ...)
{
    struct stat st;
    va_list ap;
    FILE *f;

    if (stat(LOG_PATH, &st) == 0 && (long)st.st_size > ROTATE_BYTES)
        rotate_log();

    f = fopen(LOG_PATH, "a");
    if (!f)
        return;

    fprintf(f, "[%ld] ", (long)time(NULL));
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static uint16_t fletcher16(const unsigned char *data, size_t n)
{
    uint32_t a = 0, b = 0;
    size_t i;
    for (i = 0; i < n; i++) {
        a = (a + data[i]) % 255;
        b = (b + a) % 255;
    }
    return (uint16_t)((b << 8) | a);
}

static void compute_stats(const double *v, int n, double *mean, double *sd)
{
    double sum = 0.0, var = 0.0;
    int i;
    for (i = 0; i < n; i++)
        sum += v[i];
    *mean = sum / n;
    for (i = 0; i < n; i++)
        var += (v[i] - *mean) * (v[i] - *mean);
    *sd = (n > 1) ? __builtin_sqrt(var / (n - 1)) : 0.0;
}

static unsigned long load_counter(void)
{
    unsigned long c = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (f) {
        if (fscanf(f, "%lu", &c) != 1)
            c = 0;
        fclose(f);
    }
    return c;
}

static void save_counter(unsigned long c)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "%lu\n", c);
    fclose(f);
}

/* Resolve host and connect with a bounded timeout. Returns fd or -1. */
static int tcp_connect_timeout(const char *host, const char *port, int timeout_ms)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        int flags, rc;

        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;

        flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);

        rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
        if (rc == 0)
            break;

        if (errno == EINPROGRESS) {
            fd_set wfds;
            struct timeval tv;
            FD_ZERO(&wfds);
            FD_SET(fd, &wfds);
            tv.tv_sec = timeout_ms / 1000;
            tv.tv_usec = (timeout_ms % 1000) * 1000;

            if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0) {
                int err = 0;
                socklen_t el = sizeof err;
                getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
                if (err == 0)
                    break;
            }
        }

        close(fd);
        fd = -1;
    }

    freeaddrinfo(res);

    if (fd >= 0) {
        int flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
    }
    return fd;
}

static void udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    struct timeval tv;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;

    tv.tv_sec = 0;
    tv.tv_usec = NET_TIMEOUT_MS * 1000;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);

    close(fd);
}

/* Simple HTTP GET. Returns 0 if any response bytes were received, -1 otherwise. */
static int http_get(const char *host, const char *path)
{
    char req[512];
    char buf[256];
    struct timeval tv;
    ssize_t n;
    int fd;

    fd = tcp_connect_timeout(host, "80", NET_TIMEOUT_MS * 2);
    if (fd < 0)
        return -1;

    tv.tv_sec = 1;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    snprintf(req, sizeof req,
             "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: iotdev/1.0\r\nConnection: close\r\n\r\n",
             path, host);

    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    n = recv(fd, buf, sizeof buf - 1, 0);
    close(fd);
    return (n > 0) ? 0 : -1;
}

static void probe_internal(const char *ip, const char *telemetry)
{
    int fd;

    udp_telemetry(ip, telemetry);

    fd = tcp_connect_timeout(ip, "8080", NET_TIMEOUT_MS);
    if (fd >= 0)
        close(fd);

    http_get(ip, "/status");
}

static void sync_to_server(unsigned long counter, uint16_t ck)
{
    char path[160];
    snprintf(path, sizeof path, "/sync?dev=iot01&c=%lu&ck=%04x", counter, ck);
    if (http_get(internal_hosts[1], path) != 0)
        log_line("sync: no response (cycle %lu)", counter);
    else
        log_line("sync: ok (cycle %lu)", counter);
}

int main(void)
{
    time_t start = time(NULL);
    unsigned long counter;
    double readings[READINGS];

    ensure_dir();
    counter = load_counter();
    log_line("boot seed=%016llx counter=%lu", (unsigned long long)DEVICE_SEED, counter);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        double mean, sd;
        char rec[128];
        char telemetry[128];
        int len, i;
        uint16_t ck;

        counter++;

        /* simulated sensor readings */
        for (i = 0; i < READINGS; i++)
            readings[i] = 20.0 + (double)(rng_next() % 1000) / 100.0;

        compute_stats(readings, READINGS, &mean, &sd);

        len = snprintf(rec, sizeof rec, "cycle=%lu mean=%.2f sd=%.3f", counter, mean, sd);
        ck = fletcher16((const unsigned char *)rec, (size_t)len);
        log_line("%s ck=%04x", rec, ck);
        save_counter(counter);

        snprintf(telemetry, sizeof telemetry, "dev=iot01 c=%lu m=%.2f ck=%04x",
                 counter, mean, ck);

        for (i = 0; i < (int)(sizeof internal_hosts / sizeof internal_hosts[0]); i++)
            probe_internal(internal_hosts[i], telemetry);

        for (i = 0; i < (int)(sizeof external_hosts / sizeof external_hosts[0]); i++) {
            if (http_get(external_hosts[i], "/") == 0)
                log_line("fetch ok: %s", external_hosts[i]);
            else
                log_line("fetch failed: %s", external_hosts[i]);
        }

        sync_to_server(counter, ck);

        sleep(LOOP_PAUSE_S);
    }

    log_line("run complete after %lu cycles", counter);
    return 0;
}
