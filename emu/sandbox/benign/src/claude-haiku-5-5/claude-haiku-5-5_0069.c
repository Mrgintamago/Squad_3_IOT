/*
 * owrt-sync: keeps the local device configuration in step with a management
 * server, records sensor readings and telemetry under /tmp, and exits after
 * about two minutes.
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

#define RUN_SECONDS        120
#define SEED               ((unsigned int)0x11d7fcd2a939ULL)
#define NET_TIMEOUT_SEC    2
#define CONFIG_PATH        "/tmp/owrt_sync.conf"
#define CONFIG_TMP_PATH    "/tmp/owrt_sync.conf.tmp"
#define READINGS_PATH      "/tmp/owrt_readings.dat"
#define LOG_PATH           "/tmp/owrt_sync.log"
#define STATE_PATH         "/tmp/owrt_sync.state"
#define READINGS_PER_ITER  32
#define ROTATE_BYTES       4096L
#define TELEMETRY_PORT     5140
#define STATE_MAGIC        0x4f575254u

static const char *const internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *const external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

struct sync_state {
    uint32_t magic;
    uint32_t iterations;
    uint32_t last_crc;
};

/* ---------- checksums and statistics ---------- */

static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void mean_variance(const double *v, size_t n, double *mean, double *var)
{
    double m = 0.0, s = 0.0;
    if (n == 0) {
        *mean = 0.0;
        *var = 0.0;
        return;
    }
    for (size_t i = 0; i < n; i++)
        m += v[i];
    m /= (double)n;
    for (size_t i = 0; i < n; i++)
        s += (v[i] - m) * (v[i] - m);
    *mean = m;
    *var = s / (double)n;
}

/* ---------- small helpers ---------- */

static void append_fmt(char *buf, size_t *len, size_t cap, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int w = vsnprintf(buf + *len, cap - *len, fmt, ap);
    va_end(ap);
    if (w > 0 && (size_t)w < cap - *len)
        *len += (size_t)w;
}

static size_t slurp(const char *path, char *buf, size_t cap)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    size_t n = fread(buf, 1, cap - 1, f);
    buf[n] = '\0';
    fclose(f);
    return n;
}

/* ---------- state file ---------- */

static void load_state(struct sync_state *st)
{
    memset(st, 0, sizeof *st);
    st->magic = STATE_MAGIC;

    FILE *f = fopen(STATE_PATH, "rb");
    if (!f)
        return;
    struct sync_state tmp;
    if (fread(&tmp, sizeof tmp, 1, f) == 1 && tmp.magic == STATE_MAGIC)
        *st = tmp;
    fclose(f);
}

static void save_state(const struct sync_state *st)
{
    FILE *f = fopen(STATE_PATH, "wb");
    if (!f)
        return;
    fwrite(st, sizeof *st, 1, f);
    fclose(f);
}

/* ---------- configuration synchronisation ---------- */

/* Reads the config, updates sync_count and last_sync, recomputes config_crc,
 * and writes the result back through a temporary file. */
static uint32_t sync_config(time_t now, unsigned long *sync_count_out)
{
    char in[4096];
    char out[4096];
    size_t out_len = 0;
    unsigned long sync_count = 0;
    int have_count = 0, have_last = 0;

    if (slurp(CONFIG_PATH, in, sizeof in) == 0) {
        snprintf(in, sizeof in,
                 "device_id=owrt-node-%04x\n"
                 "server=172.50.0.1\n"
                 "sync_interval=10\n"
                 "sync_count=0\n",
                 SEED & 0xffffu);
    }

    char *line = in;
    while (*line) {
        char *eol = strchr(line, '\n');
        size_t len = eol ? (size_t)(eol - line) : strlen(line);
        char buf[256];
        if (len >= sizeof buf)
            len = sizeof buf - 1;
        memcpy(buf, line, len);
        buf[len] = '\0';
        line = eol ? eol + 1 : line + len;

        if (strncmp(buf, "config_crc=", 11) == 0)
            continue;   /* recomputed below */

        if (strncmp(buf, "sync_count=", 11) == 0) {
            sync_count = strtoul(buf + 11, NULL, 10) + 1;
            snprintf(buf, sizeof buf, "sync_count=%lu", sync_count);
            have_count = 1;
        } else if (strncmp(buf, "last_sync=", 10) == 0) {
            snprintf(buf, sizeof buf, "last_sync=%ld", (long)now);
            have_last = 1;
        }
        append_fmt(out, &out_len, sizeof out, "%s\n", buf);
    }

    if (!have_count) {
        sync_count = 1;
        append_fmt(out, &out_len, sizeof out, "sync_count=1\n");
    }
    if (!have_last)
        append_fmt(out, &out_len, sizeof out, "last_sync=%ld\n", (long)now);

    uint32_t crc = crc32_buf((const unsigned char *)out, out_len);
    append_fmt(out, &out_len, sizeof out, "config_crc=%08lx\n", (unsigned long)crc);

    FILE *f = fopen(CONFIG_TMP_PATH, "wb");
    if (f) {
        size_t w = fwrite(out, 1, out_len, f);
        fclose(f);
        if (w == out_len)
            rename(CONFIG_TMP_PATH, CONFIG_PATH);
    }

    *sync_count_out = sync_count;
    return crc;
}

