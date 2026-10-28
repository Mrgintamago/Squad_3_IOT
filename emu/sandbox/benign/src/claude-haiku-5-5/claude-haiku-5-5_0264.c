#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS      120
#define VARIATION_SEED   0x9023d6d3f975ULL
#define NET_TIMEOUT_SEC  1
#define HTTP_MAX_BYTES   4096
#define ROTATE_LIMIT     4096
#define CHILD_COUNT      4
#define CPU_ROUNDS       200
#define COAP_PORT        5683
#define HTTP_PORT        80

#define LOG_PATH   "/tmp/cgw_gateway.log"
#define READ_PATH  "/tmp/cgw_readings.dat"
#define STATE_PATH "/tmp/cgw_state.cfg"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
#define INTERNAL_COUNT 3

static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define EXTERNAL_COUNT 3

/* ---------- small deterministic PRNG (xorshift64*) ---------- */

static uint64_t rng_state;

static void rng_init(uint64_t seed)
{
    rng_state = seed ? seed : 1;
}

static uint64_t rng_next(void)
{
    rng_state ^= rng_state >> 12;
    rng_state ^= rng_state << 25;
    rng_state ^= rng_state >> 27;
    return rng_state * 2685821657736338717ULL;
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 11) * (1.0 / 9007199254740992.0);
}

/* ---------- helpers ---------- */

static void sleep_ms(long ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static uint16_t crc16(const unsigned char *data, size_t n, uint16_t crc)
{
    size_t i;
    int bit;

    for (i = 0; i < n; i++) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (bit = 0; bit < 8; bit++) {
            if (crc & 0x8000)
                crc = (uint16_t)((crc << 1) ^ 0x1021);
            else
                crc = (uint16_t)(crc << 1);
        }
    }
    return crc;
}

typedef struct {
    double mean;
    double min;
    double max;
    double var;
} stats_t;

static stats_t compute_stats(const double *v, int n)
{
    stats_t s;
    double sum = 0.0, sq = 0.0;
    int i;

    s.min = v[0];
    s.max = v[0];
    for (i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < s.min) s.min = v[i];
        if (v[i] > s.max) s.max = v[i];
    }
    s.mean = sum / n;
    for (i = 0; i < n; i++) {
        double d = v[i] - s.mean;
        sq += d * d;
    }
    s.var = sq / n;
    return s;
}

/* ---------- simulated child-device polling ---------- */

static void poll_children(double *vals)
{
    int i;
    for (i = 0; i < CHILD_COUNT; i++)
        vals[i] = 20.0 + 10.0 * rng_unit() + 0.05 * i;
}

/* ---------- network helpers (short timeouts, failures are silent) ---------- */

static int connect_timeout(const struct sockaddr *sa, socklen_t len, int socktype)
{
    int fd, flags, ok = 0;

    fd = socket(sa->sa_family, socktype, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
        close(fd);
        return -1;
    }
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, sa, len) == 0) {
        ok = 1;
    } else if (errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = NET_TIMEOUT_SEC;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0) {
            int err = 0;
            socklen_t el = sizeof err;
            if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && err == 0)
                ok = 1;
        }
    }

    fcntl(fd, F_SETFL, flags);   /* restore blocking mode */

    if (!ok) {
        close(fd);
        return -1;
    }
    return fd;
}

static int tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = connect_timeout((const struct sockaddr *)&sa, sizeof sa, SOCK_STREAM);
    if (fd < 0)
        return -1;
    close(fd);
    return 0;
}

static void udp_telemetry(const char *ip, int port, const char *payload, size_t len)
{
    struct sockaddr_in sa;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    sendto(fd, payload, len, 0, (const struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static int dns_lookup(const char *host, char *out, size_t cap)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, NULL, &hints, &res) != 0 || res == NULL)
        return -1;

    sin = (struct sockaddr_in *)res->ai_addr;
    if (inet_ntop(AF_INET, &sin->sin_addr, out, cap) == NULL) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

static int http_get(const char *host, const char *path)
{
    struct addrinfo hints, *res = NULL, *ai;
    struct timeval tv;
    char req[256];
    char buf[512];
    int fd = -1, n, total = 0;
    ssize_t sent, r;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return -1;

    for (ai = res; ai != NULL && fd < 0; ai = ai->ai_next)
        fd = connect_timeout(ai->ai_addr, ai->ai_addrlen, SOCK_STREAM);
    freeaddrinfo(res);

    if (fd < 0)
        return -1;

    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: cgw-poller/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    sent = send(fd, req, (size_t)n, 0);
    if (sent > 0) {
        while (total < HTTP_MAX_BYTES &&
               (r = recv(fd, buf, sizeof buf, 0)) > 0)
            total += (int)r;
    }

    close(fd);
    return sent > 0 ? total : -1;
}

/* ---------- file helpers (all paths are fixed under /tmp) ---------- */

static int append_line(const char *path, const char *line)
{
    FILE *f = fopen(path, "a");
    if (f == NULL)
        return -1;
    fputs(line, f);
    fclose(f);
    return 0;
}

static void rotate_if_needed(const char *path)
{
    struct stat st;
    char bak[128];

    if (stat(path, &st) != 0 || st.st_size <= ROTATE_LIMIT)
        return;

    snprintf(bak, sizeof bak, "%s.1", path);
    unlink(bak);
    rename(path, bak);
}

static int read_last_line(const char *path, char *buf, size_t cap)
{
    FILE *f = fopen(path, "r");
    int count = 0;

    buf[0] = '\0';
    if (f == NULL)
        return 0;
    while (fgets(buf, (int)cap, f) != NULL)
        count++;
    fclose(f);
    return count;
}

static unsigned long load_iter(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned long it = 0;

    if (f != NULL) {
        if (fscanf(f, "iter=%lu", &it) != 1)
            it = 0;
        fclose(f);
    }
    return it;
}

static void save_state(unsigned long iter, int log_lines)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (f == NULL)
        return;
    fprintf(f, "iter=%lu\nseed=%llx\nlog_lines=%d\n",
            iter, (unsigned long long)VARIATION_SEED, log_lines);
    fclose(f);
}

