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
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define SEED_STR          "f7ac551c994b"
#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    3
#define NET_TIMEOUT_SEC   2
#define ROTATE_BYTES      4096
#define SAMPLE_COUNT      16
#define LOG_PATH          "/tmp/devlog_f7ac551c.log"
#define LOG_BACKUP_PATH   "/tmp/devlog_f7ac551c.log.1"
#define STATE_PATH        "/tmp/devstate_f7ac551c.dat"
#define TELEMETRY_PORT    5140
#define PING_PORT         8080
#define HTTP_PORT         80

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static uint32_t seed_from_string(const char *s)
{
    uint32_t h = 2166136261u;
    for (; *s; s++) {
        h ^= (unsigned char)*s;
        h *= 16777619u;
    }
    return h;
}

static uint32_t lcg_next(uint32_t *state)
{
    *state = *state * 1664525u + 1013904223u;
    return *state;
}

static uint32_t adler32(const unsigned char *data, size_t len)
{
    uint32_t a = 1, b = 0;
    size_t i;
    for (i = 0; i < len; i++) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

/* ---------- local files (all under /tmp) ---------- */

static void log_append(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fputs(line, f);
    fputc('\n', f);
    fclose(f);
}

static long file_size(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0)
        return 0;
    return (long)st.st_size;
}

static void rotate_log_if_needed(void)
{
    if (file_size(LOG_PATH) > ROTATE_BYTES)
        rename(LOG_PATH, LOG_BACKUP_PATH);   /* replaces the previous backup */
}

/* Reads the log back from disk and returns its checksum. */
static uint32_t readback_checksum(const char *path, size_t *out_len)
{
    static unsigned char buf[8192];
    size_t n = 0;
    FILE *f = fopen(path, "rb");
    if (!f) {
        if (out_len)
            *out_len = 0;
        return 0;
    }
    n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    if (out_len)
        *out_len = n;
    return adler32(buf, n);
}

static void save_state(uint32_t iter, uint32_t checksum)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iter=%u\nchecksum=%08x\n", iter, checksum);
    fclose(f);
}

static uint32_t load_state_iter(void)
{
    unsigned int iter = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return 0;
    if (fscanf(f, "iter=%u", &iter) != 1)
        iter = 0;
    fclose(f);
    return (uint32_t)iter;
}

/* ---------- networking (short timeouts, never blocks forever) ---------- */

static int set_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static int make_addr(const char *ip, int port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons((uint16_t)port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static int wait_fd(int fd, int for_write)
{
    fd_set set;
    struct timeval tv;
    FD_ZERO(&set);
    FD_SET(fd, &set);
    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    if (for_write)
        return select(fd + 1, NULL, &set, NULL, &tv);
    return select(fd + 1, &set, NULL, NULL, &tv);
}

/* Connects, optionally sends a request, and reads a short reply.
 * Returns the number of reply bytes, or -1 on failure. */
static long tcp_exchange(const char *ip, int port, const char *request,
                         unsigned char *reply, size_t reply_cap)
{
    struct sockaddr_in sa;
    int fd, err = 0;
    socklen_t elen = sizeof err;
    long total = 0;

    if (make_addr(ip, port, &sa) != 0)
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    if (set_nonblocking(fd) != 0) {
        close(fd);
        return -1;
    }

    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) != 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        if (wait_fd(fd, 1) <= 0 ||
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) != 0 ||
            err != 0) {
            close(fd);
            return -1;
        }
    }

    if (request && *request) {
        if (send(fd, request, strlen(request), 0) < 0) {
            close(fd);
            return -1;
        }
    }

    if (reply && reply_cap > 1) {
        while ((size_t)total < reply_cap - 1) {
            ssize_t n;
            if (wait_fd(fd, 0) <= 0)
                break;
            n = recv(fd, reply + total, reply_cap - 1 - (size_t)total, 0);
            if (n <= 0)
                break;
            total += n;
        }
        reply[total] = '\0';
    }

    close(fd);
    return total;
}

