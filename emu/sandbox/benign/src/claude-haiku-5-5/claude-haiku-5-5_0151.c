/* iotdev_telemetry.c - OpenWrt IoT device telemetry agent */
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

#define RUN_SECONDS      120
#define ITER_SLEEP_SEC   5
#define CONN_TIMEOUT_SEC 2
#define IO_TIMEOUT_SEC   2
#define WINDOW           16
#define LOG_PATH         "/tmp/iotdev_log.txt"
#define CSV_PATH         "/tmp/iotdev_readings.csv"
#define STATE_PATH       "/tmp/iotdev_state.dat"
#define LOG_MAX_BYTES    8192L
#define CSV_MAX_BYTES    16384L
#define N_ELEM(a)        (sizeof(a) / sizeof((a)[0]))

static const char *INTERNAL_UDP[] = { "172.50.0.1", "172.50.0.2" };
static const char *INTERNAL_TCP[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    unsigned long iterations;
    unsigned long last_csum;
} state_t;

typedef struct {
    double mean;
    double min;
    double max;
    double variance;
} stats_t;

static unsigned int rng_state;

/* ---------- file helpers (all paths are fixed under /tmp) ---------- */

static void rotate_if_big(const char *path, long limit) {
    struct stat st;
    char backup[256];

    if (stat(path, &st) != 0 || st.st_size < limit)
        return;
    snprintf(backup, sizeof backup, "%s.1", path);
    unlink(backup);
    rename(path, backup);
}

static void log_event(const char *fmt, ...) {
    va_list ap;
    FILE *fp;
    time_t now = time(NULL);
    struct tm *tm;
    char ts[32] = "unknown";

    rotate_if_big(LOG_PATH, LOG_MAX_BYTES);
    fp = fopen(LOG_PATH, "a");
    if (!fp)
        return;

    tm = gmtime(&now);
    if (tm)
        strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", tm);

    fprintf(fp, "[%s] ", ts);
    va_start(ap, fmt);
    vfprintf(fp, fmt, ap);
    va_end(ap);
    fputc('\n', fp);
    fclose(fp);
}

static void append_csv(unsigned long iter, double temp, const stats_t *s, unsigned long csum) {
    struct stat st;
    int fresh;
    FILE *fp;

    if (stat(CSV_PATH, &st) == 0 && st.st_size > CSV_MAX_BYTES)
        unlink(CSV_PATH);

    fresh = (stat(CSV_PATH, &st) != 0);
    fp = fopen(CSV_PATH, "a");
    if (!fp)
        return;
    if (fresh)
        fprintf(fp, "iter,temp_c,mean,min,max,variance,adler32\n");
    fprintf(fp, "%lu,%.2f,%.2f,%.2f,%.2f,%.4f,%lu\n",
            iter, temp, s->mean, s->min, s->max, s->variance, csum);
    fclose(fp);
}

static int count_lines(const char *path) {
    FILE *fp = fopen(path, "r");
    char buf[256];
    int n = 0;

    if (!fp)
        return -1;
    while (fgets(buf, sizeof buf, fp))
        n++;
    fclose(fp);
    return n;
}

static void load_state(state_t *s) {
    FILE *fp = fopen(STATE_PATH, "r");

    s->iterations = 0;
    s->last_csum = 0;
    if (!fp)
        return;
    if (fscanf(fp, "%lu %lu", &s->iterations, &s->last_csum) != 2) {
        s->iterations = 0;
        s->last_csum = 0;
    }
    fclose(fp);
}

static void save_state(const state_t *s) {
    FILE *fp = fopen(STATE_PATH, "w");

    if (!fp)
        return;
    fprintf(fp, "%lu %lu\n", s->iterations, s->last_csum);
    fclose(fp);
}

/* ---------- computation ---------- */

static uint32_t adler32(const unsigned char *data, size_t len) {
    uint32_t a = 1, b = 0;
    size_t i;

    for (i = 0; i < len; i++) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

static double read_sensor(int channel) {
    rng_state = rng_state * 1103515245u + 12345u;
    return 20.0 + channel * 2.5 + ((rng_state >> 16) % 1000) / 100.0;
}

static stats_t compute_stats(const double *v, int n) {
    stats_t s;
    double sum = 0.0, sq = 0.0;
    int i;

    s.min = s.max = v[0];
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
    s.variance = sq / n;
    return s;
}

/* ---------- network (all operations are time-bounded and quiet on failure) ---------- */

static int open_tcp(const char *host, const char *port) {
    struct addrinfo hints, *res = NULL;
    struct timeval tv;
    fd_set wfds;
    socklen_t elen = sizeof(int);
    int fd = -1, flags, err = 0, ok = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0 || res == NULL)
        return -1;

    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0)
        goto out;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, res->ai_addr, res->ai_addrlen) == 0) {
        ok = 0;
    } else if (errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = CONN_TIMEOUT_SEC;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0 &&
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) == 0 &&
            err == 0)
            ok = 0;
    }

    fcntl(fd, F_SETFL, flags);
    freeaddrinfo(res);
    if (ok == 0)
        return fd;
    close(fd);
    return -1;

