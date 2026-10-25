#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <errno.h>
#include <signal.h>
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

#define RUN_SECONDS      120
#define ITER_SLEEP_SEC   5
#define NET_TIMEOUT_SEC  2
#define BUF_SIZE         512

#define DATA_DIR         "/tmp/iotdev"
#define LOG_FILE         DATA_DIR "/app.log"
#define READINGS_FILE    DATA_DIR "/readings.csv"
#define STATE_FILE       DATA_DIR "/state.dat"
#define LOG_MAX_BYTES    4096
#define LOG_KEEP         3
#define LOG_MAX_AGE_SEC  90
#define READINGS_EVERY   6

#define TELEMETRY_PORT   9000

static const char *internal_hosts[] = {
    "172.50.0.1",
    "172.50.0.2",
    "192.168.1.1"
};
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])

static const char *external_hosts[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

struct counters {
    unsigned long iter;
    unsigned long net_ok;
    unsigned long net_fail;
};

static struct counters g_stats;

/* ---------- logging and rotation ---------- */

static void rotate_logs(void)
{
    struct stat st;
    char a[64], b[64];
    int i;

    if (stat(LOG_FILE, &st) != 0 || st.st_size < LOG_MAX_BYTES)
        return;

    snprintf(a, sizeof a, "%s.%d", LOG_FILE, LOG_KEEP);
    remove(a);

    for (i = LOG_KEEP - 1; i >= 1; i--) {
        snprintf(a, sizeof a, "%s.%d", LOG_FILE, i);
        snprintf(b, sizeof b, "%s.%d", LOG_FILE, i + 1);
        rename(a, b);
    }

    snprintf(b, sizeof b, "%s.1", LOG_FILE);
    rename(LOG_FILE, b);
}

static void prune_old_logs(void)
{
    char name[64];
    struct stat st;
    time_t now = time(NULL);
    int i;

    for (i = 1; i <= LOG_KEEP; i++) {
        snprintf(name, sizeof name, "%s.%d", LOG_FILE, i);
        if (stat(name, &st) == 0 && now - st.st_mtime > LOG_MAX_AGE_SEC)
            remove(name);
    }
}

static void log_msg(const char *fmt, ...)
{
    FILE *f;
    va_list ap;

    rotate_logs();

    f = fopen(LOG_FILE, "a");
    if (!f)
        return;

    fprintf(f, "%ld ", (long)time(NULL));
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

/* ---------- state persistence ---------- */

static void load_state(void)
{
    FILE *f = fopen(STATE_FILE, "r");
    if (!f)
        return;

    if (fscanf(f, "%lu %lu %lu",
               &g_stats.iter, &g_stats.net_ok, &g_stats.net_fail) != 3) {
        memset(&g_stats, 0, sizeof g_stats);
    }
    fclose(f);
}

static void save_state(void)
{
    const char *tmp = STATE_FILE ".tmp";
    FILE *f = fopen(tmp, "w");

    if (!f)
        return;

    fprintf(f, "%lu %lu %lu\n", g_stats.iter, g_stats.net_ok, g_stats.net_fail);
    fclose(f);
    rename(tmp, STATE_FILE);
}

/* ---------- CPU work: checksum and statistics ---------- */

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        c ^= p[i];
        for (k = 0; k < 8; k++)
            c = (c & 1u) ? (c >> 1) ^ 0xEDB88320u : (c >> 1);
    }
    return ~c;
}

static uint32_t lcg_next(uint32_t *s)
{
    *s = *s * 1664525u + 1013904223u;
    return *s;
}

static double sensor_value(uint32_t *s, double base, double span)
{
    double u = (lcg_next(s) >> 8) / 16777216.0;
    return base + (u - 0.5) * span;
}

static int readings_stats(double *mean, double *variance, int *count)
{
    FILE *f = fopen(READINGS_FILE, "r");
    char line[128];
    double sum = 0.0, sq = 0.0, t;
    int n = 0;

    if (!f)
        return -1;

    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "%*ld,%lf,%*f", &t) == 1) {
            sum += t;
            sq += t * t;
            n++;
        }
    }
    fclose(f);

    if (n == 0)
        return -1;

    *mean = sum / n;
    *variance = sq / n - (*mean) * (*mean);
    if (*variance < 0.0)
        *variance = 0.0;
    *count = n;
    return 0;
}

/* ---------- network helpers ---------- */

static int open_connect(const struct sockaddr *sa, socklen_t len)
{
    struct timeval tv = { NET_TIMEOUT_SEC, 0 };
    int flags, rc, err = 0;
    socklen_t el = sizeof err;
    fd_set wfds;
    struct timeval wait = { NET_TIMEOUT_SEC, 0 };
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);

    if (fd < 0)
        return -1;

    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc != 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        if (select(fd + 1, NULL, &wfds, NULL, &wait) != 1) {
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
    return fd;
}