static void udp_send(const char *ip, int port, const char *msg)
{
    struct sockaddr_in sa;
    int fd;

    if (make_addr(ip, port, &sa) != 0)
        return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static int resolve_ipv4(const char *name, char *out, size_t cap)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(name, NULL, &hints, &res);
    if (rc != 0 || !res)
        return -1;

    if (!inet_ntop(AF_INET, &((struct sockaddr_in *)res->ai_addr)->sin_addr, out, cap)) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

/* Simple HTTP/1.0 GET on port 80. Returns reply bytes or -1; checksum via out param. */
static long http_get(const char *ip, const char *host, uint32_t *sum_out)
{
    char req[256];
    unsigned char reply[1024];
    long n;

    snprintf(req, sizeof req,
             "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: devlogger/1.2\r\n"
             "Connection: close\r\n\r\n", host);

    n = tcp_exchange(ip, HTTP_PORT, req, reply, sizeof reply);
    if (sum_out)
        *sum_out = (n > 0) ? adler32(reply, (size_t)n) : 0;
    return n;
}

/* ---------- main loop ---------- */

int main(void)
{
    char line[512];
    char msg[128];
    char ipbuf[INET_ADDRSTRLEN];
    uint32_t rng = seed_from_string(SEED_STR);
    uint32_t iter;
    uint32_t lsum = 0;
    time_t start;
    int i;

    signal(SIGPIPE, SIG_IGN);

    iter = load_state_iter();
    start = time(NULL);

    snprintf(line, sizeof line, "boot seed=%s iter=%u", SEED_STR, (unsigned)iter);
    log_append(line);

    for (;;) {
        double samples[SAMPLE_COUNT];
        double sum = 0.0, mean, mn, mx, var = 0.0;
        long elapsed = (long)difftime(time(NULL), start);
        size_t blen = 0;
        uint32_t sum_tmp;
        long n;

        if (elapsed >= RUN_SECONDS)
            break;

        /* Simulated sensor readings and simple statistics */
        for (i = 0; i < SAMPLE_COUNT; i++) {
            uint32_t r = (lcg_next(&rng) >> 8) & 0x3FFu;
            samples[i] = 18.0 + (double)r / 50.0;
            sum += samples[i];
        }
        mean = sum / SAMPLE_COUNT;
        mn = samples[0];
        mx = samples[0];
        for (i = 0; i < SAMPLE_COUNT; i++) {
            double d = samples[i] - mean;
            var += d * d;
            if (samples[i] < mn) mn = samples[i];
            if (samples[i] > mx) mx = samples[i];
        }
        var /= SAMPLE_COUNT;

        snprintf(line, sizeof line,
                 "iter=%u t=%ld temp_mean=%.2f min=%.2f max=%.2f var=%.4f",
                 (unsigned)iter, (long)time(NULL), mean, mn, mx, var);
        log_append(line);

        /* Rotate if needed, then read the log back and checksum it */
        rotate_log_if_needed();
        lsum = readback_checksum(LOG_PATH, &blen);
        snprintf(line, sizeof line, "verify bytes=%lu adler=%08x",
                 (unsigned long)blen, (unsigned)lsum);
        log_append(line);

        /* Periodic telemetry to internal collectors */
        snprintf(msg, sizeof msg, "DEV,%s,%u,%.2f\n", SEED_STR, (unsigned)iter, mean);
        udp_send(internal_hosts[0], TELEMETRY_PORT, msg);
        udp_send(internal_hosts[1], TELEMETRY_PORT, msg);

        /* Short TCP connection attempt and HTTP request to internal hosts */
        (void)tcp_exchange(internal_hosts[1], PING_PORT, "PING\n", NULL, 0);

        n = http_get(internal_hosts[2], internal_hosts[2], &sum_tmp);
        snprintf(line, sizeof line, "http_internal bytes=%ld adler=%08x",
                 n, (unsigned)sum_tmp);
        log_append(line);

        /* External lookups and HTTP GETs every third iteration */
        if (iter % 3 == 0) {
            for (i = 0; i < (int)(sizeof external_hosts / sizeof external_hosts[0]); i++) {
                if (resolve_ipv4(external_hosts[i], ipbuf, sizeof ipbuf) != 0) {
                    snprintf(line, sizeof line, "dns_fail host=%s", external_hosts[i]);
                    log_append(line);
                    continue;
                }
                n = http_get(ipbuf, external_hosts[i], &sum_tmp);
                snprintf(line, sizeof line, "http_external host=%s ip=%s bytes=%ld adler=%08x",
                         external_hosts[i], ipbuf, n, (unsigned)sum_tmp);
                log_append(line);
            }
        }

        save_state(iter, lsum);
        iter++;

        elapsed = (long)difftime(time(NULL), start);
        if (elapsed >= RUN_SECONDS)
            break;
        {
            long remaining = RUN_SECONDS - elapsed;
            sleep((unsigned)(remaining < LOOP_SLEEP_SEC ? remaining : LOOP_SLEEP_SEC));
        }
    }

    snprintf(line, sizeof line, "shutdown iter=%u", (unsigned)iter);
    log_append(line);
    save_state(iter, lsum);

    /* Clean up only our own rotated backup inside /tmp */
    remove(LOG_BACKUP_PATH);

    return 0;
}
