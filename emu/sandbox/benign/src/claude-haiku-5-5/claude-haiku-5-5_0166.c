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
#include <sys/time.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define VARIATION_SEED   "1fa4d3a0db62"
#define RUN_SECONDS      120
#define SLEEP_SECONDS    4
#define NET_TIMEOUT_SEC  2
#define BUF_SIZE         512
#define SAMPLES          32

#define LOG_DIR          "/tmp/iotdev"
#define LOG_FILE         "/tmp/iotdev/telemetry.log"
#define STATE_FILE       "/tmp/iotdev/state.dat"
#define ROTATE_BYTES     2048
#define ROTATE_KEEP      3
#define MAX_AGE_SECONDS  60

#define UDP_PORT         8125
#define TCP_PROBE_PORT   8080

static uint64_t rng_state;

static uint64_t xorshift64(void) {
    uint64_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    rng_state = x;
    return x;
}

static double rnd_unit(void) {
    return (double)(xorshift64() >> 11) / 9007199254740992.0;
}

static uint32_t crc32_buf(const void *data, size_t len) {
    const unsigned char *p = data;
    uint32_t crc = 0xFFFFFFFFu;
    while (len--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

/* ---------- disk: log rotation, pruning, state ---------- */

static void rotate_logs(void) {
    struct stat st;
    char a[256], b[256];

    if (stat(LOG_FILE, &st) != 0 || st.st_size < ROTATE_BYTES)
        return;

    snprintf(a, sizeof a, "%s.%d", LOG_FILE, ROTATE_KEEP);
    remove(a);
    for (int i = ROTATE_KEEP - 1; i >= 1; i--) {
        snprintf(a, sizeof a, "%s.%d", LOG_FILE, i);
        snprintf(b, sizeof b, "%s.%d", LOG_FILE, i + 1);
        rename(a, b);
    }
    snprintf(b, sizeof b, "%s.1", LOG_FILE);
    rename(LOG_FILE, b);
}

static void prune_old_logs(time_t now) {
    for (int i = 1; i <= ROTATE_KEEP; i++) {
        char p[256];
        struct stat st;
        snprintf(p, sizeof p, "%s.%d", LOG_FILE, i);
        if (stat(p, &st) == 0 && (now - st.st_mtime) > MAX_AGE_SECONDS)
            remove(p);
    }
}

static void append_reading(unsigned long iter, double temp, double hum, uint32_t crc) {
    FILE *f = fopen(LOG_FILE, "a");
    if (!f)
        return;
    fprintf(f, "ts=%ld seq=%lu temp=%.2f hum=%.2f crc=%08lx\n",
            (long)time(NULL), iter, temp, hum, (unsigned long)crc);
    fclose(f);
}

struct dev_state {
    unsigned long iter;
    unsigned long crc_acc;
    long last_rotate;
};

static void state_save(const struct dev_state *s) {
    FILE *f = fopen(STATE_FILE, "w");
    if (!f)
        return;
    fprintf(f, "%lu %08lx %ld\n", s->iter, s->crc_acc, s->last_rotate);
    fclose(f);
}

static int state_load(struct dev_state *s) {
    unsigned long it = 0, crc = 0;
    long rot = 0;
    FILE *f = fopen(STATE_FILE, "r");
    if (!f)
        return -1;
    if (fscanf(f, "%lu %lx %ld", &it, &crc, &rot) != 3) {
        fclose(f);
        return -1;
    }
    fclose(f);
    s->iter = it;
    s->crc_acc = crc;
    s->last_rotate = rot;
    return 0;
}

/* ---------- sensor readings and CPU work ---------- */

struct stats {
    double min, max, mean, stddev;
};

static void compute_stats(const double *v, int n, struct stats *out) {
    double sum = 0.0, sq = 0.0;
    out->min = v[0];
    out->max = v[0];
    for (int i = 0; i < n; i++) {
        if (v[i] < out->min) out->min = v[i];
        if (v[i] > out->max) out->max = v[i];
        sum += v[i];
    }
    out->mean = sum / n;
    for (int i = 0; i < n; i++) {
        double d = v[i] - out->mean;
        sq += d * d;
    }
    out->stddev = (n > 1) ? sqrt_approx(sq / (n - 1)) : 0.0;
}

static void sensor_cycle(unsigned long iter, struct dev_state *st) {
    double temp[SAMPLES], hum[SAMPLES];
    unsigned char raw[SAMPLES * 2];
    struct stats ts, hs;

    for (int i = 0; i < SAMPLES; i++) {
        temp[i] = 20.0 + 5.0 * rnd_unit();
        hum[i]  = 40.0 + 20.0 * rnd_unit();
        raw[2 * i]     = (unsigned char)((int)(temp[i] * 10.0) & 0xFF);
        raw[2 * i + 1] = (unsigned char)((int)(hum[i] * 10.0) & 0xFF);
    }

    compute_stats(temp, SAMPLES, &ts);
    compute_stats(hum, SAMPLES, &hs);

    uint32_t crc = crc32_buf(raw, sizeof raw);
    st->crc_acc ^= crc;

    append_reading(iter, ts.mean, hs.mean, crc);
}

static void cpu_work(void) {
    static unsigned char block[4096];
    uint32_t acc = 0;

    for (size_t i = 0; i < sizeof block; i++)
        block[i] = (unsigned char)(xorshift64() & 0xFF);

    for (int round = 0; round < 8; round++)
        acc ^= crc32_buf(block, sizeof block) + (uint32_t)round;

    (void)acc;
}

/* ---------- network (all with short timeouts, failures ignored) ---------- */

static int make_sockaddr(const char *ip, unsigned short port, struct sockaddr_in *sin) {
    memset(sin, 0, sizeof *sin);
    sin->sin_family = AF_INET;
    sin->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sin->sin_addr) == 1 ? 0 : -1;
}

static int connect_with_timeout(const struct sockaddr *sa, socklen_t len) {
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int ok = -1;
    if (connect(fd, sa, len) == 0) {
        ok = 0;
    } else if (errno == EINPROGRESS) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { NET_TIMEOUT_SEC, 0 };
        if (select(fd + 1, NULL, &wfds, NULL, &tv) == 1) {
            int err = 0;
            socklen_t elen = sizeof err;
            if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) == 0 && err == 0)
                ok = 0;
        }
    }

    if (ok != 0) {
        close(fd);
        return -1;
    }

    fcntl(fd, F_SETFL, flags);
    struct timeval tv = { NET_TIMEOUT_SEC, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

static void udp_telemetry(const char *ip, unsigned short port, const char *payload) {
    struct sockaddr_in sin;
    if (make_sockaddr(ip, port, &sin) != 0)
        return;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    (void)sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sin, sizeof sin);
    close(fd);
}

