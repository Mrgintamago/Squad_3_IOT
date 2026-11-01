#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS      120
#define ITER_SLEEP_SEC   5
#define NET_TIMEOUT_SEC  2
#define LOG_DIR          "/tmp/iot_telemetry"
#define LOG_FILE         LOG_DIR "/device.log"
#define STATE_FILE       LOG_DIR "/state.dat"
#define READINGS_FILE    LOG_DIR "/readings.csv"
#define LOG_MAX_BYTES    4096
#define LOG_MAX_AGE_SEC  60
#define LOG_KEEP         3
#define WINDOW_SIZE      64
#define SEED             0x0f401c7f1aafULL

static uint64_t rng_state = SEED;
static time_t last_rotation = 0;
static unsigned long net_ok = 0;
static unsigned long net_fail = 0;

/* ---------- small PRNG (xorshift64) ---------- */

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

/* ---------- logging ---------- */

static void log_line(const char *fmt, ...)
{
    char ts[32];
    time_t now = time(NULL);
    struct tm tmv;
    va_list ap;
    FILE *f;

    if (!gmtime_r(&now, &tmv))
        return;
    strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%SZ", &tmv);

    f = fopen(LOG_FILE, "a");
    if (!f)
        return;
    fprintf(f, "%s ", ts);
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static void rotate_logs(void)
{
    struct stat st;
    time_t now = time(NULL);
    int need = 0;
    char a[256], b[256];
    int i;

    if (stat(LOG_FILE, &st) != 0 || st.st_size == 0)
        return;

    if (st.st_size >= LOG_MAX_BYTES)
        need = 1;
    if (difftime(now, last_rotation) >= LOG_MAX_AGE_SEC)
        need = 1;
    if (!need)
        return;

    snprintf(a, sizeof a, "%s.%d", LOG_FILE, LOG_KEEP);
    unlink(a);
    for (i = LOG_KEEP - 1; i >= 1; i--) {
        snprintf(a, sizeof a, "%s.%d", LOG_FILE, i);
        snprintf(b, sizeof b, "%s.%d", LOG_FILE, i + 1);
        rename(a, b);
    }
    rename(LOG_FILE, LOG_FILE ".1");
    last_rotation = now;
    log_line("log rotated");
}

/* ---------- readings, state, checksums ---------- */

static void readings_append(double v)
{
    FILE *f = fopen(READINGS_FILE, "a");
    if (!f)
        return;
    fprintf(f, "%.3f\n", v);
    fclose(f);
}

static int file_checksum(const char *path, uint32_t *out)
{
    unsigned char buf[512];
    uint32_t h = 2166136261u;   /* FNV-1a 32-bit */
    size_t n, i;
    FILE *f = fopen(path, "rb");

    if (!f)
        return -1;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        for (i = 0; i < n; i++) {
            h ^= buf[i];
            h *= 16777619u;
        }
    }
    fclose(f);
    *out = h;
    return 0;
}

static void state_save(unsigned long iter)
{
    FILE *f = fopen(STATE_FILE, "w");
    if (!f)
        return;
    fprintf(f, "%lu\n", iter);
    fclose(f);
}

static unsigned long state_load(void)
{
    unsigned long iter = 0;
    FILE *f = fopen(STATE_FILE, "r");
    if (!f)
        return 0;
    if (fscanf(f, "%lu", &iter) != 1)
        iter = 0;
    fclose(f);
    return iter;
}

static void stats_compute(const double *v, size_t n,
                          double *mean, double *sd, double *mn, double *mx)
{
    double sum = 0.0, var = 0.0;
    size_t i;

    *mn = *mx = v[0];
    for (i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < *mn) *mn = v[i];
        if (v[i] > *mx) *mx = v[i];
    }
    *mean = sum / (double)n;
    for (i = 0; i < n; i++)
        var += (v[i] - *mean) * (v[i] - *mean);
    *sd = (n > 1) ? sqrt_approx(var / (double)(n - 1)) : 0.0;
}

/* ---------- networking (all bounded by timeouts) ---------- */

static void set_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_timeout(int fd, const struct sockaddr *sa,
                           socklen_t len, int secs)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int r;

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    r = connect(fd, sa, len);
    if (r < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t el = sizeof err;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        r = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (r > 0) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            r = (err == 0) ? 0 : -1;
        } else {
            r = -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return r;
}

static int udp_send(const char *host, const char *port, const char *msg)
{
    struct addrinfo hints, *res = NULL;
    int fd, ok = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0) {
        set_timeouts(fd);
        if (sendto(fd, msg, strlen(msg), 0, res->ai_addr, res->ai_addrlen) >= 0)
            ok = 0;
        close(fd);
    }
    freeaddrinfo(res);
    return ok;
}

