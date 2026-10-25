#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <time.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS        120
#define LOOP_SLEEP_SECONDS 5
#define NET_TIMEOUT_SEC    2
#define LOG_ROTATE_BYTES   4096
#define HTTP_RESP_MAX      512
#define READINGS_PER_ITER  64

#define CONF_PATH    "/tmp/iot_sync.conf"
#define CONF_TMP     "/tmp/iot_sync.conf.tmp"
#define LOG_PATH     "/tmp/iot_telemetry.log"
#define LOG_ROTATED  "/tmp/iot_telemetry.log.1"
#define STATE_PATH   "/tmp/iot_state.bin"

#define UDP_TELEMETRY_PORT 9999
#define TCP_PROBE_PORT     8080

static const char *INTERNAL_HOSTS[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };

struct device_config {
    unsigned long sync_count;
    long          reporting_interval;
    long          last_sync;
    char          device_name[64];
};

struct running_stats {
    unsigned long n;
    double        mean;
    double        m2;
    double        min;
    double        max;
};

struct device_state {
    uint32_t      magic;
    uint32_t      iteration;
    uint32_t      log_crc;
    double        mean;
    double        m2;
};

static void stats_push(struct running_stats *s, double x)
{
    if (s->n == 0) {
        s->min = x;
        s->max = x;
    } else {
        if (x < s->min) s->min = x;
        if (x > s->max) s->max = x;
    }
    s->n++;
    double delta = x - s->mean;
    s->mean += delta / (double)s->n;
    s->m2 += delta * (x - s->mean);
}

static double stats_stddev(const struct running_stats *s)
{
    if (s->n < 2) return 0.0;
    return sqrt_approx(s->m2 / (double)(s->n - 1));
}

static double sqrt_approx(double v)
{
    if (v <= 0.0) return 0.0;
    double x = v;
    for (int i = 0; i < 20; i++) {
        x = 0.5 * (x + v / x);
    }
    return x;
}

static uint32_t crc32_bytes(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int b = 0; b < 8; b++) {
            uint32_t mask = -(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

static unsigned int lcg_next(unsigned int *seed)
{
    *seed = *seed * 1103515245u + 12345u;
    return (*seed >> 16) & 0x7FFFu;
}

static void config_set_defaults(struct device_config *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->reporting_interval = 30;
    strncpy(cfg->device_name, "openwrt-node", sizeof(cfg->device_name) - 1);
}

static void config_load(struct device_config *cfg)
{
    config_set_defaults(cfg);

    FILE *f = fopen(CONF_PATH, "r");
    if (!f) return;

    char line[160];
    while (fgets(line, sizeof(line), f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char *val = eq + 1;
        char *nl = strchr(val, '\n');
        if (nl) *nl = '\0';

        if (strcmp(line, "sync_count") == 0)
            cfg->sync_count = strtoul(val, NULL, 10);
        else if (strcmp(line, "reporting_interval") == 0)
            cfg->reporting_interval = strtol(val, NULL, 10);
        else if (strcmp(line, "last_sync") == 0)
            cfg->last_sync = strtol(val, NULL, 10);
        else if (strcmp(line, "device_name") == 0)
            strncpy(cfg->device_name, val, sizeof(cfg->device_name) - 1);
    }
    fclose(f);
}

static int config_save(const struct device_config *cfg)
{
    FILE *f = fopen(CONF_TMP, "w");
    if (!f) return -1;

    fprintf(f, "device_name=%s\n", cfg->device_name);
    fprintf(f, "reporting_interval=%ld\n", cfg->reporting_interval);
    fprintf(f, "sync_count=%lu\n", cfg->sync_count);
    fprintf(f, "last_sync=%ld\n", cfg->last_sync);

    if (fclose(f) != 0) {
        unlink(CONF_TMP);
        return -1;
    }
    return rename(CONF_TMP, CONF_PATH);
}

static void config_sync(struct device_config *cfg)
{
    config_load(cfg);
    cfg->sync_count++;
    cfg->last_sync = (long)time(NULL);
    if (cfg->reporting_interval < 10)
        cfg->reporting_interval = 10;
    config_save(cfg);
}

static void log_append(const char *fmt, ...)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        rename(LOG_PATH, LOG_ROTATED);
    }

    FILE *f = fopen(LOG_PATH, "a");
    if (!f) return;

    time_t t = time(NULL);
    char ts[32];
    strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", localtime(&t));
    fprintf(f, "[%s] ", ts);

    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);

    fputc('\n', f);
    fclose(f);
}

