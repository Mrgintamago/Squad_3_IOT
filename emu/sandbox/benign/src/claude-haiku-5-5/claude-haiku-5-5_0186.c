/*
 * telemetry_agent.c - OpenWrt sensor telemetry and log maintenance task.
 */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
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

#define RUN_SECONDS         120
#define TICK_SECONDS        2
#define TELEMETRY_DIR       "/tmp/telemetry"
#define LOG_FILE            TELEMETRY_DIR "/device.log"
#define READINGS_FILE       TELEMETRY_DIR "/readings.csv"
#define STATE_FILE          TELEMETRY_DIR "/state.dat"
#define LOG_MAX_BYTES       2048L
#define READINGS_MAX_BYTES  4096L
#define ROTATE_MAX_AGE      40
#define ROTATE_KEEP         3
#define SAMPLES_PER_TICK    32
#define NET_TIMEOUT_MS      1500
#define UDP_TELEMETRY_PORT  5514
#define SEED_VALUE          0x6d0b13bc5f9dULL

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static uint64_t rng_state = SEED_VALUE;
static uint32_t last_crc = 0;

static uint64_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 11) * (1.0 / 9007199254740992.0);
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = (c & 1u) ? (c >> 1) ^ 0xEDB88320u : c >> 1;
    }
    return ~c;
}

static void append_file(const char *path, const char *data)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0)
        return;
    if (write(fd, data, strlen(data)) < 0) {
        /* best effort */
    }
    close(fd);
}

/* Rotates path -> path.1 -> path.2 ..., dropping the oldest. Only touches /tmp. */
static void rotate_file(const char *path, long max_bytes, int max_age)
{
    struct stat st;
    char older[300], newer[300];
    time_t now = time(NULL);

    if (stat(path, &st) != 0)
        return;
    if (st.st_size < max_bytes && (now - st.st_mtime) < max_age)
        return;

    snprintf(older, sizeof older, "%s.%d", path, ROTATE_KEEP);
    unlink(older);
    for (int i = ROTATE_KEEP - 1; i >= 1; i--) {
        snprintf(older, sizeof older, "%s.%d", path, i);
        snprintf(newer, sizeof newer, "%s.%d", path, i + 1);
        rename(older, newer);
    }
    snprintf(newer, sizeof newer, "%s.1", path);
    rename(path, newer);
}

static void log_msg(const char *fmt, ...)
{
    char body[256], line[320];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(body, sizeof body, fmt, ap);
    va_end(ap);

    snprintf(line, sizeof line, "[%ld] %s\n", (long)time(NULL), body);
    rotate_file(LOG_FILE, LOG_MAX_BYTES, ROTATE_MAX_AGE);
    append_file(LOG_FILE, line);
}

static void ensure_dir(void)
{
    mkdir(TELEMETRY_DIR, 0755); /* EEXIST is fine */
}

static void load_state(uint32_t *iter, uint32_t *crc)
{
    FILE *f = fopen(STATE_FILE, "r");
    unsigned it = 0, cr = 0;

    if (!f)
        return;
    if (fscanf(f, "iter=%u crc=%x", &it, &cr) == 2) {
        *iter = it;
        *crc = cr;
    }
    fclose(f);
}

static void save_state(uint32_t iter, uint32_t crc)
{
    FILE *f = fopen(STATE_FILE, "w");

    if (!f)
        return;
    fprintf(f, "iter=%u crc=%08x\n", iter, crc);
    fclose(f);
}

static void sample_and_store(uint32_t iter)
{
    double v[SAMPLES_PER_TICK];
    double sum = 0.0, mn = 1e9, mx = -1e9, var = 0.0;
    char line[160];

    for (int i = 0; i < SAMPLES_PER_TICK; i++) {
        v[i] = 18.0 + 12.0 * rng_unit();
        sum += v[i];
        if (v[i] < mn)
            mn = v[i];
        if (v[i] > mx)
            mx = v[i];
    }

    double mean = sum / SAMPLES_PER_TICK;
    for (int i = 0; i < SAMPLES_PER_TICK; i++) {
        double d = v[i] - mean;
        var += d * d;
    }
    var /= SAMPLES_PER_TICK;

    snprintf(line, sizeof line, "%u,%.3f,%.3f,%.3f,%.3f\n", iter, mean, var, mn, mx);
    last_crc = crc32_buf((const unsigned char *)line, strlen(line));
    append_file(READINGS_FILE, line);
}

static void read_back_last_reading(void)
{
    FILE *f = fopen(READINGS_FILE, "r");
    char line[160], last[160];
    unsigned it = 0;
    double mean = 0.0;

    if (!f)
        return;

    last[0] = '\0';
    while (fgets(line, sizeof line, f))
        snprintf(last, sizeof last, "%s", line);
    fclose(f);

    if (last[0] && sscanf(last, "%u,%lf", &it, &mean) == 2)
        log_msg("readback iter=%u mean=%.3f crc=%08x", it, mean, last_crc);
}