static int tcp_probe(const char *host, const char *port)
{
    struct addrinfo hints, *res = NULL, *ai;
    int ok = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai && ok < 0; ai = ai->ai_next) {
        int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        set_timeouts(fd);
        if (connect_timeout(fd, ai->ai_addr, ai->ai_addrlen, NET_TIMEOUT_SEC) == 0)
            ok = 0;
        close(fd);
    }
    freeaddrinfo(res);
    return ok;
}

static int http_get(const char *host)
{
    struct addrinfo hints, *res = NULL, *ai;
    int ok = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;

    for (ai = res; ai && ok < 0; ai = ai->ai_next) {
        int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        char req[512], buf[256];
        int n;
        ssize_t r;

        if (fd < 0)
            continue;
        set_timeouts(fd);
        if (connect_timeout(fd, ai->ai_addr, ai->ai_addrlen, NET_TIMEOUT_SEC) == 0) {
            n = snprintf(req, sizeof req,
                         "GET / HTTP/1.0\r\nHost: %s\r\n"
                         "User-Agent: iot-telemetry/1.0\r\n"
                         "Connection: close\r\n\r\n", host);
            if (send(fd, req, (size_t)n, 0) == n) {
                r = recv(fd, buf, sizeof buf - 1, 0);
                if (r > 0)
                    ok = 0;
            }
        }
        close(fd);
    }
    freeaddrinfo(res);
    return ok;
}

static void record(int rc)
{
    if (rc == 0)
        net_ok++;
    else
        net_fail++;
}

static void net_round(unsigned long iter)
{
    char msg[128];

    snprintf(msg, sizeof msg, "telemetry iter=%lu", iter);

    /* internal endpoints */
    record(udp_send("172.50.0.1", "9000", msg));
    record(tcp_probe("172.50.0.2", "8080"));
    record(http_get("192.168.1.1"));

    /* external endpoints: DNS resolution followed by HTTP GET */
    record(http_get("www.google.com"));
    record(http_get("www.bing.com"));
    record(http_get("example.com"));
}

/* ---------- housekeeping ---------- */

static void housekeeping(unsigned long iter)
{
    char old[256];

    if (iter % 7 == 0) {
        snprintf(old, sizeof old, "%s.%d", LOG_FILE, LOG_KEEP);
        unlink(old);
    }
    if (iter % 21 == 0)
        unlink(READINGS_FILE);
}

static void sleep_secs(long secs)
{
    struct timespec ts;
    if (secs <= 0)
        return;
    ts.tv_sec = secs;
    ts.tv_nsec = 0;
    nanosleep(&ts, NULL);
}

/* ---------- main ---------- */

int main(void)
{
    time_t start = time(NULL);
    double window[WINDOW_SIZE];
    size_t wn = 0, wpos = 0;
    unsigned long iter;

    signal(SIGPIPE, SIG_IGN);
    mkdir(LOG_DIR, 0755);
    last_rotation = start;
    iter = state_load();
    rng_state ^= (uint64_t)start;

    log_line("telemetry service started, resuming at iter=%lu", iter);

    for (;;) {
        time_t now = time(NULL);
        double elapsed = difftime(now, start);
        double reading, mean, sd, mn, mx;
        uint32_t crc = 0;

        if (elapsed >= RUN_SECONDS)
            break;

        iter++;

        /* simulated sensor sample and sliding-window statistics */
        reading = 18.0 + 12.0 * rng_unit();
        window[wpos] = reading;
        wpos = (wpos + 1) % WINDOW_SIZE;
        if (wn < WINDOW_SIZE)
            wn++;
        readings_append(reading);

        stats_compute(window, wn, &mean, &sd, &mn, &mx);
        file_checksum(READINGS_FILE, &crc);

        log_line("iter=%lu temp=%.2f mean=%.2f sd=%.2f min=%.2f max=%.2f crc=%08lx",
                 iter, reading, mean, sd, mn, mx, (unsigned long)crc);

        state_save(iter);
        rotate_logs();
        housekeeping(iter);
        net_round(iter);

        /* sleep between iterations without overshooting the run budget */
        elapsed = difftime(time(NULL), start);
        {
            long remaining = (long)(RUN_SECONDS - elapsed);
            long nap = remaining < ITER_SLEEP_SEC ? remaining : ITER_SLEEP_SEC;
            sleep_secs(nap);
        }
    }

    state_save(iter);
    log_line("telemetry service finished: iter=%lu net_ok=%lu net_fail=%lu",
             iter, net_ok, net_fail);
    return 0;
}