/* ---------- networking ---------- */

static int make_addr(const char *ip, uint16_t port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

/* Non-blocking connect bounded by NET_TIMEOUT_SEC. Returns a blocking socket
 * with send/receive timeouts set, or -1 on failure. */
static int connect_timeout(const struct sockaddr_in *sa)
{
    struct timeval tv;
    fd_set wfds;
    int err = 0;
    socklen_t elen = sizeof err;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, (const struct sockaddr *)sa, sizeof *sa) != 0) {
        if (errno != EINPROGRESS)
            goto fail;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = NET_TIMEOUT_SEC;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0)
            goto fail;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) != 0 || err != 0)
            goto fail;
    }

    fcntl(fd, F_SETFL, flags);
    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;

fail:
    close(fd);
    return -1;
}

static int tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sa;
    if (make_addr(ip, port, &sa) != 0)
        return -1;
    int fd = connect_timeout(&sa);
    if (fd < 0)
        return -1;
    close(fd);
    return 0;
}

/* Sends a simple GET and returns the HTTP status code, or -1 on any failure. */
static int http_get_status(const struct sockaddr_in *sa, const char *host, const char *path)
{
    int fd = connect_timeout(sa);
    if (fd < 0)
        return -1;

    char req[512];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.1\r\n"
                     "Host: %s\r\n"
                     "User-Agent: owrt-sync/1.0\r\n"
                     "Connection: close\r\n\r\n",
                     path, host);

    int status = -1;
    if (n > 0 && send(fd, req, (size_t)n, 0) == n) {
        char resp[256];
        ssize_t r = recv(fd, resp, sizeof resp - 1, 0);
        if (r > 0) {
            resp[r] = '\0';
            sscanf(resp, "HTTP/%*d.%*d %d", &status);
        }
    }
    close(fd);
    return status;
}

static int fetch_external(const char *host)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return -1;

    struct sockaddr_in sa;
    memcpy(&sa, res->ai_addr, sizeof sa);
    freeaddrinfo(res);

    return http_get_status(&sa, host, "/");
}

static void send_telemetry(const char *payload, size_t len)
{
    for (size_t i = 0; i < N_INTERNAL; i++) {
        struct sockaddr_in sa;
        if (make_addr(internal_hosts[i], TELEMETRY_PORT, &sa) != 0)
            continue;
        int fd = socket(AF_INET, SOCK_DGRAM, 0);
        if (fd < 0)
            continue;
        (void)sendto(fd, payload, len, 0, (const struct sockaddr *)&sa, sizeof sa);
        close(fd);
    }
}

/* ---------- sensor readings on disk ---------- */

static size_t write_readings(unsigned int *rng, time_t now, double *vals)
{
    FILE *f = fopen(READINGS_PATH, "a");
    if (!f)
        return 0;
    for (size_t i = 0; i < READINGS_PER_ITER; i++) {
        *rng = *rng * 1103515245u + 12345u;
        double v = 20.0 + (double)((*rng >> 16) & 0x3ffu) / 64.0;
        vals[i] = v;
        fprintf(f, "%ld,%.2f\n", (long)now, v);
    }
    fclose(f);
    return READINGS_PER_ITER;
}