static int log_checksum_and_read(uint32_t *out_crc)
{
    FILE *f = fopen(LOG_PATH, "r");
    if (!f) return -1;

    unsigned char *buf = malloc(LOG_ROTATE_BYTES + 1);
    if (!buf) {
        fclose(f);
        return -1;
    }

    size_t n = fread(buf, 1, LOG_ROTATE_BYTES, f);
    fclose(f);

    *out_crc = crc32_bytes(buf, n);
    free(buf);
    return 0;
}

static void state_write_and_verify(unsigned long iter, const struct running_stats *s)
{
    struct device_state st;
    memset(&st, 0, sizeof(st));
    st.magic = 0x49544F53u;
    st.iteration = (uint32_t)iter;
    st.mean = s->mean;
    st.m2 = s->m2;
    log_checksum_and_read(&st.log_crc);

    FILE *f = fopen(STATE_PATH, "wb");
    if (!f) return;
    fwrite(&st, sizeof(st), 1, f);
    fclose(f);

    f = fopen(STATE_PATH, "rb");
    if (!f) return;
    struct device_state back;
    size_t got = fread(&back, sizeof(back), 1, f);
    fclose(f);

    if (got == 1 && back.magic == st.magic && back.iteration == st.iteration) {
        log_append("state verified iter=%lu crc=%08lx", iter, (unsigned long)back.log_crc);
    } else {
        log_append("state verification failed iter=%lu", iter);
    }
}

static void sample_readings(struct running_stats *s, unsigned long iter)
{
    unsigned int seed = (unsigned int)(time(NULL) ^ (iter * 2654435761u));
    unsigned char payload[READINGS_PER_ITER * 4];

    for (int i = 0; i < READINGS_PER_ITER; i++) {
        unsigned int raw = lcg_next(&seed);
        double value = 15.0 + (double)(raw % 2000) / 100.0;
        stats_push(s, value);
        payload[i * 4 + 0] = (unsigned char)(raw & 0xFF);
        payload[i * 4 + 1] = (unsigned char)((raw >> 8) & 0xFF);
        payload[i * 4 + 2] = (unsigned char)(i & 0xFF);
        payload[i * 4 + 3] = (unsigned char)(iter & 0xFF);
    }

    uint32_t crc = crc32_bytes(payload, sizeof(payload));
    log_append("readings iter=%lu n=%lu mean=%.2f stddev=%.2f min=%.2f max=%.2f crc=%08lx",
               iter, s->n, s->mean, stats_stddev(s), s->min, s->max, (unsigned long)crc);
}

static void sample_files(unsigned long iter)
{
    if (iter % 10 == 0) {
        unlink(LOG_ROTATED);
        log_append("rotated backup removed iter=%lu", iter);
    }
}

static int connect_with_timeout(const struct sockaddr *sa, socklen_t len, int timeout_sec)
{
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        return -1;
    }

    int rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv;
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }

        int err = 0;
        socklen_t el = sizeof(err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) < 0 || err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);

    struct timeval rto;
    rto.tv_sec = timeout_sec;
    rto.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &rto, sizeof(rto));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &rto, sizeof(rto));

    return fd;
}

static void udp_telemetry(const char *ip, const char *payload)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;

    struct timeval tv;
    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(UDP_TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &dst.sin_addr) == 1) {
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&dst, sizeof(dst));
    }
    close(fd);
}

