/*
 * iot_telemetry.c - sensor logger and periodic telemetry sync for an
 * OpenWrt gateway (musl libc). Runs for a fixed duration, logs simulated
 * readings under /tmp, probes configured endpoints, and syncs a summary.
 *
 * Variation seed: 3fafbfb0b101
 */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdarg.h>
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
#define ITER_SLEEP_SEC   3
#define NET_TIMEOUT_SEC  1
#define SAMPLES          16
#define READ_BUF         256
#define REQ_BUF          1536
#define LOG_ROTATE_BYTES 4096
#define SEED             0x3fafbfb0b101ULL

#define DATA_DIR         "/tmp/iot_telemetry"
#define LOG_PATH         DATA_DIR "/device.log"
#define LOG_ROT_PATH     DATA_DIR "/device.log.1"
#define READINGS_PATH    DATA_DIR "/readings.csv"
#define READINGS_ROT     DATA_DIR "/readings.csv.1"
#define STATE_PATH       DATA_DIR "/state.dat"

#define UDP_PORT         5005
#define TCP_PORT         80
#define HTTP_PORT        80

static const char *const INTERNAL_HOSTS[] = {
    "172.50.0.1", "172.50.0.2", "192.168.1.1"
};
#define N_INTERNAL (sizeof(INTERNAL_HOSTS) / sizeof(INTERNAL_HOSTS[0]))

static const char *const EXTERNAL_HOSTS[] = {
    "www.google.com", "www.bing.com", "example.com"
};
#define N_EXTERNAL (sizeof(EXTERNAL_HOSTS) / sizeof(EXTERNAL_HOSTS[0]))

typedef struct {
    unsigned iter;
    unsigned sent;
    unsigned failed;
    uint32_t last_crc;
} state_t;

static state_t st;
static uint64_t rng_state = SEED;

/* ---------- small PRNG (LCG), deterministic for the given seed ---------- */

static uint32_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static double rng_unit(void)
{
    return rng_next() / 2147483648.0; /* [0, 1) */
}

/* ---------- checksums ---------- */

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

/* ---------- file helpers (all paths are under /tmp) ---------- */

static void ensure_dir(void)
{
    mkdir(DATA_DIR, 0700); /* EEXIST is fine */
}

static int append_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "a");

    if (!f)
        return -1;
    fputs(text, f);
    fclose(f);
    return 0;
}

static void rotate_if_big(const char *path, const char *rot)
{
    struct stat sb;

    if (stat(path, &sb) == 0 && sb.st_size > LOG_ROTATE_BYTES) {
        remove(rot);
        rename(path, rot);
    }
}

static void log_event(const char *fmt, ...)
{
    char msg[READ_BUF];
    char stamp[32];
    char line[READ_BUF + 64];
    va_list ap;
    time_t now = time(NULL);
    struct tm tm;

    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    gmtime_r(&now, &tm);
    strftime(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%SZ", &tm);
    snprintf(line, sizeof(line), "%s %s\n", stamp, msg);
    append_text(LOG_PATH, line);
}

static void save_state(void)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "%u %u %u %08lx\n", st.iter, st.sent, st.failed,
            (unsigned long)st.last_crc);
    fclose(f);
}

static void load_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned long crc = 0;

    if (!f)
        return;
    if (fscanf(f, "%u %u %u %lx", &st.iter, &st.sent, &st.failed, &crc) == 4)
        st.last_crc = (uint32_t)crc;
    fclose(f);
}

/* ---------- sensor simulation and statistics ---------- */

static void take_readings(unsigned iter, char *summary, size_t sumlen)
{
    double vals[SAMPLES];
    double sum = 0.0, mad = 0.0, mn = 1e9, mx = -1e9, mean;
    char line[READ_BUF];
    uint32_t crc;
    int i;

    for (i = 0; i < SAMPLES; i++) {
        vals[i] = 20.0 + 5.0 * rng_unit() + (double)i * 0.01;
        sum += vals[i];
        if (vals[i] < mn)
            mn = vals[i];
        if (vals[i] > mx)
            mx = vals[i];
    }
    mean = sum / SAMPLES;

    for (i = 0; i < SAMPLES; i++) {
        double d = vals[i] - mean;

        mad += (d < 0) ? -d : d;
    }
    mad /= SAMPLES;

    snprintf(line, sizeof(line), "%u,%.3f,%.3f,%.3f,%.3f\n",
             iter, mean, mn, mx, mad);
    append_text(READINGS_PATH, line);

    crc = crc32_buf((const unsigned char *)line, strlen(line));
    st.last_crc = crc;
    snprintf(summary, sumlen, "iter=%u mean=%.3f mad=%.3f crc=%08lx\n",
             iter, mean, mad, (unsigned long)crc);
}

/* ---------- networking with bounded timeouts ---------- */

static void set_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static int connect_with_timeout(int fd, const struct sockaddr *sa,
                                socklen_t len, int sec)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t elen = sizeof(err);

        tv.tv_sec = sec;
        tv.tv_usec = 0;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);

        if (select(fd + 1, NULL, &wfds, NULL, &tv) == 1 &&
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) == 0 &&
            err == 0) {
            rc = 0;
        } else {
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

static int send_all(int fd, const char *buf, size_t len)
{
    size_t off = 0;

    while (off < len) {
        ssize_t w = send(fd, buf + off, len - off, 0);

        if (w <= 0)
            return -1;
        off += (size_t)w;
    }
    return 0;
}

static int resolve_ipv4(const char *host, uint16_t port, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, NULL, &hints, &res) != 0 || res == NULL)
        return -1;

    memset(out, 0, sizeof(*out));
    memcpy(out, res->ai_addr, sizeof(struct sockaddr_in));
    out->sin_port = htons(port);
    freeaddrinfo(res);
    return 0;
}

