#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
#include <stddef.h>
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
#define LOOP_SLEEP_SEC      5
#define NET_TIMEOUT_MS      1500
#define READINGS_PER_ITER   32
#define ROTATE_BYTES        4096
#define MAX_HTTP_READ       8192
#define STATE_MAGIC         0x49544C4DU

#define DATA_DIR            "/tmp/iot_telemetry"
#define CONFIG_PATH         DATA_DIR "/device.conf"
#define CONFIG_TMP          DATA_DIR "/device.conf.tmp"
#define READINGS_PATH       DATA_DIR "/readings.log"
#define ROTATED_PATH        DATA_DIR "/readings.log.1"
#define STATE_PATH          DATA_DIR "/state.bin"

static const char *const internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *const external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    uint32_t magic;
    uint32_t iteration;
    uint32_t seq;
    uint32_t reserved;
    double mean;
    double min;
    double max;
    double stddev;
    uint32_t crc;
} state_t;

typedef struct {
    int sample_interval;
    int report_port;
    int tcp_port;
    unsigned long seq;
} config_t;

typedef struct {
    double mean;
    double min;
    double max;
    double stddev;
} stats_t;

static uint32_t rng_state = 1;

static uint32_t rng_next(void)
{
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;
    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static double dsqrt(double v)
{
    double x;
    int i;
    if (v <= 0.0)
        return 0.0;
    x = v > 1.0 ? v : 1.0;
    for (i = 0; i < 30; i++)
        x = 0.5 * (x + v / x);
    return x;
}

/* ---------- configuration sync ---------- */

static void config_defaults(config_t *c)
{
    c->sample_interval = 5;
    c->report_port = 9999;
    c->tcp_port = 8080;
    c->seq = 0;
}

static int config_load(config_t *c)
{
    FILE *f;
    char line[128];
    int v;
    unsigned long s;

    config_defaults(c);
    f = fopen(CONFIG_PATH, "r");
    if (!f)
        return -1;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "sample_interval=%d", &v) == 1 && v > 0)
            c->sample_interval = v;
        else if (sscanf(line, "report_port=%d", &v) == 1 && v > 0 && v < 65536)
            c->report_port = v;
        else if (sscanf(line, "tcp_port=%d", &v) == 1 && v > 0 && v < 65536)
            c->tcp_port = v;
        else if (sscanf(line, "seq=%lu", &s) == 1)
            c->seq = s;
    }
    fclose(f);
    return 0;
}

static int config_save(const config_t *c)
{
    FILE *f = fopen(CONFIG_TMP, "w");
    if (!f)
        return -1;
    fprintf(f, "# device telemetry configuration\n");
    fprintf(f, "sample_interval=%d\n", c->sample_interval);
    fprintf(f, "report_port=%d\n", c->report_port);
    fprintf(f, "tcp_port=%d\n", c->tcp_port);
    fprintf(f, "seq=%lu\n", c->seq);
    fprintf(f, "last_sync=%ld\n", (long)time(NULL));
    if (fclose(f) != 0) {
        unlink(CONFIG_TMP);
        return -1;
    }
    return rename(CONFIG_TMP, CONFIG_PATH);
}

static config_t sync_config(void)
{
    config_t cfg;
    config_load(&cfg);
    cfg.seq++;
    config_save(&cfg);
    return cfg;
}

/* ---------- sensor readings and logs ---------- */

static void make_readings(double *vals, int n, stats_t *st)
{
    int i;
    double sum = 0.0;
    double var = 0.0;

    st->min = 1e9;
    st->max = -1e9;
    for (i = 0; i < n; i++)
        vals[i] = 20.0 + (double)(rng_next() % 1000u) / 100.0;

    for (i = 1; i < n; i++)
        vals[i] = 0.75 * vals[i] + 0.25 * vals[i - 1];

    for (i = 0; i < n; i++) {
        if (vals[i] < st->min)
            st->min = vals[i];
        if (vals[i] > st->max)
            st->max = vals[i];
        sum += vals[i];
    }
    st->mean = sum / n;
    for (i = 0; i < n; i++) {
        double d = vals[i] - st->mean;
        var += d * d;
    }
    st->stddev = dsqrt(var / n);
}

static int append_readings(unsigned iter, const stats_t *st, uint32_t crc)
{
    FILE *f = fopen(READINGS_PATH, "a");
    if (!f)
        return -1;
    fprintf(f, "%u,%ld,%.3f,%.3f,%.3f,%.3f,%08lX\n",
            iter, (long)time(NULL), st->mean, st->min, st->max,
            st->stddev, (unsigned long)crc);
    return fclose(f);
}

static int verify_readings(void)
{
    FILE *f;
    char line[256];
    int lines = 0;
    unsigned it;
    long ts;
    double mean;

    f = fopen(READINGS_PATH, "r");
    if (!f)
        return -1;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "%u,%ld,%lf", &it, &ts, &mean) == 3)
            lines++;
    }
    fclose(f);
    return lines;
}

static void rotate_logs(unsigned iter)
{
    struct stat st;

    if (stat(READINGS_PATH, &st) == 0 && st.st_size >= ROTATE_BYTES) {
        unlink(ROTATED_PATH);
        rename(READINGS_PATH, ROTATED_PATH);
    }
    if (iter % 4 == 0)
        unlink(ROTATED_PATH);
}

static void save_state(const state_t *in)
{
    state_t s = *in;
    FILE *f;

    s.magic = STATE_MAGIC;
    s.reserved = 0;
    s.crc = crc32_buf((const unsigned char *)&s, offsetof(state_t, crc));
    f = fopen(STATE_PATH, "wb");
    if (!f)
        return;
    fwrite(&s, sizeof s, 1, f);
    fclose(f);
}

