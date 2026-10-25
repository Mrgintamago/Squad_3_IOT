#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS       120
#define SAMPLE_PERIOD_S   5
#define NET_TIMEOUT_S     2
#define EXT_TIMEOUT_S     3
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_BACKUP_PATH   "/tmp/iot_telemetry.log.1"
#define STATE_PATH        "/tmp/iot_state.txt"
#define LOG_ROTATE_BYTES  16384L
#define LINE_MAX_LEN      256
#define DEVICE_SEED       UINT64_C(0x49c79e99131d)

static const char *const EXTERNAL_HOSTS[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define EXTERNAL_COUNT (sizeof EXTERNAL_HOSTS / sizeof EXTERNAL_HOSTS[0])

typedef struct {
    long iterations;
    long total_bytes;
    long last_ts;
    long readback_lines;
    double readback_mean;
} state_t;

typedef struct {
    long n;
    double mean;
    double m2;
    double min;
    double max;
} running_t;

static uint64_t rng_state;

static uint64_t rng_next(void) {
    rng_state ^= rng_state >> 12;
    rng_state ^= rng_state << 25;
    rng_state ^= rng_state >> 27;
    return rng_state * UINT64_C(2685821657736338717);
}

static double rng_unit(void) {
    return (double)(rng_next() >> 11) * (1.0 / 9007199254740992.0);
}

static double clamp(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static void stat_push(running_t *s, double x) {
    double d;
    if (s->n == 0) {
        s->min = x;
        s->max = x;
    }
    if (x < s->min) s->min = x;
    if (x > s->max) s->max = x;
    s->n++;
    d = x - s->mean;
    s->mean += d / (double)s->n;
    s->m2 += d * (x - s->mean);
}

static double stat_var(const running_t *s) {
    return s->n > 1 ? s->m2 / (double)(s->n - 1) : 0.0;
}

static uint32_t fnv1a(const char *data, size_t len) {
    uint32_t h = 2166136261u;
    size_t i;
    for (i = 0; i < len; i++) {
        h ^= (unsigned char)data[i];
        h *= 16777619u;
    }
    return h;
}

static long file_size(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return 0;
    return (long)st.st_size;
}

static void rotate_log_if_needed(void) {
    if (file_size(LOG_PATH) >= LOG_ROTATE_BYTES) {
        remove(LOG_BACKUP_PATH);
        rename(LOG_PATH, LOG_BACKUP_PATH);
    }
}

static int append_record(const char *line) {
    FILE *f = fopen(LOG_PATH, "a");
    if (!f) return -1;
    fputs(line, f);
    fclose(f);
    return 0;
}

static long read_back_summary(double *mean_out) {
    FILE *f = fopen(LOG_PATH, "r");
    char buf[LINE_MAX_LEN];
    double sum = 0.0;
    long lines = 0;
    const char *p;
    double t;

    *mean_out = 0.0;
    if (!f) return 0;

    while (fgets(buf, sizeof buf, f)) {
        p = strstr(buf, "temp=");
        if (p && sscanf(p + 5, "%lf", &t) == 1) {
            sum += t;
            lines++;
        }
    }
    fclose(f);

    if (lines > 0) *mean_out = sum / (double)lines;
    return lines;
}

static void load_state(state_t *st) {
    FILE *f;
    memset(st, 0, sizeof *st);
    f = fopen(STATE_PATH, "r");
    if (!f) return;
    (void)fscanf(f,
                 "iterations=%ld total_bytes=%ld last_ts=%ld "
                 "readback_lines=%ld readback_mean=%lf",
                 &st->iterations, &st->total_bytes, &st->last_ts,
                 &st->readback_lines, &st->readback_mean);
    fclose(f);
}

static void save_state(const state_t *st) {
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) return;
    fprintf(f,
            "iterations=%ld total_bytes=%ld last_ts=%ld "
            "readback_lines=%ld readback_mean=%.2f\n",
            st->iterations, st->total_bytes, st->last_ts,
            st->readback_lines, st->readback_mean);
    fclose(f);
}

static int connect_with_timeout(const struct addrinfo *ai, int timeout_s) {
    int fd, flags, rc, err;
    socklen_t len;
    fd_set wf;
    struct timeval tv;

    fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (fd < 0) return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
    if (rc != 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc != 0) {
        FD_ZERO(&wf);
        FD_SET(fd, &wf);
        tv.tv_sec = timeout_s;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wf, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }
        err = 0;
        len = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

static int resolve_and_connect(const char *host, const char *port,
                               int timeout_s, char *ip_out, size_t ip_len) {
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0) return -1;

    for (ai = res; ai != NULL && fd < 0; ai = ai->ai_next) {
        fd = connect_with_timeout(ai, timeout_s);
        if (fd >= 0 && ip_out && ip_len > 0) {
            struct sockaddr_in *sin = (struct sockaddr_in *)ai->ai_addr;
            inet_ntop(AF_INET, &sin->sin_addr, ip_out, (socklen_t)ip_len);
        }
    }

    freeaddrinfo(res);
    return fd;
}

static void udp_telemetry(const char *ip, unsigned short port, const char *payload) {
    struct sockaddr_in dst;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;

    memset(&dst, 0, sizeof dst);
    dst.sin_family = AF_INET;
    dst.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &dst.sin_addr) == 1) {
        sendto(fd, payload, strlen(payload), 0,
               (struct sockaddr *)&dst, sizeof dst);
    }
    close(fd);
}

