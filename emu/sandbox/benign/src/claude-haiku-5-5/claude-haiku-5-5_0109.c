/*
 * telemetry_sync.c - IoT telemetry and configuration sync task for OpenWrt.
 *
 * Periodically:
 *   - synchronizes a local key=value configuration file with a server,
 *   - sends UDP telemetry and probes TCP/HTTP on internal devices,
 *   - resolves and fetches external hosts,
 *   - computes simple statistics and checksums,
 *   - records readings and state under /tmp.
 * Runs for about RUN_SECONDS, then exits with status 0.
 */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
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
#define NET_TIMEOUT_SEC     2
#define UDP_TELEMETRY_PORT  9999
#define HTTP_PORT           80
#define MAX_LINE            256
#define HTTP_BUF            1024
#define LOG_ROTATE_BYTES    4096
#define CSV_ROTATE_BYTES    8192
#define SAMPLE_COUNT        256

#define CONFIG_PATH "/tmp/telemetry_device.conf"
#define LOG_PATH    "/tmp/telemetry_device.log"
#define CSV_PATH    "/tmp/telemetry_device.csv"
#define STATE_PATH  "/tmp/telemetry_device.state"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

typedef struct {
    int interval;
    unsigned long counter;
    char name[64];
} device_cfg;

/* ---------- utilities ---------- */

static long file_size(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0)
        return 0;
    return (long)st.st_size;
}

static void log_msg(const char *msg) {
    FILE *f;
    time_t now;
    char ts[32];

    if (file_size(LOG_PATH) > LOG_ROTATE_BYTES) {
        remove(LOG_PATH ".1");
        rename(LOG_PATH, LOG_PATH ".1");
    }
    f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    now = time(NULL);
    strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", gmtime(&now));
    fprintf(f, "[%s] %s\n", ts, msg);
    fclose(f);
}

static unsigned long crc32_buf(const unsigned char *data, size_t len) {
    unsigned long crc = 0xFFFFFFFFUL;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1UL) ? (crc >> 1) ^ 0xEDB88320UL : (crc >> 1);
    }
    return crc ^ 0xFFFFFFFFUL;
}

static unsigned long load_state(void) {
    unsigned long it = 0;
    FILE *f = fopen(STATE_PATH, "r");

    if (f) {
        if (fscanf(f, "%lu", &it) != 1)
            it = 0;
        fclose(f);
    }
    return it;
}

static void save_state(unsigned long it) {
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "%lu\n", it);
    fclose(f);
}

/* ---------- configuration ---------- */

static void cfg_load(device_cfg *c) {
    char line[MAX_LINE];
    FILE *f;

    c->interval = 5;
    c->counter = 0;
    snprintf(c->name, sizeof(c->name), "%s", "iot-node-01");

    f = fopen(CONFIG_PATH, "r");
    if (!f)
        return;
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (strncmp(line, "interval=", 9) == 0)
            c->interval = atoi(line + 9);
        else if (strncmp(line, "counter=", 8) == 0)
            c->counter = strtoul(line + 8, NULL, 10);
        else if (strncmp(line, "name=", 5) == 0)
            snprintf(c->name, sizeof(c->name), "%s", line + 5);
    }
    fclose(f);

    if (c->interval < 1 || c->interval > 60)
        c->interval = 5;
}

static void cfg_save(const device_cfg *c) {
    char tmp[sizeof(CONFIG_PATH) + 8];
    FILE *f;

    snprintf(tmp, sizeof(tmp), "%s.tmp", CONFIG_PATH);
    f = fopen(tmp, "w");
    if (!f)
        return;
    fprintf(f, "interval=%d\ncounter=%lu\nname=%s\n", c->interval, c->counter, c->name);
    fclose(f);
    rename(tmp, CONFIG_PATH);
}

/* ---------- networking ---------- */

static int make_addr(struct sockaddr_in *sa, const char *ip, unsigned short port) {
    memset(sa, 0, sizeof(*sa));
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

/* Non-blocking connect bounded by secs seconds. Returns a blocking fd or -1. */
static int connect_timeout(const struct sockaddr_in *sa, int secs) {
    int fd, flags, rc, err;
    fd_set wfds;
    struct timeval tv;
    socklen_t len;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)sa, sizeof(*sa));
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }
        err = 0;
        len = sizeof(err);
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    tv.tv_sec = secs;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    return fd;
}

static int tcp_probe(const char *ip, unsigned short port) {
    struct sockaddr_in sa;
    int fd;

    if (make_addr(&sa, ip, port) != 0)
        return 0;
    fd = connect_timeout(&sa, NET_TIMEOUT_SEC);
    if (fd < 0)
        return 0;
    close(fd);
    return 1;
}

static void udp_telemetry(const char *ip, const char *payload) {
    struct sockaddr_in sa;
    struct timeval tv;
    int fd;

    if (make_addr(&sa, ip, UDP_TELEMETRY_PORT) != 0)
        return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    sendto(fd, payload, strlen(payload), 0, (const struct sockaddr *)&sa, sizeof(sa));
    close(fd);
}

/*
 * Simple HTTP/1.0 GET. Returns the status code, or -1 on failure.
 * If body is non-NULL, the response body is copied into it (NUL-terminated).
 */
static int http_fetch(const struct sockaddr_in *sa, const char *host, const char *path,
                      char *body, size_t bodycap) {
    char req[512];
    char resp[HTTP_BUF];
    size_t total = 0;
    ssize_t r;
    int fd, n, status = -1;
    char *p;

    if (body && bodycap)
        body[0] = '\0';

    fd = connect_timeout(sa, NET_TIMEOUT_SEC);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof(req),
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: telemetry-sync/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n < 0 || (size_t)n >= sizeof(req) || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    while (total < sizeof(resp) - 1) {
        r = recv(fd, resp + total, sizeof(resp) - 1 - total, 0);
        if (r <= 0)
            break;
        total += (size_t)r;
    }
    close(fd);
    resp[total] = '\0';

    if (total == 0)
        return -1;

    if (sscanf(resp, "HTTP/%*d.%*d %d", &status) != 1)
        status = -1;

    if (body && bodycap) {
        p = strstr(resp, "\r\n\r\n");
        if (p) {
            snprintf(body, bodycap, "%s", p + 4);
        }
    }
    return status;
}

