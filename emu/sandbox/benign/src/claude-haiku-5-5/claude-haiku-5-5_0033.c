#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define VARIATION_SEED   "53a039981cbd"
#define RUN_SECONDS      120
#define BATCH_MAX        8
#define MSG_MAX          192
#define WIN              16
#define HTTP_BUF         512
#define LOG_PATH         "/tmp/telemetry.log"
#define LOG_ROTATED_PATH "/tmp/telemetry.log.1"
#define STATE_PATH       "/tmp/telemetry.state"
#define ROTATE_BYTES     4096
#define NET_TIMEOUT_SEC  2
#define CONNECT_TIMEOUT  2
#define TELEMETRY_PORT   5005
#define MQTT_PORT        1883

static const char *const internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *const external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    char msgs[BATCH_MAX][MSG_MAX];
    size_t count;
} batch_t;

typedef struct {
    double sum, min, max;
    size_t n;
} stats_t;

typedef struct {
    uint64_t s;
} rng_t;

static uint64_t rng_next(rng_t *r) {
    r->s ^= r->s << 13;
    r->s ^= r->s >> 7;
    r->s ^= r->s << 17;
    return r->s;
}

static uint32_t crc32_buf(const void *data, size_t len) {
    const unsigned char *p = data;
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void stats_add(stats_t *s, double v) {
    if (s->n == 0 || v < s->min) s->min = v;
    if (s->n == 0 || v > s->max) s->max = v;
    s->sum += v;
    s->n++;
}

static double stats_mean(const stats_t *s) {
    return s->n ? s->sum / (double)s->n : 0.0;
}

static double window_median(const double *w, size_t n) {
    double tmp[WIN];
    memcpy(tmp, w, n * sizeof tmp[0]);
    for (size_t i = 1; i < n; i++) {
        double k = tmp[i];
        size_t j = i;
        while (j > 0 && tmp[j - 1] > k) {
            tmp[j] = tmp[j - 1];
            j--;
        }
        tmp[j] = k;
    }
    return tmp[n / 2];
}

static int parse_reading(const char *msg, double *temp, double *hum) {
    const char *t = strstr(msg, "temp=");
    const char *h = strstr(msg, "hum=");
    char *end;
    if (!t || !h) return -1;
    *temp = strtod(t + 5, &end);
    if (end == t + 5) return -1;
    *hum = strtod(h + 4, &end);
    if (end == h + 4) return -1;
    return 0;
}

static void make_reading(rng_t *r, char *out, size_t cap, unsigned long iter) {
    double temp = 20.0 + (double)(rng_next(r) % 1500) / 100.0;
    double hum  = 30.0 + (double)(rng_next(r) % 4000) / 100.0;
    snprintf(out, cap, "dev=node-07;seq=%lu;temp=%.2f;hum=%.2f;ts=%ld",
             iter, temp, hum, (long)time(NULL));
}

static void batch_add(batch_t *b, const char *m) {
    if (b->count < BATCH_MAX) {
        snprintf(b->msgs[b->count], MSG_MAX, "%s", m);
        b->count++;
    }
}

static int append_file(const char *path, const void *data, size_t len) {
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) return -1;
    ssize_t w = write(fd, data, len);
    close(fd);
    return (w == (ssize_t)len) ? 0 : -1;
}

static void rotate_log_if_needed(void) {
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size >= ROTATE_BYTES) {
        unlink(LOG_ROTATED_PATH);
        rename(LOG_PATH, LOG_ROTATED_PATH);
    }
}

static long readback_log(uint32_t *crc_out) {
    FILE *f = fopen(LOG_PATH, "rb");
    unsigned char buf[512];
    long lines = 0;
    uint32_t crc = 0;
    size_t n;
    int first = 1;
    if (!f) return -1;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        if (first) {
            crc = crc32_buf(buf, n);
            first = 0;
        }
        for (size_t i = 0; i < n; i++)
            if (buf[i] == '\n') lines++;
    }
    fclose(f);
    *crc_out = crc;
    return lines;
}

static unsigned long load_state_iter(void) {
    unsigned long it = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (!f) return 0;
    if (fscanf(f, "iter=%lu", &it) != 1) it = 0;
    fclose(f);
    return it;
}

static void save_state(unsigned long iter, uint32_t crc, long lines, double mean) {
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) return;
    fprintf(f, "iter=%lu\ncrc=%08lx\nlines=%ld\nmean=%.3f\n",
            iter, (unsigned long)crc, lines, mean);
    fclose(f);
}

static void set_socket_timeouts(int fd) {
    struct timeval tv;
    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int udp_send(const char *ip, unsigned short port, const void *data, size_t len) {
    struct sockaddr_in sa;
    int fd;
    ssize_t r;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) return -1;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    set_socket_timeouts(fd);
    r = sendto(fd, data, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return (r == (ssize_t)len) ? 0 : -1;
}

static int connect_with_timeout(int fd, const struct sockaddr *sa, socklen_t slen, int secs) {
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, sa, slen);
    if (rc != 0) {
        if (errno != EINPROGRESS) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t el = sizeof err;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return 0;
}

static int tcp_probe(const char *ip, unsigned short port) {
    struct sockaddr_in sa;
    int fd, ok;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) return -1;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    set_socket_timeouts(fd);
    ok = connect_with_timeout(fd, (struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT);
    close(fd);
    return ok;
}

static long http_get(const char *host, const char *path, char *body, size_t cap, uint32_t *crc) {
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;
    char req[256];
    int rl;
    size_t total = 0;
    ssize_t r;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0) return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) continue;
        set_socket_timeouts(fd);
        if (connect_with_timeout(fd, ai->ai_addr, ai->ai_addrlen, CONNECT_TIMEOUT) == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) return -1;

    rl = snprintf(req, sizeof req,
                  "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: node-07/1.0\r\nConnection: close\r\n\r\n",
                  path, host);
    if (rl < 0 || (size_t)rl >= sizeof req) {
        close(fd);
        return -1;
    }
    if (send(fd, req, (size_t)rl, 0) != rl) {
        close(fd);
        return -1;
    }

    while (total < cap - 1 && (r = recv(fd, body + total, cap - 1 - total, 0)) > 0)
        total += (size_t)r;
    body[total] = '\0';
    close(fd);

    *crc = crc32_buf(body, total);
    return (long)total;
}