/* Non-blocking connect bounded by timeout_ms. Returns a blocking socket or -1. */
static int connect_timeout(const char *host, const char *port, int timeout_ms)
{
    struct addrinfo hints, *res = NULL, *ai;
    struct timeval tv;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai != NULL && fd < 0; ai = ai->ai_next) {
        int s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        int ok = 0;
        int fl;
        int rc;

        if (s < 0)
            continue;

        fl = fcntl(s, F_GETFL, 0);
        fcntl(s, F_SETFL, fl | O_NONBLOCK);

        rc = connect(s, ai->ai_addr, ai->ai_addrlen);
        if (rc == 0) {
            ok = 1;
        } else if (errno == EINPROGRESS) {
            fd_set wfds;
            FD_ZERO(&wfds);
            FD_SET(s, &wfds);
            tv.tv_sec = timeout_ms / 1000;
            tv.tv_usec = (timeout_ms % 1000) * 1000;
            if (select(s + 1, NULL, &wfds, NULL, &tv) > 0) {
                int err = 0;
                socklen_t elen = sizeof err;
                if (getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &elen) == 0 && err == 0)
                    ok = 1;
            }
        }

        if (ok) {
            fcntl(s, F_SETFL, fl); /* back to blocking; SO_*TIMEO bounds I/O */
            fd = s;
        } else {
            close(s);
        }
    }
    freeaddrinfo(res);

    if (fd >= 0) {
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    }
    return fd;
}

static void tcp_probe(const char *host, const char *port)
{
    int fd = connect_timeout(host, port, NET_TIMEOUT_MS);

    if (fd >= 0) {
        close(fd);
        log_msg("tcp ok %s:%s", host, port);
    }
}

static void udp_send(const char *ip, unsigned short port, const char *payload)
{
    struct sockaddr_in sa;
    int s = socket(AF_INET, SOCK_DGRAM, 0);

    if (s < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        (void)sendto(s, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);

    close(s);
}

static int http_get(const char *host, const char *path)
{
    char req[384], resp[256];
    ssize_t n;
    int code = -1;
    int fd = connect_timeout(host, "80", NET_TIMEOUT_MS);

    if (fd < 0)
        return -1;

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: telemetry-agent/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);

    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    n = recv(fd, resp, sizeof resp - 1, 0);
    close(fd);
    if (n < 12)
        return -1;

    resp[n] = '\0';
    if (sscanf(resp, "HTTP/%*d.%*d %d", &code) != 1)
        return -1;
    return code;
}

static int resolve_ipv4(const char *host, char *out, size_t outlen)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || res == NULL)
        return -1;

    sin = (struct sockaddr_in *)res->ai_addr;
    if (inet_ntop(AF_INET, &sin->sin_addr, out, (socklen_t)outlen) == NULL) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

static void network_round(uint32_t iter)
{
    char payload[96];
    size_t n_int = sizeof internal_hosts / sizeof internal_hosts[0];
    size_t n_ext = sizeof external_hosts / sizeof external_hosts[0];

    for (size_t i = 0; i < n_int; i++) {
        snprintf(payload, sizeof payload, "telemetry iter=%u node=%zu crc=%08x\n",
                 iter, i, last_crc);
        udp_send(internal_hosts[i], UDP_TELEMETRY_PORT, payload);
        tcp_probe(internal_hosts[i], "80");

        if (iter % 2 == 0) {
            int code = http_get(internal_hosts[i], "/status");
            if (code > 0)
                log_msg("internal http %s code=%d", internal_hosts[i], code);
        }
    }

    if (iter % 3 == 0) {
        for (size_t j = 0; j < n_ext; j++) {
            char ip[INET_ADDRSTRLEN];
            if (resolve_ipv4(external_hosts[j], ip, sizeof ip) == 0) {
                int code = http_get(external_hosts[j], "/");
                if (code > 0)
                    log_msg("external %s (%s) code=%d", external_hosts[j], ip, code);
            }
        }
    }
}

int main(void)
{
    uint32_t iter = 0;
    uint32_t saved_crc = 0;
    time_t start = time(NULL);
    long elapsed;

    ensure_dir();
    load_state(&iter, &saved_crc);
    last_crc = saved_crc;
    log_msg("agent start seed=%012llx resume_iter=%u",
            (unsigned long long)SEED_VALUE, iter);

    for (;;) {
        long remaining;

        elapsed = (long)difftime(time(NULL), start);
        if (elapsed >= RUN_SECONDS)
            break;

        iter++;
        sample_and_store(iter);
        read_back_last_reading();
        network_round(iter);
        rotate_file(READINGS_FILE, READINGS_MAX_BYTES, ROTATE_MAX_AGE);
        save_state(iter, last_crc);

        elapsed = (long)difftime(time(NULL), start);
        remaining = RUN_SECONDS - elapsed;
        if (remaining <= 0)
            break;
        sleep((unsigned)(remaining < TICK_SECONDS ? remaining : TICK_SECONDS));
    }

    log_msg("agent stop iterations=%u", iter);
    return 0;
}
