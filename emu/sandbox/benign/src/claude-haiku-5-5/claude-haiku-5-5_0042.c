#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS      120
#define SLEEP_STEP_SEC   5
#define NET_TIMEOUT_MS   1500
#define HTTP_BUF_SIZE    2048
#define READINGS_MAX     4096
#define SAMPLE_COUNT     64
#define VARIATION_SEED   0x5bd9001f6769ULL

static const char *LOG_PATH      = "/tmp/iot_agent.log";
static const char *READINGS_PATH = "/tmp/iot_readings.log";
static const char *READINGS_OLD  = "/tmp/iot_readings.log.1";
static const char *STATE_PATH    = "/tmp/iot_state.dat";
static const char *STATE_TMP     = "/tmp/iot_state.tmp";
static const char *FW_VERSION    = "2.4.1";

static const char *INTERNAL_HOSTS[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };

struct agent_state {
    unsigned long iter;
    uint32_t last_crc;
};

static uint64_t rng_state;

/* xorshift64 PRNG, seeded from the variation seed */
static uint64_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static void log_append(const char *msg)
{
    char ts[32];
    time_t now = time(NULL);
    FILE *f = fopen(LOG_PATH, "a");

    if (f == NULL)
        return;
    strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", localtime(&now));
    fprintf(f, "[%s] %s\n", ts, msg);
    fclose(f);
}