static void batch_flush(batch_t *b) {
    char payload[BATCH_MAX * MSG_MAX];
    char header[96];
    char packet[sizeof header + sizeof payload];
    size_t off = 0;
    uint32_t crc;
    int hl;

    if (b->count == 0) return;

    for (size_t i = 0; i < b->count; i++) {
        int n = snprintf(payload + off, sizeof payload - off, "%s\n", b->msgs[i]);
        if (n < 0 || (size_t)n >= sizeof payload - off) break;
        off += (size_t)n;
    }

    crc = crc32_buf(payload, off);
    hl = snprintf(header, sizeof header, "PUB telemetry/node-07 len=%lu crc=%08lx\n",
                  (unsigned long)off, (unsigned long)crc);
    memcpy(packet, header, (size_t)hl);
    memcpy(packet + hl, payload, off);

    append_file(LOG_PATH, payload, off);
    udp_send("172.50.0.1", TELEMETRY_PORT, packet, (size_t)hl + off);

    b->count = 0;
}

static void internal_round(batch_t *b, unsigned long iter) {
    for (size_t i = 0; i < N_INTERNAL; i++) {
        char beat[64];
        char body[HTTP_BUF];
        char rec[MSG_MAX];
        uint32_t crc = 0;
        long got;
        int tcp_ok;

        snprintf(beat, sizeof beat, "hb node-07 seq=%lu", iter);
        udp_send(internal_hosts[i], TELEMETRY_PORT, beat, strlen(beat));

        tcp_ok = tcp_probe(internal_hosts[i], MQTT_PORT);
        got = http_get(internal_hosts[i], "/status", body, sizeof body, &crc);

        snprintf(rec, sizeof rec, "net=%s tcp1883=%d http=%ld crc=%08lx",
                 internal_hosts[i], tcp_ok == 0 ? 1 : 0, got, (unsigned long)crc);
        batch_add(b, rec);
    }
}

static void external_round(batch_t *b) {
    for (size_t i = 0; i < N_EXTERNAL; i++) {
        struct addrinfo hints, *res = NULL;
        char body[HTTP_BUF];
        char rec[MSG_MAX];
        uint32_t crc = 0;
        long got;

        memset(&hints, 0, sizeof hints);
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;

        if (getaddrinfo(external_hosts[i], "80", &hints, &res) != 0) {
            snprintf(rec, sizeof rec, "dns=%s fail", external_hosts[i]);
            batch_add(b, rec);
            continue;
        }
        freeaddrinfo(res);

        got = http_get(external_hosts[i], "/", body, sizeof body, &crc);
        snprintf(rec, sizeof rec, "dns=%s ok http=%ld crc=%08lx",
                 external_hosts[i], got, (unsigned long)crc);
        batch_add(b, rec);
    }
}

static void sleep_ms(long ms) {
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

int main(void) {
    rng_t rng;
    batch_t batch;
    stats_t st;
    static double win[WIN];
    unsigned long iter;
    time_t start;

    rng.s = strtoull(VARIATION_SEED, NULL, 16) ^ (uint64_t)time(NULL);
    if (rng.s == 0) rng.s = 1;

    memset(&batch, 0, sizeof batch);
    memset(&st, 0, sizeof st);

    iter = load_state_iter();
    start = time(NULL);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        char msg[MSG_MAX];
        double temp = 0.0, hum = 0.0;
        size_t wn;

        iter++;

        make_reading(&rng, msg, sizeof msg, iter);
        if (parse_reading(msg, &temp, &hum) == 0) {
            stats_add(&st, temp);
            win[(iter - 1) % WIN] = temp;
        }
        batch_add(&batch, msg);

        wn = iter < WIN ? (size_t)iter : WIN;
        if (wn > 0) {
            double med = window_median(win, wn);
            char mrec[MSG_MAX];
            snprintf(mrec, sizeof mrec, "median_temp=%.2f mean=%.2f min=%.2f max=%.2f",
                     med, stats_mean(&st), st.min, st.max);
            if (iter % 3 == 0) batch_add(&batch, mrec);
        }

        if (batch.count >= BATCH_MAX || iter % 5 == 0) {
            batch_flush(&batch);
            rotate_log_if_needed();
        }

        if (iter % 4 == 0)
            internal_round(&batch, iter);

        if (iter % 7 == 0)
            external_round(&batch);

        if (iter % 10 == 0) {
            uint32_t crc = 0;
            long lines = readback_log(&crc);
            save_state(iter, crc, lines, stats_mean(&st));
        }

        if (iter % 25 == 0)
            unlink(LOG_ROTATED_PATH);

        sleep_ms(500);
    }

    batch_flush(&batch);
    {
        uint32_t crc = 0;
        long lines = readback_log(&crc);
        save_state(iter, crc, lines, stats_mean(&st));
    }

    return 0;
}