static int http_exchange(int fd, const char *host, const char *path, int *code)
{
    char req[256];
    char buf[BUF_SIZE];
    int n;
    ssize_t r;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\n"
                 "User-Agent: iotdev/1.0\r\nConnection: close\r\n\r\n",
                 path, host);
    if (n < 0 || (size_t)n >= sizeof req)
        return -1;

    if (send(fd, req, (size_t)n, 0) != n)
        return -1;

    r = recv(fd, buf, sizeof buf - 1, 0);
    if (r <= 0)
        return -1;

    buf[r] = '\0';
    if (sscanf(buf, "HTTP/%*d.%*d %d", code) != 1)
        return -1;

    return 0;
}

static void send_udp(const char *ip, uint16_t port, const char *payload)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, payload, strlen(payload), 0,
               (struct sockaddr *)&sa, sizeof sa);

    close(fd);
}

static void probe_internal(const char *ip)
{
    struct sockaddr_in sa;
    int fd, code = 0;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(80);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        g_stats.net_fail++;
        return;
    }

    fd = open_connect((struct sockaddr *)&sa, sizeof sa);
    if (fd < 0) {
        g_stats.net_fail++;
        return;
    }

    if (http_exchange(fd, ip, "/status", &code) == 0) {
        g_stats.net_ok++;
        log_msg("internal %s http status %d", ip, code);
    } else {
        g_stats.net_fail++;
    }
    close(fd);
}

static void fetch_external(const char *host)
{
    struct addrinfo hints, *res = NULL, *ai;
    int ok = 0, rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0) {
        g_stats.net_fail++;
        log_msg("dns lookup failed for %s", host);
        return;
    }

    for (ai = res; ai && !ok; ai = ai->ai_next) {
        int code = 0;
        int fd = open_connect(ai->ai_addr, ai->ai_addrlen);

        if (fd < 0)
            continue;

        if (http_exchange(fd, host, "/", &code) == 0) {
            ok = 1;
            log_msg("external %s http status %d", host, code);
        }
        close(fd);
    }

    freeaddrinfo(res);

    if (ok)
        g_stats.net_ok++;
    else
        g_stats.net_fail++;
}

/* ---------- one iteration of device work ---------- */

static void iteration(uint32_t *seed)
{
    double t = sensor_value(seed, 36.5, 4.0);
    double h = sensor_value(seed, 45.0, 20.0);
    double mean, var;
    int count, i;
    FILE *f;
    char body[128], payload[160];
    uint32_t crc;

    /* readings: append a CSV line */
    f = fopen(READINGS_FILE, "a");
    if (f) {
        fprintf(f, "%ld,%.2f,%.2f\n", (long)time(NULL), t, h);
        fclose(f);
    }

    /* periodically read back, compute statistics, then rotate the file */
    if (g_stats.iter % READINGS_EVERY == 0) {
        if (readings_stats(&mean, &var, &count) == 0) {
            log_msg("readings n=%d mean_temp=%.3f var_temp=%.3f",
                    count, mean, var);
        }
        remove(READINGS_FILE);
    }

    /* checksum over the telemetry body */
    snprintf(body, sizeof body, "seq=%lu t=%.2f h=%.2f",
             g_stats.iter, t, h);
    crc = crc32_buf((const unsigned char *)body, strlen(body));
    snprintf(payload, sizeof payload, "%s crc=%08lx",
             body, (unsigned long)crc);
    log_msg("telemetry %s", payload);

    /* internal: UDP telemetry, TCP connect attempt, simple HTTP request */
    for (i = 0; i < (int)N_INTERNAL; i++) {
        send_udp(internal_hosts[i], TELEMETRY_PORT, payload);
        probe_internal(internal_hosts[i]);
    }

    /* external: DNS lookup then HTTP GET on port 80 */
    for (i = 0; i < (int)N_EXTERNAL; i++)
        fetch_external(external_hosts[i]);

    prune_old_logs();
}

/* ---------- main ---------- */

int main(void)
{
    time_t start = time(NULL);
    uint32_t seed = 0x5d18514eu;

    signal(SIGPIPE, SIG_IGN);
    mkdir(DATA_DIR, 0755);
    load_state();

    while (1) {
        long remaining;

        if ((long)(time(NULL) - start) >= RUN_SECONDS)
            break;

        g_stats.iter++;
        iteration(&seed);
        save_state();

        remaining = RUN_SECONDS - (long)(time(NULL) - start);
        if (remaining <= 0)
            break;

        sleep(remaining < ITER_SLEEP_SEC ? (unsigned)remaining
                                         : ITER_SLEEP_SEC);
    }

    log_msg("run complete iter=%lu ok=%lu fail=%lu",
            g_stats.iter, g_stats.net_ok, g_stats.net_fail);
    save_state();
    return 0;
}
