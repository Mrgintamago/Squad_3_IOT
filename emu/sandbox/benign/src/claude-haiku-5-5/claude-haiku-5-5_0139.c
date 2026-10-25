/* iot_sync_agent.c - periodic config sync, telemetry and local logging for an OpenWrt IoT node.
 * Build: gcc -std=c99 -Wall -Wextra -o iot_sync_agent iot_sync_agent.c
 */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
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

#define RUN_SECONDS         120
#define DEFAULT_INTERVAL    2
#define IO_TIMEOUT_SEC      2
#define CONNECT_TIMEOUT_SEC 2
#define ROTATE_BYTES        4096
#define READINGS_PER_CYCLE  32

#define CONF_PATH     "/tmp/iot_sync.conf"
#define LOG_PATH      "/tmp/iot_device.log"
#define READING_PATH  "/tmp/iot_readings.csv"
#define STATE_PATH    "/tmp/iot_state.dat"

#define RUN_SEED      0xf53142f2ee30ULL

struct endpoint {
    const char *ip;
    unsigned short port;
};

static const struct endpoint SYNC_SERVER = { "192.168.1.1", 8080 };

static const struct endpoint UDP_TARGETS[] = {
    { "172.50.0.1", 514 },
    { "172.50.0.2", 9999 }
};

static const struct endpoint INTERNAL_TCP[] = {
    { "172.50.0.1", 8080 },
    { "172.50.0.2", 8080 },
    { "192.168.1.1", 8080 }
};

static const char *EXTERNAL_HOSTS[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};

struct conf {
    unsigned long sync_count;
    long interval;
    long last_sync;
    char device_id[32];
};

struct state {
    unsigned long iter;
    unsigned long last_crc;
};

static double mono_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void rotate_if_big(const char *path)
{
    struct stat st;
    if (stat(path, &st) == 0 && st.st_size > ROTATE_BYTES) {
        char bak[256];
        snprintf(bak, sizeof bak, "%s.1", path);
        rename(path, bak); /* replaces the previous backup */
    }
}

static void log_event(const char *fmt, ...)
{
    rotate_if_big(LOG_PATH);

    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;

    time_t t = time(NULL);
    char ts[32];
    strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%S", localtime(&t));
    fprintf(f, "%s ", ts);

    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);

    fputc('\n', f);
    fclose(f);
}

/* ---------- configuration file ---------- */

static void conf_load(struct conf *c)
{
    c->sync_count = 0;
    c->interval = DEFAULT_INTERVAL;
    c->last_sync = 0;
    strcpy(c->device_id, "owrt-node-01");

    FILE *f = fopen(CONF_PATH, "r");
    if (!f)
        return;

    char line[128];
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "sync_count=%lu", &c->sync_count) == 1)
            continue;
        if (sscanf(line, "interval=%ld", &c->interval) == 1)
            continue;
        if (sscanf(line, "last_sync=%ld", &c->last_sync) == 1)
            continue;
        if (strncmp(line, "device_id=", 10) == 0) {
            size_t n = strcspn(line + 10, "\r\n");
            if (n >= sizeof c->device_id)
                n = sizeof c->device_id - 1;
            memcpy(c->device_id, line + 10, n);
            c->device_id[n] = '\0';
        }
    }
    fclose(f);

    if (c->interval < 1 || c->interval > 60)
        c->interval = DEFAULT_INTERVAL;
}

static int conf_save(const struct conf *c)
{
    const char *tmp = CONF_PATH ".tmp";
    FILE *f = fopen(tmp, "w");
    if (!f)
        return -1;

    fprintf(f, "device_id=%s\n", c->device_id);
    fprintf(f, "sync_count=%lu\n", c->sync_count);
    fprintf(f, "interval=%ld\n", c->interval);
    fprintf(f, "last_sync=%ld\n", c->last_sync);
    if (fclose(f) != 0)
        return -1;

    return rename(tmp, CONF_PATH) == 0 ? 0 : -1;
}

/* ---------- state file ---------- */

static void state_load(struct state *s)
{
    s->iter = 0;
    s->last_crc = 0;

    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return;
    if (fscanf(f, "%lu %lx", &s->iter, &s->last_crc) != 2) {
        s->iter = 0;
        s->last_crc = 0;
    }
    fclose(f);
}

static int state_save(const struct state *s)
{
    const char *tmp = STATE_PATH ".tmp";
    FILE *f = fopen(tmp, "w");
    if (!f)
        return -1;

    fprintf(f, "%lu %08lx\n", s->iter, s->last_crc);
    if (fclose(f) != 0)
        return -1;

    return rename(tmp, STATE_PATH) == 0 ? 0 : -1;
}

