#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>
#include <errno.h>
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

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    5
#define CONNECT_TIMEOUT   2
#define IO_TIMEOUT        2
#define TELEMETRY_PORT    "8125"
#define PROBE_PORT        "8080"
#define HTTP_PORT         "80"
#define LOG_PATH          "/tmp/sensor_node.log"
#define LOG_BACKUP        "/tmp/sensor_node.log.1"
#define STATE_PATH        "/tmp/sensor_node.state"
#define LOG_ROTATE_BYTES  4096
#define WINDOW_SIZE       64
#define SEED              0x48e567282507ULL

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

typedef struct { uint64_t state; } rng_t;

static uint32_t rng_next(rng_t *r)
{
    r->state = r->state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(r->state >> 33);
}

static uint32_t fnv1a(const void *data, size_t n)
{
    const unsigned char *p = (const unsigned char *)data;
    uint32_t h = 2166136261u;
    size_t i;
    for (i = 0; i < n; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

/* ---------- sensor simulation, parsing, statistics ---------- */

static int make_reading_line(rng_t *r, unsigned seq, char *out, size_t cap)
{
    int t10 = 180 + (int)(rng_next(r) % 180);   /* 18.0 .. 35.9 C */
    int h = 30 + (int)(rng_next(r) % 60);       /* 30 .. 89 % RH  */
    return snprintf(out, cap, "seq=%u t=%d.%d h=%d\n", seq, t10 / 10, t10 % 10, h);
}

static int parse_reading(const char *line, unsigned *seq, double *t, int *h)
{
    return sscanf(line, "seq=%u t=%lf h=%d", seq, t, h) == 3 ? 0 : -1;
}

static void window_stats(const double *w, size_t n, double *mean, double *var)
{
    double sum = 0.0, sq = 0.0;
    size_t i;
    if (n == 0) {
        *mean = 0.0;
        *var = 0.0;
        return;
    }
    for (i = 0; i < n; i++)
        sum += w[i];
    *mean = sum / (double)n;
    for (i = 0; i < n; i++)
        sq += (w[i] - *mean) * (w[i] - *mean);
    *var = sq / (double)n;
}

/* ---------- networking (all operations bounded by timeouts) ---------- */

static int set_nonblock(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static int connect_timeout(const char *host, const char *port, int timeout_s)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0 || !res)
        return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        int s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        int rc;
        if (s < 0)
            continue;
        if (set_nonblock(s) < 0) {
            close(s);
            continue;
        }
        rc = connect(s, ai->ai_addr, ai->ai_addrlen);
        if (rc == 0) {
            fd = s;
            break;
        }
        if (rc < 0 && errno == EINPROGRESS) {
            fd_set wfds;
            struct timeval tv;
            int err = 0;
            socklen_t elen = sizeof err;

            FD_ZERO(&wfds);
            FD_SET(s, &wfds);
            tv.tv_sec = timeout_s;
            tv.tv_usec = 0;
            if (select(s + 1, NULL, &wfds, NULL, &tv) > 0 &&
                getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &elen) == 0 && err == 0) {
                fd = s;
                break;
            }
        }
        close(s);
    }
    freeaddrinfo(res);

    if (fd >= 0) {
        int flags = fcntl(fd, F_GETFL, 0);
        struct timeval tv;
        tv.tv_sec = timeout_s;
        tv.tv_usec = 0;
        fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    }
    return fd;
}

static int tcp_probe(const char *ip, const char *port)
{
    int fd = connect_timeout(ip, port, CONNECT_TIMEOUT);
    if (fd < 0)
        return -1;
    close(fd);
    return 0;
}

static void udp_send(const char *ip, unsigned short port, const char *buf, size_t len)
{
    struct sockaddr_in dst;
    struct timeval tv;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    tv.tv_sec = IO_TIMEOUT;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    memset(&dst, 0, sizeof dst);
    dst.sin_family = AF_INET;
    dst.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &dst.sin_addr) == 1)
        sendto(fd, buf, len, 0, (struct sockaddr *)&dst, sizeof dst);
    close(fd);
}

static int resolve_ipv4(const char *name, char *ip, size_t cap)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(name, NULL, &hints, &res) != 0 || !res)
        return -1;
    sin = (struct sockaddr_in *)res->ai_addr;
    if (!inet_ntop(AF_INET, &sin->sin_addr, ip, cap)) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

/* Sends a minimal GET and reads up to cap-1 bytes of response. Returns bytes read or -1. */
static int http_get(const char *ip, const char *host_hdr, char *resp, size_t cap)
{
    char req[256];
    int n = snprintf(req, sizeof req,
                     "GET / HTTP/1.1\r\nHost: %s\r\nUser-Agent: sensor-node/1.0\r\n"
                     "Connection: close\r\n\r\n", host_hdr);
    size_t total = 0;
    ssize_t r;
    int fd = connect_timeout(ip, HTTP_PORT, CONNECT_TIMEOUT);

    if (fd < 0)
        return -1;
    if (n < 0 || send(fd, req, (size_t)n, 0) < 0) {
        close(fd);
        return -1;
    }
    while (total + 1 < cap &&
           (r = recv(fd, resp + total, cap - total - 1, 0)) > 0)
        total += (size_t)r;
    resp[total] = '\0';
    close(fd);
    return (int)total;
}