static void send_udp(const struct sockaddr_in *dst, const char *payload, size_t len)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;
    set_timeouts(fd);
    sendto(fd, payload, len, 0, (const struct sockaddr *)dst, sizeof(*dst));
    close(fd);
}

static int tcp_probe(const struct sockaddr_in *dst)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int rc;

    if (fd < 0)
        return -1;
    set_timeouts(fd);
    rc = connect_with_timeout(fd, (const struct sockaddr *)dst,
                              sizeof(*dst), NET_TIMEOUT_SEC);
    close(fd);
    return rc;
}

/*
 * Sends one HTTP/1.0 request and copies the response status line into
 * status. Returns 0 if a response was received, -1 otherwise.
 */
static int http_request(const struct sockaddr_in *dst, const char *host,
                        const char *method, const char *path,
                        const char *body, char *status, size_t statlen)
{
    char req[REQ_BUF];
    char resp[READ_BUF];
    size_t body_len = body ? strlen(body) : 0;
    int n, fd, rc = -1;
    ssize_t got;
    char *eol;

    n = snprintf(req, sizeof(req),
                 "%s %s HTTP/1.0\r\nHost: %s\r\n"
                 "User-Agent: iot-telemetry/1.0\r\n"
                 "Connection: close\r\n"
                 "Content-Type: text/plain\r\n"
                 "Content-Length: %lu\r\n\r\n%s",
                 method, path, host, (unsigned long)body_len,
                 body ? body : "");
    if (n < 0 || (size_t)n >= sizeof(req))
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_timeouts(fd);

    if (connect_with_timeout(fd, (const struct sockaddr *)dst,
                             sizeof(*dst), NET_TIMEOUT_SEC) == 0 &&
        send_all(fd, req, (size_t)n) == 0) {
        got = recv(fd, resp, sizeof(resp) - 1, 0);
        if (got > 0) {
            resp[got] = '\0';
            eol = strstr(resp, "\r\n");
            if (eol)
                *eol = '\0';
            if (status && statlen)
                snprintf(status, statlen, "%s", resp);
            rc = 0;
        }
    }

    close(fd);
    return rc;
}

static void account(int ok)
{
    if (ok)
        st.sent++;
    else
        st.failed++;
}

/* ---------- periodic network activity ---------- */

static void probe_internal(const char *ip, unsigned seq)
{
    struct sockaddr_in dst;
    char payload[128];
    char status[128] = {0};
    time_t now = time(NULL);

    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    if (inet_pton(AF_INET, ip, &dst.sin_addr) != 1) {
        account(0);
        return;
    }

    dst.sin_port = htons(UDP_PORT);
    snprintf(payload, sizeof(payload), "dev=gw01 seq=%u t=%ld\n",
             seq, (long)now);
    send_udp(&dst, payload, strlen(payload));
    account(1);

    dst.sin_port = htons(TCP_PORT);
    account(tcp_probe(&dst) == 0);

    dst.sin_port = htons(HTTP_PORT);
    account(http_request(&dst, ip, "GET", "/status", NULL,
                         status, sizeof(status)) == 0);
    if (status[0])
        log_event("internal %s status=%s", ip, status);
}

static void probe_external(void)
{
    size_t i;

    for (i = 0; i < N_EXTERNAL; i++) {
        struct sockaddr_in dst;
        char status[128] = {0};
        int ok = 0;

        if (resolve_ipv4(EXTERNAL_HOSTS[i], HTTP_PORT, &dst) == 0)
            ok = http_request(&dst, EXTERNAL_HOSTS[i], "GET", "/", NULL,
                              status, sizeof(status)) == 0;
        account(ok);
        log_event("external %s resolved_ok=%d status=%s",
                  EXTERNAL_HOSTS[i], ok, status[0] ? status : "none");
    }
}

static void sync_summary(void)
{
    struct sockaddr_in dst;
    char body[READ_BUF];
    char status[128] = {0};
    int ok;

    snprintf(body, sizeof(body),
             "device=gw01 sent=%u failed=%u crc=%08lx\n",
             st.sent, st.failed, (unsigned long)st.last_crc);

    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(HTTP_PORT);
    if (inet_pton(AF_INET, "172.50.0.2", &dst.sin_addr) != 1)
        return;

    ok = http_request(&dst, "172.50.0.2", "POST", "/api/telemetry/sync",
                      body, status, sizeof(status)) == 0;
    account(ok);
    log_event("sync ok=%d status=%s", ok, status[0] ? status : "none");
}

/* ---------- main ---------- */

int main(void)
{
    time_t start = time(NULL);
    unsigned iter;
    size_t i;
    char summary[READ_BUF];

    signal(SIGPIPE, SIG_IGN);
    ensure_dir();
    load_state();

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        st.iter++;
        iter = st.iter;

        rotate_if_big(LOG_PATH, LOG_ROT_PATH);
        rotate_if_big(READINGS_PATH, READINGS_ROT);

        take_readings(iter, summary, sizeof(summary));
        log_event("readings iter=%u %s", iter, summary);

        for (i = 0; i < N_INTERNAL; i++)
            probe_internal(INTERNAL_HOSTS[i], iter);

        if (iter % 4 == 0)
            probe_external();

        if (iter % 5 == 0)
            sync_summary();

        /* Persist state and read it back to confirm the write. */
        save_state();
        load_state();

        sleep(ITER_SLEEP_SEC);
    }

    log_event("run complete iter=%u sent=%u failed=%u",
              st.iter, st.sent, st.failed);
    save_state();
    return 0;
}
