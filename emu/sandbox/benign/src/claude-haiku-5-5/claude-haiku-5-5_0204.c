#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS        120
#define CONNECT_TIMEOUT_MS 1000
#define IO_TIMEOUT_MS      800
#define COAP_PORT          5683
#define HTTP_PORT          80
#define LOG_PATH           "/tmp/gw_telemetry.log"
#define LOG_BACKUP_PATH    "/tmp/gw_telemetry.log.1"
#define STATE_PATH         "/tmp/gw_state.dat"
#define STATE_TMP_PATH     "/tmp/gw_state.dat.tmp"
#define LOG_MAX_BYTES      4096L
#define HTTP_RECV_LIMIT    65536L
#define READING_COUNT      16
#define CHILD_COUNT        3
#define EXT_COUNT          3

static const char *child_devices[CHILD_COUNT] = {
    "172.50.0.1", "172.50.0.2", "192.168.1.1"
};

static const char *external_hosts[EXT_COUNT] = {
    "www.google.com", "www.bing.com", "example.com"
};

static uint64_t rng_state = 0x4976d37ef5b8ULL;

static uint32_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static long long now_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000L;
}

static void sleep_ms(long ms)
{
    struct timespec req;

    if (ms <= 0)
        return;
    req.tv_sec = ms / 1000;
    req.tv_nsec = (ms % 1000) * 1000000L;
    while (nanosleep(&req, &req) == -1 && errno == EINTR) {
    }
}

static uint16_t crc16_ccitt(const unsigned char *data, size_t len)
{
    uint16_t crc = 0xFFFF;
    size_t i;
    int b;

    for (i = 0; i < len; i++) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (b = 0; b < 8; b++) {
            if (crc & 0x8000)
                crc = (uint16_t)((crc << 1) ^ 0x1021);
            else
                crc = (uint16_t)(crc << 1);
        }
    }
    return crc;
}

typedef struct {
    double mean;
    double variance;
    double min;
    double max;
} stats_t;

static stats_t compute_stats(const double *v, size_t n)
{
    stats_t s;
    double sum = 0.0, var = 0.0;
    size_t i;

    s.min = v[0];
    s.max = v[0];
    for (i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < s.min)
            s.min = v[i];
        if (v[i] > s.max)
            s.max = v[i];
    }
    s.mean = sum / (double)n;
    for (i = 0; i < n; i++) {
        double d = v[i] - s.mean;
        var += d * d;
    }
    s.variance = var / (double)n;
    return s;
}

/* Parse dotted-quad IPv4 text into a sockaddr_in. */
static int ipv4_from_text(const char *ip, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    if (inet_pton(AF_INET, ip, &sa->sin_addr) != 1)
        return -1;
    return 0;
}

/* Non-blocking connect bounded by timeout_ms. Returns 0 on success. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int timeout_ms)
{
    int flags, err = 0;
    socklen_t elen = sizeof err;
    struct pollfd pfd;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    if (connect(fd, sa, len) == 0)
        return 0;
    if (errno != EINPROGRESS)
        return -1;

    pfd.fd = fd;
    pfd.events = POLLOUT;
    pfd.revents = 0;
    if (poll(&pfd, 1, timeout_ms) <= 0)
        return -1;
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0)
        return -1;
    return 0;
}

/* Send a minimal CoAP CON GET /status to a child device over UDP. */
static int coap_status_poll(const char *ip, uint16_t mid, int *reply_code)
{
    unsigned char msg[16];
    unsigned char rbuf[64];
    struct sockaddr_in sa;
    struct pollfd pfd;
    ssize_t n;
    int fd, rc = -1;

    *reply_code = -1;
    if (ipv4_from_text(ip, &sa) < 0)
        return -1;
    sa.sin_port = htons(COAP_PORT);

    msg[0] = 0x40;                       /* ver=1, type=CON, TKL=0 */
    msg[1] = 0x01;                       /* code 0.01 GET */
    msg[2] = (unsigned char)(mid >> 8);
    msg[3] = (unsigned char)(mid & 0xFF);
    msg[4] = 0xB6;                       /* option delta 11 (Uri-Path), len 6 */
    memcpy(msg + 5, "status", 6);

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;

    if (sendto(fd, msg, 11, 0, (struct sockaddr *)&sa, sizeof sa) == 11) {
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        if (poll(&pfd, 1, IO_TIMEOUT_MS) > 0 && (pfd.revents & POLLIN)) {
            n = recv(fd, rbuf, sizeof rbuf, 0);
            if (n >= 4)
                *reply_code = rbuf[1];
        }
        rc = 0;
    }
    close(fd);
    return rc;
}

static int tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    int fd, rc;

    if (ipv4_from_text(ip, &sa) < 0)
        return -1;
    sa.sin_port = htons(port);

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    rc = connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT_MS);
    close(fd);
    return rc;
}

