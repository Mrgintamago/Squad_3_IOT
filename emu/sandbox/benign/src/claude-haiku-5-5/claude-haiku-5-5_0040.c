#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>

#define VARIATION_SEED   0xc6bf95bc1784ULL
#define RUN_SECONDS      120
#define LOOP_INTERVAL    2
#define READINGS_LOG     "/tmp/iot_readings.log"
#define READINGS_LOG_OLD "/tmp/iot_readings.log.1"
#define STATE_FILE       "/tmp/iot_state.txt"
#define ROTATE_BYTES     4096
#define WINDOW           16
#define NET_TIMEOUT_S    2
#define UDP_PORT         9999
#define HTTP_PORT        80

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    uint64_t state;
} lcg_t;

static uint32_t lcg_next(lcg_t *g) {
    g->state = g->state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(g->state >> 33);
}

static double lcg_unit(lcg_t *g) {
    return (double)(lcg_next(g) % 10000) / 10000.0;
}

/* Simulated sensors: slow drift plus noise. */
static void read_sensors(lcg_t *g, double *temp, double *hum, double *prev_t, double *prev_h) {
    double dt = (lcg_unit(g) - 0.5) * 0.4;
    double dh = (lcg_unit(g) - 0.5) * 1.2;
    *prev_t += dt;
    *prev_h += dh;
    if (*prev_t < 15.0) *prev_t = 15.0;
    if (*prev_t > 32.0) *prev_t = 32.0;
    if (*prev_h < 30.0) *prev_h = 30.0;
    if (*prev_h > 85.0) *prev_h = 85.0;
    *temp = *prev_t;
    *hum = *prev_h;
}

static uint32_t crc32_buf(const unsigned char *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int k = 0; k < 8; k++) {
            uint32_t mask = -(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

typedef struct {
    double buf[WINDOW];
    int count;
    int head;
} window_t;

static void window_push(window_t *w, double v) {
    w->buf[w->head] = v;
    w->head = (w->head + 1) % WINDOW;
    if (w->count < WINDOW) w->count++;
}

static void window_stats(const window_t *w, double *mean, double *var, double *mn, double *mx) {
    double sum = 0.0, sq = 0.0;
    *mn = 1e30;
    *mx = -1e30;
    for (int i = 0; i < w->count; i++) {
        double v = w->buf[i];
        sum += v;
        sq += v * v;
        if (v < *mn) *mn = v;
        if (v > *mx) *mx = v;
    }
    if (w->count == 0) {
        *mean = *var = *mn = *mx = 0.0;
        return;
    }
    *mean = sum / w->count;
    *var = sq / w->count - (*mean) * (*mean);
    if (*var < 0.0) *var = 0.0;
}

/* Rotate the readings log when it grows past ROTATE_BYTES. Only /tmp paths are touched. */
static void maybe_rotate_log(void) {
    struct stat st;
    if (stat(READINGS_LOG, &st) != 0) return;
    if (st.st_size < ROTATE_BYTES) return;
    remove(READINGS_LOG_OLD);
    rename(READINGS_LOG, READINGS_LOG_OLD);
}

static void append_reading(const char *line) {
    FILE *f = fopen(READINGS_LOG, "a");
    if (!f) return;
    fputs(line, f);
    fputc('\n', f);
    fclose(f);
}

static void read_back_last_line(char *out, size_t outsz) {
    out[0] = '\0';
    FILE *f = fopen(READINGS_LOG, "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        strncpy(out, line, outsz - 1);
        out[outsz - 1] = '\0';
    }
    fclose(f);
}

static void write_state(unsigned seq, time_t now) {
    FILE *f = fopen(STATE_FILE, "w");
    if (!f) return;
    fprintf(f, "seq=%u\nlast_run=%ld\n", seq, (long)now);
    fclose(f);
}

/* Scratch file: create, write, read back, delete (all under /tmp). */
static void scratch_cycle(unsigned seq, uint32_t checksum) {
    char path[64];
    snprintf(path, sizeof path, "/tmp/iot_scratch_%u.tmp", seq % 4);
    FILE *f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "%08x\n", checksum);
    fclose(f);

    f = fopen(path, "r");
    if (f) {
        char tmp[32];
        if (fgets(tmp, sizeof tmp, f)) { /* read back, value unused */ }
        fclose(f);
    }
    if (seq % 5 == 4) remove(path);
}

/* ---------- networking (all failures are silent) ---------- */

static int connect_timeout(const struct sockaddr *sa, socklen_t salen, int timeout_s) {
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, sa, salen);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { timeout_s, 0 };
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

    if (flags >= 0) fcntl(fd, F_SETFL, flags);
    struct timeval io = { timeout_s, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
    return fd;
}

static void udp_send_telemetry(const char *ip, const char *payload) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(UDP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        struct timeval tv = { NET_TIMEOUT_S, 0 };
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    }
    close(fd);
}

