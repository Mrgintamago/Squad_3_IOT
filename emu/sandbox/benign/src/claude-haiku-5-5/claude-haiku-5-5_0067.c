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
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS      120
#define LOOP_SLEEP_SEC   5
#define SAMPLES          64
#define NET_TIMEOUT_MS   2000
#define IO_TIMEOUT_SEC   3
#define TELEMETRY_PORT   9999
#define LOG_DIR          "/tmp/iot_telemetry"
#define LOG_FILE         LOG_DIR "/readings.log"
#define LOG_BACKUP       LOG_DIR "/readings.log.old"
#define STATE_FILE       LOG_DIR "/state.dat"
#define LOG_ROTATE_BYTES 8192
#define SEED             0x07c514e10d53ULL

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static uint64_t rng_state;

struct stats {
    double mean;
    double min;
    double max;
    double var;
    int count;
};

struct state {
    unsigned iter;
    uint32_t last_crc;
};

/* xorshift64 PRNG */
static uint64_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 11) / (double)(1ULL << 53);
}

static uint32_t crc32_update(uint32_t crc, const unsigned char *buf, size_t len)
{
    crc = ~crc;
    for (size_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int k = 0; k < 8; k++)
            crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    return ~crc;
}

static uint16_t fletcher16(const unsigned char *buf, size_t len)
{
    uint16_t s1 = 0, s2 = 0;
    for (size_t i = 0; i < len; i++) {
        s1 = (uint16_t)((s1 + buf[i]) % 255);
        s2 = (uint16_t)((s2 + s1) % 255);
    }
    return (uint16_t)((s2 << 8) | s1);
}

static double now_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

/* Builds one "iter=N;t,h;t,h;..." batch of simulated sensor readings. */
static int make_batch(char *out, size_t outsz, unsigned iter)
{
    int off = snprintf(out, outsz, "iter=%u;", iter);
    for (int i = 0; i < SAMPLES && off > 0 && (size_t)off < outsz; i++) {
        double temp = 18.0 + 12.0 * rng_unit();
        double hum  = 40.0 + 30.0 * rng_unit();
        int n = snprintf(out + off, outsz - (size_t)off, "%.2f,%.2f;", temp, hum);
        if (n < 0 || (size_t)(off + n) >= outsz)
            break;
        off += n;
    }
    return off;
}

/* Parses the temperature field of each sample and computes simple statistics. */
static void compute_stats(const char *batch, struct stats *st)
{
    double sum = 0.0, sumsq = 0.0;
    const char *p = strchr(batch, ';');

    st->min = 1e9;
    st->max = -1e9;
    st->count = 0;

    while (p) {
        char *end;
        double t = strtod(p + 1, &end);
        if (end == p + 1)
            break;
        sum += t;
        sumsq += t * t;
        if (t < st->min) st->min = t;
        if (t > st->max) st->max = t;
        st->count++;
        p = strchr(end, ';');
    }

    if (st->count > 0) {
        st->mean = sum / st->count;
        st->var = sumsq / st->count - st->mean * st->mean;
    } else {
        st->mean = st->var = 0.0;
        st->min = st->max = 0.0;
    }
}

/* Non-blocking connect with a timeout. Returns a blocking fd or -1. */
static int connect_timeout(const struct sockaddr *sa, socklen_t len, int timeout_ms)
{
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        fd_set wset;
        FD_ZERO(&wset);
        FD_SET(fd, &wset);
        struct timeval tv = { timeout_ms / 1000, (timeout_ms % 1000) * 1000 };

        rc = select(fd + 1, NULL, &wset, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }

        int err = 0;
        socklen_t el = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

static void set_io_timeouts(int fd, int sec)
{
    struct timeval tv = { sec, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Sends a minimal HTTP/1.0 GET and returns the status code, or -1. */
static int http_get(int fd, const char *host, const char *path)
{
    char req[512];
    char resp[512];

    int n = snprintf(req, sizeof req,
        "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
        "Connection: close\r\n\r\n",
        path, host);
    if (n <= 0 || (size_t)n >= sizeof req)
        return -1;
    if (send(fd, req, (size_t)n, 0) != n)
        return -1;

    ssize_t got = recv(fd, resp, sizeof resp - 1, 0);
    if (got <= 0)
        return -1;
    resp[got] = '\0';

    if (strncmp(resp, "HTTP/", 5) != 0)
        return -1;
    const char *sp = strchr(resp, ' ');
    return sp ? atoi(sp + 1) : -1;
}

/* Connects to an IPv4 endpoint, runs an HTTP GET, and returns the status code or -1. */
static int tcp_probe(const char *ip, int port, const char *host_hdr, const char *path)
{
    struct sockaddr_in dst;
    memset(&dst, 0, sizeof dst);
    dst.sin_family = AF_INET;
    dst.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &dst.sin_addr) != 1)
        return -1;

    int fd = connect_timeout((struct sockaddr *)&dst, sizeof dst, NET_TIMEOUT_MS);
    if (fd < 0)
        return -1;

    set_io_timeouts(fd, IO_TIMEOUT_SEC);
    int code = http_get(fd, host_hdr, path);
    close(fd);
    return code;
}

/* Resolves an external host, then performs an HTTP GET on port 80. */
static int resolve_and_get(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *ai;
    int code = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        int fd = connect_timeout(ai->ai_addr, ai->ai_addrlen, NET_TIMEOUT_MS);
        if (fd < 0)
            continue;
        set_io_timeouts(fd, IO_TIMEOUT_SEC);
        code = http_get(fd, host, "/");
        close(fd);
        break;
    }

    freeaddrinfo(res);
    return code;
}