/* ---------- main ---------- */

int main(void)
{
    time_t start = time(NULL);
    unsigned long iter = load_iter();
    unsigned int seq = 0;
    double vals[CHILD_COUNT];
    char body[256], line[512], reading[64], payload[128];
    char resolved[64], last[512];
    int log_lines = 0;

    rng_init(VARIATION_SEED ^ (uint64_t)iter);

    for (;;) {
        time_t now = time(NULL);
        long elapsed = (long)(now - start);
        stats_t st;
        uint16_t crc = 0xFFFF;
        int i, n, blen;
        const char *ext;

        if (elapsed >= RUN_SECONDS)
            break;

        iter++;
        seq++;

        /* poll child devices and compute statistics */
        poll_children(vals);
        st = compute_stats(vals, CHILD_COUNT);

        blen = snprintf(body, sizeof body,
                        "mean=%.3f min=%.3f max=%.3f var=%.4f",
                        st.mean, st.min, st.max, st.var);

        /* CPU work: repeated checksum over the summary */
        for (i = 0; i < CPU_ROUNDS; i++)
            crc = crc16((const unsigned char *)body, (size_t)blen, crc);

        n = snprintf(line, sizeof line,
                     "iter=%lu seq=%u t=%ld %s crc=%04x\n",
                     iter, seq, (long)now, body, (unsigned)crc);
        append_line(LOG_PATH, line);
        log_lines++;

        for (i = 0; i < CHILD_COUNT; i++) {
            snprintf(reading, sizeof reading, "dev=%d val=%.2f\n", i, vals[i]);
            append_line(READ_PATH, reading);
        }

        /* rotate and occasionally prune backups inside /tmp */
        rotate_if_needed(LOG_PATH);
        rotate_if_needed(READ_PATH);
        if (iter % 10 == 0) {
            unlink(LOG_PATH ".1");
            unlink(READ_PATH ".1");
        }

        /* CoAP-style UDP telemetry to internal gateways */
        n = snprintf(payload, sizeof payload,
                     "TM seq=%u crc=%04x mean=%.2f", seq, (unsigned)crc, st.mean);
        for (i = 0; i < INTERNAL_COUNT; i++)
            udp_telemetry(internal_hosts[i], COAP_PORT, payload, (size_t)n);

        /* TCP connection attempts and a simple HTTP status request */
        for (i = 0; i < INTERNAL_COUNT; i++)
            tcp_probe(internal_hosts[i], HTTP_PORT);
        for (i = 0; i < INTERNAL_COUNT; i++) {
            if (http_get(internal_hosts[i], "/status") > 0) {
                snprintf(line, sizeof line, "status ok host=%s\n", internal_hosts[i]);
                append_line(LOG_PATH, line);
                log_lines++;
            }
        }

        /* DNS lookup, then HTTP GET, for one external host per cycle */
        ext = external_hosts[iter % EXTERNAL_COUNT];
        if (dns_lookup(ext, resolved, sizeof resolved) == 0) {
            snprintf(line, sizeof line, "resolve host=%s addr=%s\n", ext, resolved);
            append_line(LOG_PATH, line);
            log_lines++;
            if (http_get(ext, "/") > 0) {
                snprintf(line, sizeof line, "fetch ok host=%s\n", ext);
                append_line(LOG_PATH, line);
                log_lines++;
            }
        }

        /* read back the log to verify the write */
        read_last_line(LOG_PATH, last, sizeof last);

        save_state(iter, log_lines);

        /* sleep 2-5 seconds, clamped to the remaining run time */
        {
            long remain = RUN_SECONDS - (long)(time(NULL) - start);
            long pause;
            if (remain <= 0)
                break;
            pause = 2 + (long)(rng_next() % 4);
            if (pause > remain)
                pause = remain;
            sleep_ms(pause * 1000L);
        }
    }

    save_state(iter, log_lines);
    return 0;
}