/* ---------- files under /tmp ---------- */

static void append_file(const char *path, const char *data)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    fputs(data, f);
    fclose(f);
}

static void rotate_if_needed(unsigned *rotations)
{
    struct stat st;
    if (stat(LOG_PATH, &st) != 0 || st.st_size < LOG_ROTATE_BYTES)
        return;
    if (rename(LOG_PATH, LOG_BACKUP) == 0)
        (*rotations)++;
    if (*rotations % 3 == 0)
        remove(LOG_BACKUP);
}

static uint32_t verify_log(void)
{
    static char buf[8192];
    size_t n;
    FILE *f = fopen(LOG_PATH, "r");
    if (!f)
        return 0;
    n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    return fnv1a(buf, n);
}

static void load_state(unsigned *iter, uint32_t *crc)
{
    unsigned it, c;
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return;
    if (fscanf(f, "iter=%u crc=%x", &it, &c) == 2) {
        *iter = it;
        *crc = (uint32_t)c;
    }
    fclose(f);
}

static void save_state(unsigned iter, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iter=%u crc=%08x\n", iter, (unsigned)crc);
    fclose(f);
}

/* ---------- main loop ---------- */

int main(void)
{
    rng_t rng;
    unsigned iteration = 0, rotations = 0, seq = 0;
    uint32_t last_crc = 0;
    double window[WINDOW_SIZE];
    size_t wcount = 0, whead = 0, i, k;
    time_t start;

    rng.state = SEED;
    load_state(&iteration, &last_crc);
    start = time(NULL);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        char line[128], batch[1024], summary[192], pkt[160], resp[256], ip[INET_ADDRSTRLEN];
        size_t blen = 0;
        uint32_t bcrc, vcrc, rcrc;
        double mean, var;

        /* Simulate sensor readings, parse them back and checksum the batch. */
        for (k = 0; k < 8; k++) {
            unsigned s;
            double t;
            int h;
            int n = make_reading_line(&rng, seq++, line, sizeof line);
            if (n < 0 || blen + (size_t)n >= sizeof batch)
                break;
            memcpy(batch + blen, line, (size_t)n);
            blen += (size_t)n;
            if (parse_reading(line, &s, &t, &h) == 0) {
                window[whead] = t;
                whead = (whead + 1) % WINDOW_SIZE;
                if (wcount < WINDOW_SIZE)
                    wcount++;
            }
        }
        batch[blen] = '\0';
        bcrc = fnv1a(batch, blen);
        window_stats(window, wcount, &mean, &var);

        /* Persist results to /tmp, rotate when large, verify by reading back. */
        snprintf(summary, sizeof summary,
                 "iter=%u crc=%08x n=%zu mean=%.2f var=%.3f\n",
                 iteration, bcrc, wcount, mean, var);
        rotate_if_needed(&rotations);
        append_file(LOG_PATH, summary);
        append_file(LOG_PATH, batch);
        vcrc = verify_log();

        /* Telemetry to internal devices. */
        snprintf(pkt, sizeof pkt, "node=sensor-07 seq=%u crc=%08x\n", seq, bcrc);
        for (i = 0; i < N_INTERNAL; i++) {
            udp_send(internal_hosts[i], 8125, pkt, strlen(pkt));
            tcp_probe(internal_hosts[i], PROBE_PORT);
        }

        /* Simple HTTP request to the internal gateway. */
        if (http_get("192.168.1.1", "192.168.1.1", resp, sizeof resp) > 0)
            rcrc = fnv1a(resp, strlen(resp));
        else
            rcrc = 0;

        /* External hosts: DNS lookup, then HTTP GET on port 80. */
        for (i = 0; i < N_EXTERNAL; i++) {
            if (resolve_ipv4(external_hosts[i], ip, sizeof ip) == 0) {
                int n = http_get(ip, external_hosts[i], resp, sizeof resp);
                if (n > 0)
                    rcrc ^= fnv1a(resp, (size_t)n);
            }
        }

        iteration++;
        save_state(iteration, bcrc ^ vcrc ^ rcrc);
        last_crc = bcrc ^ vcrc ^ rcrc;

        /* Sleep between iterations without overrunning the 120 s budget. */
        {
            double remain = RUN_SECONDS - difftime(time(NULL), start);
            if (remain <= 0)
                break;
            sleep((unsigned)(remain < LOOP_SLEEP_SEC ? remain : LOOP_SLEEP_SEC));
        }
    }

    save_state(iteration, last_crc);
    return 0;
}