static void config_sync(device_cfg *cfg, unsigned long iter) {
    char body[HTTP_BUF];
    struct sockaddr_in sa;
    char *p;
    int st, v;

    body[0] = '\0';
    if (make_addr(&sa, "192.168.1.1", HTTP_PORT) == 0) {
        st = http_fetch(&sa, "192.168.1.1", "/api/config", body, sizeof(body));
        if (st == 200) {
            p = strstr(body, "interval=");
            if (p) {
                v = atoi(p + 9);
                if (v >= 1 && v <= 60)
                    cfg->interval = v;
            }
            log_msg("config synchronized with server");
        } else {
            log_msg("config server unreachable, using local config");
        }
    }

    cfg->counter = iter;
    cfg_save(cfg);
}

static void fetch_external(const char *host) {
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in sa;
    char msg[128];
    int st;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res) {
        snprintf(msg, sizeof(msg), "dns lookup failed: %s", host);
        log_msg(msg);
        return;
    }
    memcpy(&sa, res->ai_addr, sizeof(sa));
    freeaddrinfo(res);

    st = http_fetch(&sa, host, "/", NULL, 0);
    snprintf(msg, sizeof(msg), "GET %s -> %d", host, st);
    log_msg(msg);
}

/* ---------- local work ---------- */

static double cpu_work(unsigned long iter, double *var_out, unsigned long *crc_out) {
    double vals[SAMPLE_COUNT];
    unsigned char q[SAMPLE_COUNT];
    double sum = 0.0, sumsq = 0.0, mean, d;
    int i;

    for (i = 0; i < SAMPLE_COUNT; i++) {
        vals[i] = ((double)rand() / RAND_MAX) * 10.0 + (double)(iter % 7);
        sum += vals[i];
    }
    mean = sum / SAMPLE_COUNT;

    for (i = 0; i < SAMPLE_COUNT; i++) {
        d = vals[i] - mean;
        sumsq += d * d;
        q[i] = (unsigned char)(((int)(vals[i] * 10.0)) & 0xFF);
    }

    *var_out = sumsq / SAMPLE_COUNT;
    *crc_out = crc32_buf(q, SAMPLE_COUNT);
    return mean;
}

static void disk_work(unsigned long iter, double mean, double var, unsigned long crc) {
    char line[MAX_LINE], last[MAX_LINE];
    size_t lines = 0;
    FILE *f;
    int fresh;

    if (file_size(CSV_PATH) > CSV_ROTATE_BYTES) {
        remove(CSV_PATH ".old");
        rename(CSV_PATH, CSV_PATH ".old");
    }

    fresh = (file_size(CSV_PATH) == 0);
    f = fopen(CSV_PATH, "a");
    if (f) {
        if (fresh)
            fprintf(f, "seq,mean,variance,crc32\n");
        fprintf(f, "%lu,%.4f,%.4f,%08lx\n", iter, mean, var, crc);
        fclose(f);
    }

    /* Read back the most recent record to verify the write. */
    last[0] = '\0';
    f = fopen(CSV_PATH, "r");
    if (f) {
        while (fgets(line, sizeof(line), f)) {
            strncpy(last, line, sizeof(last) - 1);
            last[sizeof(last) - 1] = '\0';
            lines++;
        }
        fclose(f);
    }
    if (lines > 0 && iter % 10 == 0) {
        char msg[MAX_LINE + 32];
        last[strcspn(last, "\r\n")] = '\0';
        snprintf(msg, sizeof(msg), "csv rows=%lu last=[%s]", (unsigned long)lines, last);
        log_msg(msg);
    }
}

/* ---------- main ---------- */

int main(void) {
    time_t start = time(NULL);
    unsigned long iter;
    device_cfg cfg;
    double mean, var;
    unsigned long crc;
    size_t i;
    char payload[128], msg[128];
    long elapsed, remaining, sleep_for;

    signal(SIGPIPE, SIG_IGN);
    srand((unsigned)(start ^ getpid()));
    iter = load_state();
    log_msg("telemetry task started");

    for (;;) {
        elapsed = (long)(time(NULL) - start);
        if (elapsed >= RUN_SECONDS)
            break;

        iter++;

        cfg_load(&cfg);
        config_sync(&cfg, iter);

        mean = cpu_work(iter, &var, &crc);
        disk_work(iter, mean, var, crc);

        for (i = 0; i < N_INTERNAL; i++) {
            snprintf(payload, sizeof(payload), "name=%s seq=%lu mean=%.3f var=%.3f",
                     cfg.name, iter, mean, var);
            udp_telemetry(internal_hosts[i], payload);

            snprintf(msg, sizeof(msg), "tcp %s:80 %s", internal_hosts[i],
                     tcp_probe(internal_hosts[i], HTTP_PORT) ? "open" : "closed");
            log_msg(msg);
        }

        for (i = 0; i < N_EXTERNAL; i++)
            fetch_external(external_hosts[i]);

        save_state(iter);

        remaining = RUN_SECONDS - (long)(time(NULL) - start);
        if (remaining <= 0)
            break;
        sleep_for = cfg.interval < remaining ? cfg.interval : remaining;
        sleep((unsigned)sleep_for);
    }

    log_msg("telemetry task finished");
    return 0;
}