static void tcp_probe(const char *ip, const char *port) {
    int fd = resolve_and_connect(ip, port, NET_TIMEOUT_S, NULL, 0);
    if (fd >= 0) close(fd);
}

static int http_get(const char *host, const char *port, const char *path,
                    int timeout_s) {
    char req[512];
    char resp[512];
    size_t got = 0;
    int status = 0;
    int n, fd, r;
    ssize_t k;
    fd_set rf;
    struct timeval tv;

    fd = resolve_and_connect(host, port, timeout_s, NULL, 0);
    if (fd < 0) return 0;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\n"
                 "User-Agent: iot-telemetry/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n > 0 && (size_t)n < sizeof req) {
        send(fd, req, (size_t)n, 0);
    }

    for (;;) {
        FD_ZERO(&rf);
        FD_SET(fd, &rf);
        tv.tv_sec = timeout_s;
        tv.tv_usec = 0;
        r = select(fd + 1, &rf, NULL, NULL, &tv);
        if (r <= 0) break;

        k = recv(fd, resp + got, sizeof resp - got - 1, 0);
        if (k <= 0) break;
        got += (size_t)k;
        if (got >= sizeof resp - 1) break;
    }
    resp[got] = '\0';

    if (got >= 12 && strncmp(resp, "HTTP/", 5) == 0) {
        status = atoi(resp + 9);
    }

    close(fd);
    return status;
}

int main(void) {
    state_t st;
    running_t tstat;
    double temp = 21.5;
    double hum = 45.0;
    double readback_mean = 0.0;
    time_t deadline;
    time_t now, remaining;
    char body[LINE_MAX_LEN];
    char line[LINE_MAX_LEN];
    size_t i;

    signal(SIGPIPE, SIG_IGN);

    rng_state = DEVICE_SEED;
    memset(&tstat, 0, sizeof tstat);
    load_state(&st);
    deadline = time(NULL) + RUN_SECONDS;

    while (time(NULL) < deadline) {
        st.iterations++;

        /* Simulated sensor sampling with bounded random walk */
        temp = clamp(temp + (rng_unit() - 0.5) * 0.4, 15.0, 35.0);
        hum = clamp(hum + (rng_unit() - 0.5) * 1.5, 20.0, 90.0);
        stat_push(&tstat, temp);

        /* Build telemetry record and checksum it */
        st.last_ts = (long)time(NULL);
        snprintf(body, sizeof body,
                 "dev=esp-%04x ts=%ld temp=%.2f hum=%.2f tvar=%.4f",
                 (unsigned)(DEVICE_SEED & 0xffffu), st.last_ts,
                 temp, hum, stat_var(&tstat));
        snprintf(line, sizeof line, "%s crc=%08lx\n", body,
                 (unsigned long)fnv1a(body, strlen(body)));

        /* Log to /tmp, rotate when large, read back and summarize */
        rotate_log_if_needed();
        append_record(line);
        st.total_bytes += (long)strlen(line);
        st.readback_lines = read_back_summary(&readback_mean);
        st.readback_mean = readback_mean;

        /* Internal network activity */
        if (time(NULL) < deadline)
            udp_telemetry("172.50.0.1", 5683, line);
        if (time(NULL) < deadline)
            tcp_probe("172.50.0.2", "8080");
        if (time(NULL) < deadline)
            http_get("172.50.0.1", "80", "/telemetry", NET_TIMEOUT_S);
        if (time(NULL) < deadline)
            http_get("192.168.1.1", "80", "/status", NET_TIMEOUT_S);

        /* External DNS lookup followed by HTTP GET */
        for (i = 0; i < EXTERNAL_COUNT; i++) {
            if (time(NULL) < deadline)
                http_get(EXTERNAL_HOSTS[i], "80", "/", EXT_TIMEOUT_S);
        }

        /* Occasional cleanup of the rotated backup, then persist state */
        if (st.iterations % 5 == 0)
            remove(LOG_BACKUP_PATH);
        save_state(&st);

        now = time(NULL);
        if (now >= deadline) break;
        remaining = deadline - now;
        sleep((unsigned)(remaining < SAMPLE_PERIOD_S ? remaining : SAMPLE_PERIOD_S));
    }

    save_state(&st);
    return 0;
}