/* Simple HTTP/1.0 GET. Returns bytes received or -1; *status is HTTP code or -1. */
static long http_get(const struct sockaddr_in *base, const char *host,
                     const char *path, int *status)
{
    struct sockaddr_in sa = *base;
    char req[512], buf[1024];
    struct pollfd pfd;
    long total = 0;
    long long deadline;
    int fd, n, pr;
    ssize_t r;

    *status = -1;
    sa.sin_port = htons(HTTP_PORT);

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    if (connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT_MS) < 0) {
        close(fd);
        return -1;
    }

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: gw-poller/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n < 0 || (size_t)n >= sizeof req || send(fd, req, (size_t)n, 0) != (ssize_t)n) {
        close(fd);
        return -1;
    }

    deadline = now_ms() + 4LL * IO_TIMEOUT_MS;
    while (total < HTTP_RECV_LIMIT) {
        long long left = deadline - now_ms();
        if (left <= 0)
            break;
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        pr = poll(&pfd, 1, (int)left);
        if (pr <= 0)
            break;
        r = recv(fd, buf, sizeof buf, 0);
        if (r <= 0)
            break;
        if (total == 0 && r >= 12 && memcmp(buf, "HTTP/1.", 7) == 0)
            *status = (buf[9] - '0') * 100 + (buf[10] - '0') * 10 + (buf[11] - '0');
        total += (long)r;
    }
    close(fd);
    return total;
}

static int resolve_ipv4(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, NULL, &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;
    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

static long file_size(const char *path)
{
    struct stat st;

    if (stat(path, &st) != 0)
        return 0;
    return (long)st.st_size;
}

static void append_line(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");

    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

static void rotate_log_if_needed(void)
{
    if (file_size(LOG_PATH) > LOG_MAX_BYTES)
        rename(LOG_PATH, LOG_BACKUP_PATH);
}

/* Read the tail of the log back and checksum it. */
static uint16_t read_back_checksum(size_t *lines)
{
    static unsigned char buf[LOG_MAX_BYTES + 1];
    FILE *f;
    size_t n, i;

    *lines = 0;
    f = fopen(LOG_PATH, "r");
    if (!f)
        return 0;
    n = fread(buf, 1, LOG_MAX_BYTES, f);
    fclose(f);

    for (i = 0; i < n; i++) {
        if (buf[i] == '\n')
            (*lines)++;
    }
    return crc16_ccitt(buf, n);
}

static unsigned long load_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned long it = 0;

    if (!f)
        return 0;
    if (fscanf(f, "iteration=%lu", &it) != 1)
        it = 0;
    fclose(f);
    return it;
}

static void save_state(unsigned long iter, uint16_t crc)
{
    FILE *f = fopen(STATE_TMP_PATH, "w");

    if (!f)
        return;
    fprintf(f, "iteration=%lu\nlog_crc=%04x\n", iter, (unsigned)crc);
    fclose(f);
    rename(STATE_TMP_PATH, STATE_PATH);
}

int main(void)
{
    const long long deadline = now_ms() + RUN_SECONDS * 1000LL;
    unsigned long iter;
    double readings[READING_COUNT];
    int child_reply[CHILD_COUNT];
    stats_t st;
    struct sockaddr_in dst;
    size_t lines = 0;
    uint16_t log_crc = 0;
    uint16_t data_crc;
    char line[256];
    int i, k, status, reply;
    long long t0 = now_ms();

    signal(SIGPIPE, SIG_IGN);
    iter = load_state();

    while (now_ms() < deadline) {
        iter++;

        /* 1. Poll child devices: CoAP-like UDP, TCP attempt, HTTP GET. */
        for (i = 0; i < CHILD_COUNT && now_ms() < deadline; i++) {
            reply = -1;
            coap_status_poll(child_devices[i], (uint16_t)(iter * 7 + i), &reply);
            child_reply[i] = reply;

            tcp_probe(child_devices[i], HTTP_PORT);

            if (ipv4_from_text(child_devices[i], &dst) == 0)
                http_get(&dst, child_devices[i], "/status", &status);
        }

        /* 2. Resolve and fetch external hosts, a few at a time. */
        if (iter % 3 == 1) {
            for (i = 0; i < EXT_COUNT && now_ms() < deadline; i++) {
                if (resolve_ipv4(external_hosts[i], &dst) == 0)
                    http_get(&dst, external_hosts[i], "/", &status);
            }
        }

        /* 3. CPU work: simulated readings, statistics and checksums. */
        for (k = 0; k < READING_COUNT; k++) {
            readings[k] = 18.0 + (double)(rng_next() % 1500) / 100.0;
            if (k < CHILD_COUNT && child_reply[k] >= 0)
                readings[k] += child_reply[k] * 0.1;
        }
        st = compute_stats(readings, READING_COUNT);
        data_crc = crc16_ccitt((const unsigned char *)readings, sizeof readings);

        /* 4. Disk activity under /tmp. */
        snprintf(line, sizeof line,
                 "iter=%lu t=%lld mean=%.2f var=%.3f min=%.2f max=%.2f crc=%04x\n",
                 iter, (now_ms() - t0) / 1000LL,
                 st.mean, st.variance, st.min, st.max, (unsigned)data_crc);
        append_line(line);
        rotate_log_if_needed();
        log_crc = read_back_checksum(&lines);
        if (iter % 10 == 0)
            remove(LOG_BACKUP_PATH);
        save_state(iter, log_crc);

        /* 5. Sleep between iterations, never past the deadline. */
        {
            long long left = deadline - now_ms();
            long nap = 2000 + (long)(rng_next() % 2000);

            if (left < nap)
                nap = (long)left;
            sleep_ms(nap);
        }
    }

    return 0;
}
