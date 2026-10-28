#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS      120
#define VARIATION_SEED   0xde2df0288f01ULL
#define LOG_DIR          "/tmp/iot_telemetry"
#define LOG_FILE         LOG_DIR "/device.log"
#define READINGS_FILE    LOG_DIR "/readings.csv"
#define STATE_FILE       LOG_DIR "/state.dat"
#define LOG_MAX_BYTES    4096L
#define LOG_MAX_AGE_SEC  60
#define LOG_KEEP         3
#define READINGS_MAX     200
#define NET_TIMEOUT_MS   800
#define STATE_MAGIC      0x49544F31u

typedef struct {
    uint32_t magic;
    uint32_t iter;
    uint32_t crc;
} state_t;

static uint64_t g_rng = VARIATION_SEED;

static uint64_t rng_next(void)
{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 7;
    g_rng ^= g_rng << 17;
    return g_rng;
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 11) * (1.0 / 9007199254740992.0);
}

static double now_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void log_line(const char *msg)
{
    FILE *f = fopen(LOG_FILE, "a");
    if (!f)
        return;

    time_t t = time(NULL);
    struct tm tmv;
    char ts[32];
    gmtime_r(&t, &tmv);
    strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%SZ", &tmv);
    fprintf(f, "%s [gw-telemetry] %s\n", ts, msg);
    fclose(f);
}

static void rotate_logs(void)
{
    struct stat st;
    char older[256], newer[256];

    if (stat(LOG_FILE, &st) != 0)
        return;

    int too_big = st.st_size >= LOG_MAX_BYTES;
    int too_old = (time(NULL) - st.st_mtime) >= LOG_MAX_AGE_SEC;
    if (!too_big && !too_old)
        return;

    snprintf(older, sizeof older, "%s.%d", LOG_FILE, LOG_KEEP);
    unlink(older);

    for (int i = LOG_KEEP - 1; i >= 1; i--) {
        snprintf(older, sizeof older, "%s.%d", LOG_FILE, i);
        snprintf(newer, sizeof newer, "%s.%d", LOG_FILE, i + 1);
        rename(older, newer);
    }

    snprintf(newer, sizeof newer, "%s.1", LOG_FILE);
    rename(LOG_FILE, newer);
}

static void sensor_work(void)
{
    FILE *f = fopen(READINGS_FILE, "a");
    if (f) {
        for (int i = 0; i < 8; i++) {
            double temp = 21.0 + 4.0 * (rng_unit() - 0.5);
            double hum = 45.0 + 10.0 * (rng_unit() - 0.5);
            fprintf(f, "%ld,%.2f,%.2f\n", (long)time(NULL), temp, hum);
        }
        fclose(f);
    }

    f = fopen(READINGS_FILE, "r");
    if (!f)
        return;

    char line[128];
    long n = 0;
    double mean = 0.0, m2 = 0.0;

    while (fgets(line, sizeof line, f)) {
        long ts;
        double temp, hum;
        if (sscanf(line, "%ld,%lf,%lf", &ts, &temp, &hum) == 3) {
            n++;
            double d = temp - mean;
            mean += d / (double)n;
            m2 += d * (temp - mean);
        }
    }
    fclose(f);

    char msg[128];
    double var = (n > 1) ? m2 / (double)(n - 1) : 0.0;
    snprintf(msg, sizeof msg, "readings=%ld temp_mean=%.3f temp_var=%.4f", n, mean, var);
    log_line(msg);

    if (n > READINGS_MAX)
        unlink(READINGS_FILE);
}

static void state_update(uint32_t iter, uint32_t crc)
{
    state_t s;
    state_t r;
    char msg[96];
    FILE *f;

    s.magic = STATE_MAGIC;
    s.iter = iter;
    s.crc = crc;

    f = fopen(STATE_FILE, "wb");
    if (!f)
        return;
    fwrite(&s, sizeof s, 1, f);
    fclose(f);

    f = fopen(STATE_FILE, "rb");
    if (!f)
        return;
    if (fread(&r, sizeof r, 1, f) == 1 && r.magic == STATE_MAGIC) {
        snprintf(msg, sizeof msg, "state iter=%u crc=%08x", r.iter, r.crc);
        log_line(msg);
    }
    fclose(f);
}

static uint32_t cpu_work(void)
{
    unsigned char buf[4096];
    int primes = 0;

    for (size_t i = 0; i < sizeof buf; i++)
        buf[i] = (unsigned char)rng_next();

    uint32_t crc = crc32_buf(buf, sizeof buf);

    for (int n = 2; n < 2000; n++) {
        int is_prime = 1;
        for (int d = 2; d * d <= n; d++) {
            if (n % d == 0) {
                is_prime = 0;
                break;
            }
        }
        primes += is_prime;
    }

    char msg[64];
    snprintf(msg, sizeof msg, "cpu crc=%08x primes=%d", crc, primes);
    log_line(msg);

    return crc ^ (uint32_t)primes;
}