/* CRC-32 (IEEE 802.3), bitwise implementation */
static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= buf[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

/* ---------- sensor / file work ---------- */

static void record_reading(double value)
{
    FILE *f = fopen(READINGS_PATH, "a");

    if (f == NULL)
        return;
    fprintf(f, "%ld %.3f\n", (long)time(NULL), value);
    fclose(f);
}

static void readback_summary(void)
{
    FILE *f = fopen(READINGS_PATH, "r");
    char line[128];
    char msg[96];
    long ts = 0;
    double v = 0.0, sum = 0.0;
    size_t cnt = 0;

    if (f == NULL)
        return;
    while (fgets(line, sizeof line, f) != NULL) {
        if (sscanf(line, "%ld %lf", &ts, &v) == 2) {
            sum += v;
            cnt++;
        }
    }
    fclose(f);

    if (cnt > 0) {
        snprintf(msg, sizeof msg, "readback: n=%lu mean=%.3f",
                 (unsigned long)cnt, sum / (double)cnt);
        log_append(msg);
    }
}

static void rotate_readings(void)
{
    struct stat st;

    if (stat(READINGS_PATH, &st) != 0 || st.st_size < READINGS_MAX)
        return;
    unlink(READINGS_OLD);
    rename(READINGS_PATH, READINGS_OLD);
    log_append("rotated readings log");
}

static void save_state(const struct agent_state *s)
{
    FILE *f = fopen(STATE_TMP, "w");

    if (f == NULL)
        return;
    fprintf(f, "iter=%lu\ncrc=%08lx\n",
            s->iter, (unsigned long)s->last_crc);
    fclose(f);
    rename(STATE_TMP, STATE_PATH);
}

/* Generates samples, then computes mean, variance and a checksum over them */
static void cpu_work(double *samples, size_t n,
                     double *mean_out, double *var_out, uint32_t *crc_out)
{
    double sum = 0.0, sq = 0.0, mean;
    size_t i;

    for (i = 0; i < n; i++) {
        samples[i] = 20.0 + (double)(rng_next() % 10000) / 500.0;
        sum += samples[i];
    }
    mean = sum / (double)n;
    for (i = 0; i < n; i++) {
        double d = samples[i] - mean;
        sq += d * d;
    }
    *mean_out = mean;
    *var_out = sq / (double)n;
    *crc_out = crc32_buf((const unsigned char *)samples, n * sizeof *samples);
}

/* ---------- networking helpers (IPv4, short timeouts) ---------- */

static void set_sock_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = NET_TIMEOUT_MS / 1000;
    tv.tv_usec = (NET_TIMEOUT_MS % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Resolves an IPv4 literal or hostname. DNS is bounded by the resolver config. */
static int resolve_ipv4(const char *host, int port, struct sockaddr_in *sa)
{
    struct addrinfo hints, *res = NULL;

    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons((uint16_t)port);

    if (inet_pton(AF_INET, host, &sa->sin_addr) == 1)
        return 0;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || res == NULL)
        return -1;
    sa->sin_addr = ((struct sockaddr_in *)res->ai_addr)->sin_addr;
    freeaddrinfo(res);
    return 0;
}

/* Non-blocking connect bounded by poll(); returns fd or -1 */
static int tcp_connect_timeout(const struct sockaddr *sa, socklen_t salen, int timeout_ms)
{
    int fd, flags, rc, err = 0;
    socklen_t el = sizeof err;
    struct pollfd pfd;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, salen);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;
        if (poll(&pfd, 1, timeout_ms) <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    set_sock_timeouts(fd);
    return fd;
}

/* Fire-and-forget UDP telemetry datagram */
static void udp_telemetry(const char *ip, int port, const char *payload, size_t len)
{
    struct sockaddr_in sa;
    int fd;

    if (resolve_ipv4(ip, port, &sa) != 0)
        return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    set_sock_timeouts(fd);
    sendto(fd, payload, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/* TCP connection attempt only; no data is sent */
static int tcp_probe(const char *host, int port)
{
    struct sockaddr_in sa;
    int fd;

    if (resolve_ipv4(host, port, &sa) != 0)
        return -1;
    fd = tcp_connect_timeout((struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_MS);
    if (fd < 0)
        return -1;
    close(fd);
    return 0;
}

/* Simple HTTP/1.0 GET. Stores up to cap-1 bytes of the response in body. */
static int http_fetch(const char *host, int port, const char *path,
                      char *body, size_t cap)
{
    struct sockaddr_in sa;
    char req[512];
    char sink[256];
    size_t total = 0;
    ssize_t r;
    int n, fd;

    if (resolve_ipv4(host, port, &sa) != 0)
        return -1;
    fd = tcp_connect_timeout((struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_MS);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/2.4\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n < 0 || (size_t)n >= sizeof req || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    if (body != NULL && cap > 0) {
        while (total + 1 < cap &&
               (r = recv(fd, body + total, cap - 1 - total, 0)) > 0)
            total += (size_t)r;
        body[total] = '\0';
    } else {
        while (recv(fd, sink, sizeof sink, 0) > 0)
            ;
    }

    close(fd);
    return (int)total;
}

/* Downloads only the manifest and compares versions. Nothing is written or installed. */
static void check_firmware_manifest(void)
{
    static char body[HTTP_BUF_SIZE];
    char ver[16] = "";
    char msg[160];
    const char *p;
    int n;

    n = http_fetch("172.50.0.1", 80, "/firmware/manifest.txt", body, sizeof body);
    if (n <= 0) {
        log_append("fw manifest: no response");
        return;
    }

    p = strstr(body, "version=");
    if (p == NULL || sscanf(p, "version=%15s", ver) != 1) {
        log_append("fw manifest: unparsable");
        return;
    }

    snprintf(msg, sizeof msg, "fw manifest crc=%08lx remote=%s local=%s",
             (unsigned long)crc32_buf((const unsigned char *)body, (size_t)n),
             ver, FW_VERSION);
    log_append(msg);

    if (strcmp(ver, FW_VERSION) != 0)
        log_append("fw update available (manifest only, not downloaded)");
}

/* Internal telemetry, TCP probe and HTTP status request */
static void internal_round(unsigned long iter)
{
    static char resp[512];
    char payload[128];
    size_t i;

    for (i = 0; i < sizeof INTERNAL_HOSTS / sizeof INTERNAL_HOSTS[0]; i++) {
        snprintf(payload, sizeof payload,
                 "dev=router-%04lx seq=%lu host=%s ts=%ld",
                 (unsigned long)(rng_next() & 0xFFFF), iter,
                 INTERNAL_HOSTS[i], (long)time(NULL));
        udp_telemetry(INTERNAL_HOSTS[i], 8125, payload, strlen(payload));

        if (tcp_probe(INTERNAL_HOSTS[i], 8080) != 0)
            log_append("tcp 8080: no connection");

        if (iter % 3 == 0)
            http_fetch(INTERNAL_HOSTS[i], 80, "/status", resp, sizeof resp);
    }
}

/* DNS lookup followed by HTTP GET on port 80 */
static void external_round(void)
{
    static char resp[512];
    size_t i;
    int n;

    for (i = 0; i < sizeof EXTERNAL_HOSTS / sizeof EXTERNAL_HOSTS[0]; i++) {
        n = http_fetch(EXTERNAL_HOSTS[i], 80, "/", resp, sizeof resp);
        if (n <= 0)
            log_append("external: unreachable (ignored)");
    }
}

/* ---------- main loop ---------- */

int main(void)
{
    static double samples[SAMPLE_COUNT];
    struct agent_state st;
    time_t start;
    double value, mean, var;
    uint32_t crc;
    long elapsed, remaining;
    char msg[128];

    rng_state = VARIATION_SEED ? VARIATION_SEED : 1;
    memset(&st, 0, sizeof st);
    start = time(NULL);

    log_append("agent start");

    for (;;) {
        elapsed = (long)(time(NULL) - start);
        if (elapsed >= RUN_SECONDS)
            break;

        st.iter++;

        /* Sensor reading and CPU work */
        value = 40.0 + (double)(rng_next() % 2000) / 100.0;
        record_reading(value);
        cpu_work(samples, SAMPLE_COUNT, &mean, &var, &crc);
        st.last_crc = crc;
        snprintf(msg, sizeof msg, "iter=%lu mean=%.3f var=%.3f crc=%08lx",
                 st.iter, mean, var, (unsigned long)crc);
        log_append(msg);

        /* Network activity */
        internal_round(st.iter);
        if (st.iter % 2 == 0)
            external_round();
        if (st.iter % 6 == 0)
            check_firmware_manifest();

        /* File maintenance under /tmp only */
        readback_summary();
        if (st.iter % 4 == 0)
            rotate_readings();
        if (st.iter % 10 == 0)
            unlink(READINGS_OLD);
        save_state(&st);

        /* Sleep until next iteration, never past the run budget */
        remaining = RUN_SECONDS - (long)(time(NULL) - start);
        if (remaining <= 0)
            break;
        sleep((unsigned int)(remaining < SLEEP_STEP_SEC ? remaining : SLEEP_STEP_SEC));
    }

    log_append("agent stop");
    return 0;
}