/* ---------- networking helpers ---------- */

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int sec)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    int rc = connect(fd, sa, len);
    if (rc < 0) {
        if (errno != EINPROGRESS)
            return -1;

        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { sec, 0 };

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0)
            return -1;

        int err = 0;
        socklen_t el = sizeof err;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) < 0 || err != 0)
            return -1;
    }

    /* restore blocking mode; I/O is bounded by SO_RCVTIMEO/SO_SNDTIMEO */
    return fcntl(fd, F_SETFL, flags) < 0 ? -1 : 0;
}

static void set_io_timeouts(int fd)
{
    struct timeval tv = { IO_TIMEOUT_SEC, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int open_tcp(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    if (connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT_SEC) < 0) {
        close(fd);
        return -1;
    }
    set_io_timeouts(fd);
    return fd;
}

/* Returns bytes received (may be 0), or -1 on failure. */
static int tcp_roundtrip(const char *ip, unsigned short port,
                         const char *req, size_t reqlen,
                         char *resp, size_t cap)
{
    int fd = open_tcp(ip, port);
    if (fd < 0)
        return -1;

    if (reqlen > 0) {
        if (send(fd, req, reqlen, MSG_NOSIGNAL) < 0) {
            close(fd);
            return -1;
        }
    }

    int got = 0;
    if (resp && cap > 0) {
        ssize_t r = recv(fd, resp, cap, 0);
        got = (r < 0) ? -1 : (int)r;
    }

    close(fd);
    return got;
}

static int udp_send(const char *ip, unsigned short port, const char *data, size_t len)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;

    struct timeval tv = { IO_TIMEOUT_SEC, 0 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    ssize_t r = sendto(fd, data, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return r < 0 ? -1 : 0;
}

static void http_probe(const char *ip, unsigned short port, const char *host,
                       const char *path, const char *label)
{
    char req[256];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-sync/1.0\r\nConnection: close\r\n\r\n",
                     path, host);
    char resp[128];
    int r = tcp_roundtrip(ip, port, req, (size_t)n, resp, sizeof resp - 1);
    if (r <= 0) {
        log_event("http %s: no response", label);
        return;
    }

    resp[r] = '\0';
    char *eol = strpbrk(resp, "\r\n");
    if (eol)
        *eol = '\0';
    log_event("http %s: %s", label, resp);
}

static void dns_fetch(const char *host)
{
    struct addrinfo hints;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    struct addrinfo *res = NULL;
    int gai = getaddrinfo(host, "80", &hints, &res);
    if (gai != 0 || !res) {
        log_event("dns: %s unresolved", host);
        return;
    }

    char addr[INET_ADDRSTRLEN];
    struct sockaddr_in *sin = (struct sockaddr_in *)res->ai_addr;
    inet_ntop(AF_INET, &sin->sin_addr, addr, sizeof addr);
    log_event("dns: %s -> %s", host, addr);

    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0) {
        if (connect_timeout(fd, res->ai_addr, res->ai_addrlen, CONNECT_TIMEOUT_SEC) == 0) {
            set_io_timeouts(fd);

            char req[256];
            int n = snprintf(req, sizeof req,
                             "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-sync/1.0\r\nConnection: close\r\n\r\n",
                             host);
            char buf[256];
            if (send(fd, req, (size_t)n, MSG_NOSIGNAL) >= 0) {
                ssize_t g = recv(fd, buf, sizeof buf - 1, 0);
                if (g > 0)
                    log_event("http %s: %ld bytes", host, (long)g);
                else
                    log_event("http %s: no response", host);
            }
        } else {
            log_event("http %s: connect failed", host);
        }
        close(fd);
    }

    freeaddrinfo(res);
}

/* ---------- CPU work and readings ---------- */

static uint64_t lcg_next(uint64_t *s)
{
    *s = *s * 6364136223846793005ULL + 1442695040888963407ULL;
    return *s >> 33;
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = (c & 1u) ? (c >> 1) ^ 0xEDB88320u : (c >> 1);
    }
    return ~c;
}

static void cpu_cycle(uint64_t *rng, double *mean_out, double *var_out, uint32_t *crc_out)
{
    double vals[READINGS_PER_CYCLE];
    double sum = 0.0, sq = 0.0;

    for (int i = 0; i < READINGS_PER_CYCLE; i++) {
        vals[i] = 20.0 + (double)(lcg_next(rng) % 1000) / 100.0;
        sum += vals[i];
    }

    double mean = sum / READINGS_PER_CYCLE;
    for (int i = 0; i < READINGS_PER_CYCLE; i++) {
        double d = vals[i] - mean;
        sq += d * d;
    }

    *mean_out = mean;
    *var_out = sq / READINGS_PER_CYCLE;
    *crc_out = crc32_buf((const unsigned char *)vals, sizeof vals);
}