static void tcp_probe_internal(const char *ip)
{
    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(TCP_PROBE_PORT);
    if (inet_pton(AF_INET, ip, &dst.sin_addr) != 1) return;

    int fd = connect_with_timeout((struct sockaddr *)&dst, sizeof(dst), NET_TIMEOUT_SEC);
    if (fd >= 0) {
        log_append("tcp probe ok %s:%d", ip, TCP_PROBE_PORT);
        close(fd);
    } else {
        log_append("tcp probe failed %s:%d", ip, TCP_PROBE_PORT);
    }
}

static void http_get_on_socket(int fd, const char *host, const char *path)
{
    char req[256];
    int len = snprintf(req, sizeof(req),
                       "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: openwrt-node/1.0\r\nConnection: close\r\n\r\n",
                       path, host);
    if (len <= 0 || (size_t)len >= sizeof(req)) return;

    if (send(fd, req, (size_t)len, 0) < 0) return;

    char resp[HTTP_RESP_MAX];
    ssize_t n = recv(fd, resp, sizeof(resp) - 1, 0);
    if (n > 0) {
        resp[n] = '\0';
        char *eol = strstr(resp, "\r\n");
        if (eol) *eol = '\0';
        log_append("http %s%s -> %s", host, path, resp);
    } else {
        log_append("http %s%s no response", host, path);
    }
}

static void http_get_internal(const char *ip)
{
    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(80);
    if (inet_pton(AF_INET, ip, &dst.sin_addr) != 1) return;

    int fd = connect_with_timeout((struct sockaddr *)&dst, sizeof(dst), NET_TIMEOUT_SEC);
    if (fd < 0) {
        log_append("http connect failed %s", ip);
        return;
    }
    http_get_on_socket(fd, ip, "/status");
    close(fd);
}

static void http_get_external(const char *host)
{
    struct addrinfo hints, *res = NULL, *ai;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    int rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || !res) {
        log_append("dns lookup failed %s", host);
        if (res) freeaddrinfo(res);
        return;
    }

    int fd = -1;
    for (ai = res; ai != NULL && fd < 0; ai = ai->ai_next) {
        fd = connect_with_timeout(ai->ai_addr, ai->ai_addrlen, NET_TIMEOUT_SEC);
    }
    freeaddrinfo(res);

    if (fd < 0) {
        log_append("connect failed %s", host);
        return;
    }
    http_get_on_socket(fd, host, "/");
    close(fd);
}

static void network_round(unsigned long iter)
{
    char payload[128];
    for (size_t i = 0; i < sizeof(INTERNAL_HOSTS) / sizeof(INTERNAL_HOSTS[0]); i++) {
        snprintf(payload, sizeof(payload), "telemetry iter=%lu idx=%lu t=%ld",
                 iter, (unsigned long)i, (long)time(NULL));
        udp_telemetry(INTERNAL_HOSTS[i], payload);
        tcp_probe_internal(INTERNAL_HOSTS[i]);
        http_get_internal(INTERNAL_HOSTS[i]);
    }
    for (size_t i = 0; i < sizeof(EXTERNAL_HOSTS) / sizeof(EXTERNAL_HOSTS[0]); i++) {
        http_get_external(EXTERNAL_HOSTS[i]);
    }
}

int main(void)
{
    time_t start = time(NULL);
    struct device_config cfg;
    struct running_stats stats;
    memset(&stats, 0, sizeof(stats));

    config_load(&cfg);
    log_append("device %s started", cfg.device_name);

    unsigned long iter = 0;
    while (difftime(time(NULL), start) < RUN_SECONDS) {
        iter++;

        sample_readings(&stats, iter);

        if (iter % 3 == 0)
            config_sync(&cfg);

        network_round(iter);

        if (iter % 4 == 0)
            state_write_and_verify(iter, &stats);

        sample_files(iter);

        double elapsed = difftime(time(NULL), start);
        double remaining = RUN_SECONDS - elapsed;
        if (remaining <= 0)
            break;

        unsigned int sleep_for = LOOP_SLEEP_SECONDS;
        if ((double)sleep_for > remaining)
            sleep_for = (unsigned int)remaining;
        if (sleep_for > 0)
            sleep(sleep_for);
    }

    log_append("device %s finished after %lu iterations", cfg.device_name, iter);
    return 0;
}
