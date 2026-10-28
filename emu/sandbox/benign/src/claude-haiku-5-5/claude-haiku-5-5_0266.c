#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define RUN_SECONDS       120
#define LOG_FILE          "/tmp/telemetry.log"
#define LOG_ROTATED       "/tmp/telemetry.log.1"
#define STATE_FILE        "/tmp/telemetry.state"
#define LOG_MAX_BYTES     4096
#define LOG_MAX_AGE_SEC   60
#define NET_TIMEOUT_SEC   2
#define HTTP_PORT         80
#define TELEMETRY_PORT    9000
#define SEED              0x5d6273834e24ULL

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static uint64_t rng_state = SEED;

static uint64_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

/* ---------- CPU work: checksum and simple statistics ---------- */

static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int k = 0; k < 8; k++) {
            if (crc & 1u)
                crc = (crc >> 1) ^ 0xEDB88320u;
            else
                crc >>= 1;
        }
    }
    return ~crc;
}

static long cpu_work(uint32_t *crc_out, double *stddev_out)
{
    unsigned char buf[4096];
    double mean = 0.0, m2 = 0.0;

    for (size_t i = 0; i < sizeof buf; i++)
        buf[i] = (unsigned char)(rng_next() & 0xFFu);
    *crc_out = crc32_buf(buf, sizeof buf);

    /* Welford's online mean/variance over synthetic readings */
    for (int i = 0; i < 2000; i++) {
        double x = (double)(rng_next() % 1000u);
        double d = x - mean;
        mean += d / (i + 1);
        m2 += d * (x - mean);
    }
    *stddev_out = (m2 > 0.0) ? __builtin_sqrt(m2 / 2000.0) : 0.0;

    return (long)(*crc_out % 1000u);
}

/* ---------- Disk work: logs and state under /tmp ---------- */

static void rotate_logs_if_needed(void)
{
    struct stat st;
    time_t now = time(NULL);

    if (stat(LOG_FILE, &st) != 0)
        return;

    int too_big = st.st_size >= LOG_MAX_BYTES;
    int too_old = (now - st.st_mtime) >= LOG_MAX_AGE_SEC;
    if (!too_big && !too_old)
        return;

    remove(LOG_ROTATED);
    rename(LOG_FILE, LOG_ROTATED);
}

static void append_log(int cycle, long value)
{
    FILE *fp = fopen(LOG_FILE, "a");
    if (!fp)
        return;
    fprintf(fp, "ts=%ld cycle=%d value=%ld\n", (long)time(NULL), cycle, value);
    fclose(fp);
}

static void summarize_log(void)
{
    FILE *fp = fopen(LOG_FILE, "r");
    char line[128];
    long count = 0, sum = 0, lo = 0, hi = 0;

    if (!fp)
        return;

    while (fgets(line, sizeof line, fp)) {
        long ts = 0, val = 0;
        int cyc = 0;
        if (sscanf(line, "ts=%ld cycle=%d value=%ld", &ts, &cyc, &val) == 3) {
            if (count == 0 || val < lo) lo = val;
            if (count == 0 || val > hi) hi = val;
            sum += val;
            count++;
        }
    }
    fclose(fp);

    if (count > 0)
        printf("[stats] n=%ld mean=%.2f min=%ld max=%ld\n",
               count, (double)sum / (double)count, lo, hi);
}

static void save_state(int cycle, uint32_t crc)
{
    FILE *fp = fopen(STATE_FILE, "w");
    if (!fp)
        return;
    fprintf(fp, "cycle=%d\ncrc=%08lx\n", cycle, (unsigned long)crc);
    fclose(fp);
}

static int load_state(int *cycle)
{
    FILE *fp = fopen(STATE_FILE, "r");
    int ok;

    if (!fp)
        return 0;
    ok = (fscanf(fp, "cycle=%d", cycle) == 1);
    fclose(fp);
    return ok;
}

/* ---------- Network work: short timeouts, failures ignored ---------- */

static int make_sockaddr(const char *ip, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(HTTP_PORT);
    return (inet_pton(AF_INET, ip, &sa->sin_addr) == 1) ? 0 : -1;
}

static int connect_with_timeout(int fd, const struct sockaddr *sa,
                                socklen_t len, int timeout_sec)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, sa, len);

    if (rc != 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t el = sizeof err;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = (err == 0) ? 0 : -1;
        } else {
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return (rc == 0) ? 0 : -1;
}

static int http_get(const struct sockaddr *sa, socklen_t len, const char *host)
{
    char req[256];
    char buf[512];
    struct timeval tv;
    ssize_t n;
    int fd;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    if (connect_with_timeout(fd, sa, len, NET_TIMEOUT_SEC) != 0) {
        close(fd);
        return -1;
    }

    snprintf(req, sizeof req,
             "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: telemetry-agent/1.0\r\n"
             "Connection: close\r\n\r\n", host);
    send(fd, req, strlen(req), 0);

    n = recv(fd, buf, sizeof buf, 0);
    close(fd);
    return (n > 0) ? (int)n : -1;
}

static void udp_telemetry(const char *ip, const char *msg)
{
    struct sockaddr_in sa;
    struct timeval tv;
    int fd;

    if (make_sockaddr(ip, &sa) != 0)
        return;
    sa.sin_port = htons(TELEMETRY_PORT);

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static void http_internal(const char *ip)
{
    struct sockaddr_in sa;

    if (make_sockaddr(ip, &sa) != 0)
        return;
    (void)http_get((struct sockaddr *)&sa, sizeof sa, ip);
}

static void http_external(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return;

    (void)http_get(res->ai_addr, res->ai_addrlen, host);
    freeaddrinfo(res);
}

/* ---------- Main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    int cycle = 0;
    uint32_t last_crc = 0;
    size_t i;

    if (load_state(&cycle))
        printf("resuming after cycle %d\n", cycle);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        char msg[128];
        double stddev = 0.0;
        long value;
        long remaining, pause;

        cycle++;

        rotate_logs_if_needed();
        value = cpu_work(&last_crc, &stddev);
        append_log(cycle, value);
        summarize_log();
        printf("[cycle %d] crc=%08lx stddev=%.2f\n",
               cycle, (unsigned long)last_crc, stddev);

        for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
            snprintf(msg, sizeof msg,
                     "telemetry cycle=%d host=%s crc=%08lx",
                     cycle, internal_hosts[i], (unsigned long)last_crc);
            udp_telemetry(internal_hosts[i], msg);
            http_internal(internal_hosts[i]);
        }

        for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++)
            http_external(external_hosts[i]);

        save_state(cycle, last_crc);

        remaining = RUN_SECONDS - (long)difftime(time(NULL), start);
        if (remaining <= 0)
            break;

        pause = 3 + (long)(rng_next() % 5u);   /* 3..7 seconds */
        if (pause > remaining)
            pause = remaining;
        sleep((unsigned int)pause);
    }

    return 0;
}