static void write_readings(unsigned long iter, double mean, double var, uint32_t crc)
{
    struct stat st;
    if (stat(READING_PATH, &st) == 0 && st.st_size > ROTATE_BYTES)
        unlink(READING_PATH); /* drop oversized readings file */

    FILE *f = fopen(READING_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%lu,%.3f,%.3f,%08lx\n", iter, mean, var, (unsigned long)crc);
    fclose(f);

    /* read back the file and verify the last record */
    f = fopen(READING_PATH, "r");
    if (!f)
        return;

    char line[128], last[128] = "";
    unsigned long lines = 0;
    while (fgets(line, sizeof line, f)) {
        lines++;
        strcpy(last, line);
    }
    fclose(f);

    size_t ll = strcspn(last, "\r\n");
    last[ll] = '\0';
    log_event("readings: lines=%lu last=[%s]", lines, last);
}

/* ---------- per-cycle actions ---------- */

static void sync_with_server(struct conf *c)
{
    char req[128], resp[256];
    int n = snprintf(req, sizeof req, "HELLO device=%s sync=%lu\n",
                     c->device_id, c->sync_count + 1);

    int r = tcp_roundtrip(SYNC_SERVER.ip, SYNC_SERVER.port, req, (size_t)n,
                          resp, sizeof resp - 1);
    if (r <= 0) {
        log_event("sync: server unreachable");
        return;
    }

    resp[r] = '\0';
    const char *iv = strstr(resp, "INTERVAL=");
    if (iv) {
        long v = 0;
        if (sscanf(iv, "INTERVAL=%ld", &v) == 1 && v >= 1 && v <= 60)
            c->interval = v;
    }

    c->sync_count++;
    c->last_sync = (long)time(NULL);
    log_event("sync: ok count=%lu interval=%ld", c->sync_count, c->interval);
}

static void send_telemetry(const struct conf *c, const struct state *st,
                           double mean, uint32_t crc)
{
    char msg[128];
    int n = snprintf(msg, sizeof msg, "TELEM dev=%s seq=%lu mean=%.3f crc=%08lx\n",
                     c->device_id, st->iter, mean, (unsigned long)crc);

    for (size_t i = 0; i < sizeof UDP_TARGETS / sizeof UDP_TARGETS[0]; i++)
        udp_send(UDP_TARGETS[i].ip, UDP_TARGETS[i].port, msg, (size_t)n);
}

static void probe_internal_tcp(void)
{
    char resp[64];
    for (size_t i = 0; i < sizeof INTERNAL_TCP / sizeof INTERNAL_TCP[0]; i++) {
        int r = tcp_roundtrip(INTERNAL_TCP[i].ip, INTERNAL_TCP[i].port,
                              "PING\n", 5, resp, sizeof resp);
        log_event("tcp %s:%u: %s", INTERNAL_TCP[i].ip, INTERNAL_TCP[i].port,
                  r >= 0 ? "connected" : "unreachable");
    }
}

static void fetch_external(void)
{
    for (size_t i = 0; i < sizeof EXTERNAL_HOSTS / sizeof EXTERNAL_HOSTS[0]; i++)
        dns_fetch(EXTERNAL_HOSTS[i]);
}

/* ---------- main ---------- */

int main(void)
{
    struct conf cfg;
    struct state st;

    conf_load(&cfg);
    conf_save(&cfg);
    state_load(&st);

    uint64_t rng = RUN_SEED ^ (uint64_t)st.iter;
    double start = mono_now();

    log_event("agent start device=%s iter=%lu", cfg.device_id, st.iter);

    for (;;) {
        double elapsed = mono_now() - start;
        if (elapsed >= RUN_SECONDS)
            break;

        st.iter++;

        double mean = 0.0, var = 0.0;
        uint32_t crc = 0;
        cpu_cycle(&rng, &mean, &var, &crc);
        st.last_crc = crc;

        write_readings(st.iter, mean, var, crc);
        sync_with_server(&cfg);
        send_telemetry(&cfg, &st, mean, crc);
        probe_internal_tcp();
        http_probe("172.50.0.2", 80, "172.50.0.2", "/status", "internal-172.50.0.2");
        http_probe("192.168.1.1", 80, "192.168.1.1", "/", "gateway");
        fetch_external();

        conf_save(&cfg);
        state_save(&st);

        double remaining = RUN_SECONDS - (mono_now() - start);
        if (remaining <= 0.0)
            break;

        double d = (double)cfg.interval;
        if (remaining < d)
            d = remaining;

        struct timespec ts;
        ts.tv_sec = (time_t)d;
        ts.tv_nsec = (long)((d - (double)ts.tv_sec) * 1e9);
        nanosleep(&ts, NULL);
    }

    log_event("agent stop device=%s iter=%lu", cfg.device_id, st.iter);
    return 0;
}