/* Fire-and-forget UDP telemetry datagram. */
static void send_udp(int fd, const char *ip, const char *payload)
{
    struct sockaddr_in dst;
    memset(&dst, 0, sizeof dst);
    dst.sin_family = AF_INET;
    dst.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &dst.sin_addr) != 1)
        return;
    sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&dst, sizeof dst);
}

static void append_log(const char *line)
{
    FILE *f = fopen(LOG_FILE, "a");
    if (!f)
        return;
    fputs(line, f);
    fputc('\n', f);
    fclose(f);
}

static long count_log_lines(void)
{
    FILE *f = fopen(LOG_FILE, "r");
    char buf[1024];
    long n = 0;

    if (!f)
        return 0;
    while (fgets(buf, sizeof buf, f))
        n++;
    fclose(f);
    return n;
}

static void rotate_log_if_needed(void)
{
    struct stat sb;
    if (stat(LOG_FILE, &sb) != 0 || sb.st_size < LOG_ROTATE_BYTES)
        return;
    remove(LOG_BACKUP);
    rename(LOG_FILE, LOG_BACKUP);
}

static void load_state(struct state *st)
{
    FILE *f = fopen(STATE_FILE, "r");
    unsigned long crc = 0;

    st->iter = 0;
    st->last_crc = 0;
    if (!f)
        return;
    if (fscanf(f, "%u %lx", &st->iter, &crc) == 2)
        st->last_crc = (uint32_t)crc;
    fclose(f);
}

static void save_state(const struct state *st)
{
    FILE *f = fopen(STATE_FILE, "w");
    if (!f)
        return;
    fprintf(f, "%u %08lx\n", st->iter, (unsigned long)st->last_crc);
    fclose(f);
}

static void log_probe(const char *tag, int code)
{
    char line[160];
    snprintf(line, sizeof line, "probe %s status=%d", tag, code);
    append_log(line);
}

int main(void)
{
    struct state st;
    struct stats sts;
    char batch[4096];
    char line[1024];
    double deadline = now_sec() + RUN_SECONDS;
    int udp_fd;

    signal(SIGPIPE, SIG_IGN);
    mkdir(LOG_DIR, 0755);

    load_state(&st);
    rng_state = SEED ^ ((uint64_t)st.iter << 32) ^ 0x9E3779B97F4A7C15ULL;
    if (rng_state == 0)
        rng_state = SEED;

    udp_fd = socket(AF_INET, SOCK_DGRAM, 0);

    while (now_sec() < deadline) {
        st.iter++;
        rotate_log_if_needed();

        /* Sensor batch, checksums, and statistics */
        int blen = make_batch(batch, sizeof batch, st.iter);
        uint32_t crc = crc32_update(0, (const unsigned char *)batch, (size_t)blen);
        uint16_t f16 = fletcher16((const unsigned char *)batch, (size_t)blen);
        compute_stats(batch, &sts);
        st.last_crc = crc;

        append_log(batch);
        snprintf(line, sizeof line,
                 "iter=%u crc=%08lx fl16=%04x n=%d mean=%.2f min=%.2f max=%.2f var=%.4f lines=%ld",
                 st.iter, (unsigned long)crc, (unsigned)f16, sts.count,
                 sts.mean, sts.min, sts.max, sts.var, count_log_lines());
        append_log(line);

        /* UDP telemetry to internal addresses */
        if (udp_fd >= 0) {
            char payload[160];
            snprintf(payload, sizeof payload,
                     "dev=ow-sensor-07 seq=%u crc=%08lx fl=%04x mean=%.2f\n",
                     st.iter, (unsigned long)crc, (unsigned)f16, sts.mean);
            for (size_t i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++)
                send_udp(udp_fd, internal_hosts[i], payload);
        }

        /* TCP connection attempts and simple HTTP requests to internal addresses */
        log_probe("172.50.0.1:8080", tcp_probe("172.50.0.1", 8080, "172.50.0.1", "/telemetry"));
        log_probe("172.50.0.2:8080", tcp_probe("172.50.0.2", 8080, "172.50.0.2", "/telemetry"));
        log_probe("192.168.1.1:80", tcp_probe("192.168.1.1", 80, "192.168.1.1", "/status"));

        /* DNS lookup and HTTP GET to external hosts */
        for (size_t i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
            if (now_sec() >= deadline)
                break;
            log_probe(external_hosts[i], resolve_and_get(external_hosts[i]));
        }

        save_state(&st);

        /* Sleep between iterations, never past the deadline */
        double remain = deadline - now_sec();
        if (remain <= 0)
            break;
        double s = remain < LOOP_SLEEP_SEC ? remain : LOOP_SLEEP_SEC;
        struct timespec ts;
        ts.tv_sec = (time_t)s;
        ts.tv_nsec = (long)((s - (double)(time_t)s) * 1e9);
        nanosleep(&ts, NULL);
    }

    if (udp_fd >= 0)
        close(udp_fd);

    remove(LOG_BACKUP);
    save_state(&st);
    return 0;
}