static int load_state(state_t *out)
{
    FILE *f = fopen(STATE_PATH, "rb");
    state_t s;
    uint32_t crc;

    if (!f)
        return -1;
    if (fread(&s, sizeof s, 1, f) != 1) {
        fclose(f);
        return -1;
    }
    fclose(f);
    crc = crc32_buf((const unsigned char *)&s, offsetof(state_t, crc));
    if (s.magic != STATE_MAGIC || crc != s.crc)
        return -1;
    *out = s;
    return 0;
}

/* ---------- networking ---------- */

static int make_addr(const char *ip, int port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons((uint16_t)port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t salen, int timeout_ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, salen);
    if (rc != 0) {
        if (errno != EINPROGRESS) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
        {
            fd_set wfds;
            struct timeval tv;
            int err = 0;
            socklen_t el = sizeof err;

            FD_ZERO(&wfds);
            FD_SET(fd, &wfds);
            tv.tv_sec = timeout_ms / 1000;
            tv.tv_usec = (timeout_ms % 1000) * 1000;
            rc = select(fd + 1, NULL, &wfds, NULL, &tv);
            if (rc <= 0)
                return -1;
            if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) != 0 || err != 0)
                return -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return 0;
}

static void udp_send(const char *ip, int port, const char *msg, size_t len)
{
    struct sockaddr_in sa;
    int fd;

    if (make_addr(ip, port, &sa) != 0)
        return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    sendto(fd, msg, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static int tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd, rc;

    if (make_addr(ip, port, &sa) != 0)
        return -1;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    rc = connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_MS);
    close(fd);
    return rc;
}

static long http_exchange(int fd, const char *host, const char *path)
{
    char req[256];
    char buf[512];
    long total = 0;
    int n;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
                 "Connection: close\r\n\r\n", path, host);
    if (n <= 0 || n >= (int)sizeof req)
        return -1;
    if (send(fd, req, (size_t)n, 0) != n)
        return -1;

    for (;;) {
        fd_set rfds;
        struct timeval tv;
        ssize_t r;
        int rc;

        FD_ZERO(&rfds);
        FD_SET(fd, &rfds);
        tv.tv_sec = NET_TIMEOUT_MS / 1000;
        tv.tv_usec = (NET_TIMEOUT_MS % 1000) * 1000;
        rc = select(fd + 1, &rfds, NULL, NULL, &tv);
        if (rc <= 0)
            break;
        r = recv(fd, buf, sizeof buf, 0);
        if (r <= 0)
            break;
        total += (long)r;
        if (total > MAX_HTTP_READ)
            break;
    }
    return total;
}

static void http_internal(const char *ip)
{
    struct sockaddr_in sa;
    int fd;

    if (make_addr(ip, 80, &sa) != 0)
        return;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return;
    if (connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_MS) == 0)
        http_exchange(fd, ip, "/status");
    close(fd);
}

static void fetch_external(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *ai;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        if (connect_timeout(fd, ai->ai_addr, ai->ai_addrlen, NET_TIMEOUT_MS) == 0) {
            http_exchange(fd, host, "/");
            close(fd);
            break;
        }
        close(fd);
    }
    freeaddrinfo(res);
}

static void network_round(const config_t *cfg, time_t deadline, unsigned iter,
                          const stats_t *st, int nlines)
{
    char payload[192];
    size_t i;
    size_t j;
    int n;

    for (i = 0; i < N_INTERNAL; i++) {
        n = snprintf(payload, sizeof payload,
                     "{\"dev\":\"node-01\",\"seq\":%lu,\"iter\":%u,\"records\":%d,\"mean\":%.3f}",
                     cfg->seq, iter, nlines, st->mean);
        if (n > 0 && n < (int)sizeof payload)
            udp_send(internal_hosts[i], cfg->report_port, payload, (size_t)n);
        tcp_probe(internal_hosts[i], cfg->tcp_port);
        http_internal(internal_hosts[i]);
    }

    for (j = 0; j < N_EXTERNAL; j++) {
        if (time(NULL) >= deadline)
            break;
        fetch_external(external_hosts[j]);
    }
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    time_t deadline = start + RUN_SECONDS;
    state_t state;
    unsigned iter = 0;

    signal(SIGPIPE, SIG_IGN);
    mkdir(DATA_DIR, 0700);

    rng_state = (uint32_t)start ^ ((uint32_t)getpid() << 16) ^ 0x9E3779B9u;
    if (rng_state == 0)
        rng_state = 1;

    memset(&state, 0, sizeof state);
    if (load_state(&state) == 0)
        iter = state.iteration;

    while (time(NULL) < deadline) {
        config_t cfg;
        double vals[READINGS_PER_ITER];
        stats_t st;
        uint32_t crc;
        int nlines;
        time_t now;
        int nap;

        iter++;
        cfg = sync_config();

        make_readings(vals, READINGS_PER_ITER, &st);
        crc = crc32_buf((const unsigned char *)vals, sizeof vals);
        append_readings(iter, &st, crc);
        nlines = verify_readings();

        memset(&state, 0, sizeof state);
        state.iteration = iter;
        state.seq = (uint32_t)cfg.seq;
        state.mean = st.mean;
        state.min = st.min;
        state.max = st.max;
        state.stddev = st.stddev;
        save_state(&state);

        rotate_logs(iter);
        network_round(&cfg, deadline, iter, &st, nlines);

        now = time(NULL);
        if (now >= deadline)
            break;
        nap = cfg.sample_interval > 0 ? cfg.sample_interval : LOOP_SLEEP_SEC;
        if (nap > (int)(deadline - now))
            nap = (int)(deadline - now);
        sleep((unsigned)nap);
    }

    return 0;
}