/* Reads the readings file back and returns the number of valid lines and
 * their sum. */
static size_t read_back(double *sum_out)
{
    FILE *f = fopen(READINGS_PATH, "r");
    char line[64];
    long ts;
    double v, total = 0.0;
    size_t count = 0;

    if (!f) {
        *sum_out = 0.0;
        return 0;
    }
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "%ld,%lf", &ts, &v) == 2) {
            total += v;
            count++;
        }
    }
    fclose(f);
    *sum_out = total;
    return count;
}

static void rotate_if_large(const char *path, long limit)
{
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size <= limit)
        return;
    char old[256];
    snprintf(old, sizeof old, "%s.1", path);
    rename(path, old);
}

static void append_log(time_t now, unsigned int iter, const char *msg)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%ld iter=%u %s\n", (long)now, iter, msg);
    fclose(f);
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    unsigned int rng = SEED;
    struct sync_state st;
    double vals[READINGS_PER_ITER];
    char msg[256];
    char payload[256];

    load_state(&st);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        time_t now = time(NULL);
        unsigned long sync_count = 0;
        double mean = 0.0, var = 0.0, sum = 0.0;

        st.iterations++;

        /* 1. configuration sync */
        st.last_crc = sync_config(now, &sync_count);

        /* 2. sensor readings: generate, append, read back, summarise */
        write_readings(&rng, now, vals);
        size_t nback = read_back(&sum);
        mean_variance(vals, READINGS_PER_ITER, &mean, &var);

        uint32_t data_crc = crc32_buf((const unsigned char *)vals, sizeof vals);
        snprintf(msg, sizeof msg,
                 "sync_count=%lu config_crc=%08lx readings=%lu sum=%.2f",
                 sync_count, (unsigned long)st.last_crc,
                 (unsigned long)nback, sum);
        append_log(now, st.iterations, msg);

        /* 3. rotation and occasional cleanup, confined to /tmp */
        rotate_if_large(READINGS_PATH, ROTATE_BYTES);
        rotate_if_large(LOG_PATH, ROTATE_BYTES);
        if (st.iterations % 7 == 0)
            unlink(READINGS_PATH ".1");

        /* 4. UDP telemetry to the internal endpoints */
        int plen = snprintf(payload, sizeof payload,
                            "dev=owrt-node seq=%u mean=%.2f var=%.3f crc=%08lx",
                            st.iterations, mean, var, (unsigned long)data_crc);
        if (plen > 0)
            send_telemetry(payload, (size_t)plen);

        /* 5. TCP connection attempt and HTTP status requests, internal side */
        if (tcp_probe("172.50.0.1", 8080) == 0)
            append_log(now, st.iterations, "tcp 172.50.0.1:8080 open");
        else
            append_log(now, st.iterations, "tcp 172.50.0.1:8080 unreachable");

        for (size_t i = 0; i < N_INTERNAL; i++) {
            struct sockaddr_in sa;
            if (make_addr(internal_hosts[i], 80, &sa) != 0)
                continue;
            int status = http_get_status(&sa, internal_hosts[i], "/api/v1/status");
            snprintf(msg, sizeof msg, "http internal %s status=%d",
                     internal_hosts[i], status);
            append_log(now, st.iterations, msg);
        }

        /* 6. DNS lookup and HTTP GET for the external hosts */
        for (size_t i = 0; i < N_EXTERNAL; i++) {
            int status = fetch_external(external_hosts[i]);
            snprintf(msg, sizeof msg, "http external %s status=%d",
                     external_hosts[i], status);
            append_log(now, st.iterations, msg);
        }

        save_state(&st);

        /* 7. pause, trimmed so the run ends near RUN_SECONDS */
        double remaining = RUN_SECONDS - difftime(time(NULL), start);
        if (remaining <= 0.0)
            break;
        unsigned int pause = 6u + (rng >> 20) % 6u;   /* 6..11 s */
        if ((double)pause > remaining)
            pause = (unsigned int)(remaining + 0.999);
        if (pause > 0)
            sleep(pause);
    }

    return 0;
}