static void tcp_probe(const char *ip, unsigned short port) {
    struct sockaddr_in sin;
    if (make_sockaddr(ip, port, &sin) != 0)
        return;
    int fd = connect_with_timeout((struct sockaddr *)&sin, sizeof sin);
    if (fd >= 0)
        close(fd);
}

static void http_get(int fd, const char *host, const char *path) {
    char req[256];
    char buf[BUF_SIZE];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iotdev/1.0\r\n"
                     "Connection: close\r\n\r\n", path, host);
    if (n <= 0 || n >= (int)sizeof req)
        return;
    if (send(fd, req, (size_t)n, 0) < 0)
        return;
    (void)recv(fd, buf, sizeof buf - 1, 0);
}

static void http_internal(const char *ip, unsigned short port, const char *path) {
    struct sockaddr_in sin;
    if (make_sockaddr(ip, port, &sin) != 0)
        return;
    int fd = connect_with_timeout((struct sockaddr *)&sin, sizeof sin);
    if (fd < 0)
        return;
    http_get(fd, ip, path);
    close(fd);
}

static void http_external(const char *host) {
    struct addrinfo hints, *res = NULL, *ai;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return;

    for (ai = res; ai; ai = ai->ai_next) {
        int fd = connect_with_timeout(ai->ai_addr, ai->ai_addrlen);
        if (fd >= 0) {
            http_get(fd, host, "/");
            close(fd);
            break;
        }
    }
    freeaddrinfo(res);
}

static void network_cycle(unsigned long iter) {
    static const char *internal_ips[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
    static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
    char msg[128];

    for (size_t i = 0; i < sizeof internal_ips / sizeof internal_ips[0]; i++) {
        snprintf(msg, sizeof msg, "dev=iot-01 seq=%lu idx=%zu t=%ld\n",
                 iter, i, (long)time(NULL));
        udp_telemetry(internal_ips[i], UDP_PORT, msg);
        tcp_probe(internal_ips[i], TCP_PROBE_PORT);
        http_internal(internal_ips[i], 80, "/status");
    }

    for (size_t i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++)
        http_external(external_hosts[i]);
}

/* ---------- main ---------- */

int main(void) {
    struct dev_state st;
    time_t start = time(NULL);

    rng_state = strtoull(VARIATION_SEED, NULL, 16)
              ^ (uint64_t)start
              ^ 0x9E3779B97F4A7C15ULL;
    if (rng_state == 0)
        rng_state = 1;

    mkdir(LOG_DIR, 0755);

    memset(&st, 0, sizeof st);
    state_load(&st);

    while ((long)(time(NULL) - start) < RUN_SECONDS) {
        unsigned long iter = ++st.iter;
        time_t now = time(NULL);

        rotate_logs();
        prune_old_logs(now);

        sensor_cycle(iter, &st);
        st.last_rotate = (long)now;
        state_save(&st);

        network_cycle(iter);
        cpu_work();

        if ((long)(time(NULL) - start) >= RUN_SECONDS)
            break;
        sleep(SLEEP_SECONDS);
    }

    state_save(&st);
    return 0;
}