out:
    freeaddrinfo(res);
    return -1;
}

static int resolve_host(const char *name, char *out, size_t outlen) {
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    rc = getaddrinfo(name, NULL, &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;
    if (inet_ntop(AF_INET, &((struct sockaddr_in *)res->ai_addr)->sin_addr,
                  out, outlen) == NULL) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

static void udp_send(const char *ip, unsigned short port, const char *payload) {
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static void tcp_probe(const char *ip, const char *port) {
    int fd = open_tcp(ip, port);

    if (fd >= 0) {
        log_event("tcp: %s:%s open", ip, port);
        close(fd);
    } else {
        log_event("tcp: %s:%s unreachable", ip, port);
    }
}

static int http_get(const char *ip, const char *host_hdr, const char *path) {
    char req[512], resp[256];
    int fd, n;
    char *eol;

    fd = open_tcp(ip, "80");
    if (fd < 0) {
        log_event("http: connect %s failed", ip);
        return -1;
    }

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iotdev-telemetry/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host_hdr);

    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    n = (int)recv(fd, resp, sizeof resp - 1, 0);
    close(fd);
    if (n <= 0) {
        log_event("http: no reply from %s", host_hdr);
        return -1;
    }

    resp[n] = '\0';
    eol = strpbrk(resp, "\r\n");
    if (eol)
        *eol = '\0';
    log_event("http: %s%s -> %s", host_hdr, path, resp);
    return 0;
}

/* ---------- main loop ---------- */

int main(void) {
    time_t start = time(NULL);
    state_t st;
    stats_t s;
    double window[WINDOW];
    int wcount = 0, wpos = 0;
    char payload[256];
    char ext_ip[INET_ADDRSTRLEN];
    unsigned char buf[128];
    size_t j;

    rng_state = (unsigned int)start ^ ((unsigned int)getpid() << 8);

    load_state(&st);
    log_event("agent start, previous iterations=%lu", st.iterations);

    for (;;) {
        long elapsed = (long)difftime(time(NULL), start);
        long remaining;
        double temp;
        uint32_t csum = 1;
        int n, k;

        if (elapsed >= RUN_SECONDS)
            break;

        st.iterations++;

        /* sample and aggregate */
        temp = read_sensor(1);
        window[wpos] = temp;
        wpos = (wpos + 1) % WINDOW;
        if (wcount < WINDOW)
            wcount++;
        s = compute_stats(window, wcount);

        /* simple checksum work over the record */
        n = snprintf((char *)buf, sizeof buf, "%lu,%.2f,%.2f\n",
                     st.iterations, temp, s.mean);
        for (k = 0; k < 200; k++)
            csum ^= adler32(buf, (size_t)n) + (uint32_t)k;
        st.last_csum = csum;

        append_csv(st.iterations, temp, &s, csum);

        /* telemetry to internal collectors */
        snprintf(payload, sizeof payload,
                 "{\"dev\":\"owrt-01\",\"seq\":%lu,\"t\":%.2f,\"csum\":%lu}",
                 st.iterations, temp, (unsigned long)csum);
        for (j = 0; j < N_ELEM(INTERNAL_UDP); j++)
            udp_send(INTERNAL_UDP[j], 9000, payload);

        for (j = 0; j < N_ELEM(INTERNAL_TCP); j++)
            tcp_probe(INTERNAL_TCP[j], "80");

        http_get("192.168.1.1", "192.168.1.1", "/status");

        /* external DNS lookup followed by HTTP GET */
        for (j = 0; j < N_ELEM(EXTERNAL_HOSTS); j++) {
            if (resolve_host(EXTERNAL_HOSTS[j], ext_ip, sizeof ext_ip) == 0) {
                log_event("dns: %s -> %s", EXTERNAL_HOSTS[j], ext_ip);
                http_get(ext_ip, EXTERNAL_HOSTS[j], "/");
            } else {
                log_event("dns: %s lookup failed", EXTERNAL_HOSTS[j]);
            }
        }

        /* read back what was written and persist state */
        log_event("iter %lu done, csv_lines=%d", st.iterations, count_lines(CSV_PATH));
        save_state(&st);

        elapsed = (long)difftime(time(NULL), start);
        remaining = RUN_SECONDS - elapsed;
        if (remaining <= 0)
            break;
        sleep((unsigned int)(remaining < ITER_SLEEP_SEC ? remaining : ITER_SLEEP_SEC));
    }

    save_state(&st);
    log_event("agent stop after %lu iterations", st.iterations);
    return 0;
}