/* Sends a GET and returns the HTTP status code, or -1 on failure. */
static int http_get(int fd, const char *host, const char *path) {
    char req[512];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.1\r\n"
                     "Host: %s\r\n"
                     "User-Agent: iot-telemetry/1.0\r\n"
                     "Accept: */*\r\n"
                     "Connection: close\r\n\r\n",
                     path, host);
    if (n <= 0 || (size_t)n >= sizeof req) return -1;
    if (send(fd, req, (size_t)n, 0) != n) return -1;

    char resp[256];
    ssize_t got = recv(fd, resp, sizeof resp - 1, 0);
    if (got <= 0) return -1;
    resp[got] = '\0';

    int status = -1;
    if (strncmp(resp, "HTTP/", 5) == 0) {
        const char *sp = strchr(resp, ' ');
        if (sp) status = atoi(sp + 1);
    }
    return status;
}

static void probe_internal(const char *ip, const char *payload) {
    udp_send_telemetry(ip, payload);

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(HTTP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) return;

    int fd = connect_timeout((struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_S);
    if (fd < 0) return;
    http_get(fd, ip, "/status");
    close(fd);
}

static void fetch_external(const char *host) {
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL) {
        return;
    }

    int fd = connect_timeout(res->ai_addr, res->ai_addrlen, NET_TIMEOUT_S + 1);
    if (fd >= 0) {
        http_get(fd, host, "/");
        close(fd);
    }
    freeaddrinfo(res);
}

int main(void) {
    lcg_t rng = { VARIATION_SEED };
    window_t twin = { {0}, 0, 0 };
    window_t hwin = { {0}, 0, 0 };
    double prev_t = 22.0, prev_h = 55.0;

    time_t start = time(NULL);
    unsigned seq = 0;

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        double temp, hum;
        read_sensors(&rng, &temp, &hum, &prev_t, &prev_h);
        window_push(&twin, temp);
        window_push(&hwin, hum);

        double tm, tv, tmin, tmax, hm, hv, hmin, hmax;
        window_stats(&twin, &tm, &tv, &tmin, &tmax);
        window_stats(&hwin, &hm, &hv, &hmin, &hmax);

        char rec[160];
        snprintf(rec, sizeof rec,
                 "seq=%u t=%.2f h=%.2f tmean=%.2f tvar=%.3f hmean=%.2f hvar=%.3f",
                 seq, temp, hum, tm, tv, hm, hv);

        uint32_t crc = crc32_buf((const unsigned char *)rec, strlen(rec));

        char line[256];
        snprintf(line, sizeof line, "%s crc=%08x", rec, crc);

        maybe_rotate_log();
        append_reading(line);

        char last[256];
        read_back_last_line(last, sizeof last);
        (void)last;

        write_state(seq, time(NULL));
        scratch_cycle(seq, crc);

        char payload[192];
        snprintf(payload, sizeof payload, "dev=sensor-01 seq=%u t=%.2f h=%.2f crc=%08x",
                 seq, temp, hum, crc);

        for (size_t i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
            probe_internal(internal_hosts[i], payload);
        }

        if (seq % 3 == 0) {
            for (size_t i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
                fetch_external(external_hosts[i]);
            }
        }

        seq++;

        double elapsed = difftime(time(NULL), start);
        double remaining = RUN_SECONDS - elapsed;
        if (remaining <= 0) break;
        sleep(remaining < LOOP_INTERVAL ? (unsigned)remaining + 1 : LOOP_INTERVAL);
    }

    return 0;
}