static int make_addr(struct sockaddr_in *sa, const char *ip, uint16_t port)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static void set_io_timeout(int fd)
{
    struct timeval tv;
    tv.tv_sec = NET_TIMEOUT_MS / 1000;
    tv.tv_usec = (NET_TIMEOUT_MS % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int tcp_connect_to(const struct sockaddr_in *sa)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, (const struct sockaddr *)sa, sizeof *sa);
    if (rc != 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = NET_TIMEOUT_MS / 1000;
        tv.tv_usec = (NET_TIMEOUT_MS % 1000) * 1000;

        if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0) {
            int err = 0;
            socklen_t el = sizeof err;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }

    if (rc != 0) {
        close(fd);
        return -1;
    }

    fcntl(fd, F_SETFL, flags);
    set_io_timeout(fd);
    return fd;
}

static void udp_telemetry(uint32_t iter)
{
    struct sockaddr_in sa;
    char pkt[160];
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;
    if (make_addr(&sa, "172.50.0.1", 9001) == 0) {
        int n = snprintf(pkt, sizeof pkt,
                         "{\"dev\":\"gw-%04x\",\"seq\":%u,\"up\":%ld}",
                         (unsigned)(VARIATION_SEED & 0xFFFFu), iter, (long)now_sec());
        if (n > 0)
            sendto(fd, pkt, (size_t)n, 0, (const struct sockaddr *)&sa, sizeof sa);
    }
    close(fd);
}

static void tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sa;
    if (make_addr(&sa, ip, port) != 0)
        return;

    int fd = tcp_connect_to(&sa);
    if (fd >= 0)
        close(fd);
}

static int http_get(const struct sockaddr_in *sa, const char *host, const char *path)
{
    char req[512];
    char resp[256];
    int status = -1;

    int fd = tcp_connect_to(sa);
    if (fd < 0)
        return -1;

    int len = snprintf(req, sizeof req,
                       "GET %s HTTP/1.0\r\nHost: %s\r\n"
                       "User-Agent: gw-telemetry/1.2\r\nConnection: close\r\n\r\n",
                       path, host);

    if (len > 0 && send(fd, req, (size_t)len, 0) == len) {
        ssize_t n = recv(fd, resp, sizeof resp - 1, 0);
        if (n > 0) {
            resp[n] = '\0';
            sscanf(resp, "HTTP/%*d.%*d %d", &status);
        }
    }

    close(fd);
    return status;
}

static int resolve_ipv4(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *p;
    int ok = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    /* Resolver timeouts are bounded by resolv.conf; no infinite wait. */
    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;

    for (p = res; p; p = p->ai_next) {
        if (p->ai_family == AF_INET && p->ai_addrlen >= sizeof *out) {
            memcpy(out, p->ai_addr, sizeof *out);
            ok = 0;
            break;
        }
    }

    freeaddrinfo(res);
    return ok;
}

static void external_fetch(const char *host)
{
    struct sockaddr_in sa;
    char msg[160];
    int status;

    if (resolve_ipv4(host, &sa) != 0) {
        snprintf(msg, sizeof msg, "dns host=%s result=none", host);
        log_line(msg);
        return;
    }

    status = http_get(&sa, host, "/");
    snprintf(msg, sizeof msg, "http host=%s status=%d", host, status);
    log_line(msg);
}

static void network_round(uint32_t iter, double deadline)
{
    static const char *external_hosts[] = {
        "www.google.com",
        "www.bing.com",
        "example.com"
    };
    struct sockaddr_in sa;
    size_t i;

    udp_telemetry(iter);

    if (now_sec() < deadline)
        tcp_probe("172.50.0.2", 8080);

    if (now_sec() < deadline) {
        if (make_addr(&sa, "192.168.1.1", 80) == 0)
            http_get(&sa, "192.168.1.1", "/status");
    }

    for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
        if (now_sec() >= deadline)
            break;
        external_fetch(external_hosts[i]);
    }
}

int main(void)
{
    double start = now_sec();
    double deadline = start + RUN_SECONDS;
    uint32_t iter = 0;

    mkdir(LOG_DIR, 0755);

    while (now_sec() < deadline) {
        uint32_t crc;
        double left;
        long pause;

        iter++;
        rotate_logs();
        log_line("cycle begin");

        sensor_work();
        crc = cpu_work();
        state_update(iter, crc);

        network_round(iter, deadline);
        log_line("cycle end");

        left = deadline - now_sec();
        if (left <= 0.0)
            break;

        pause = 2000 + (long)(rng_next() % 3000);
        if (pause > (long)(left * 1000.0))
            pause = (long)(left * 1000.0);
        if (pause > 0)
            sleep_ms(pause);
    }

    log_line("run complete");
    return 0;
}
