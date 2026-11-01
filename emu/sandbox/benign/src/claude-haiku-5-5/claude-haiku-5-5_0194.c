#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS       120
#define ITER_SLEEP_SEC    2
#define IO_TIMEOUT_SEC    1
#define CONNECT_TIMEOUT   1
#define GW_DIR            "/tmp/gw_poll"
#define LOG_PATH          GW_DIR "/telemetry.log"
#define LOG_OLD_PATH      GW_DIR "/telemetry.log.1"
#define STATE_PATH        GW_DIR "/state.dat"
#define LOG_ROTATE_BYTES  4096
#define READINGS_PER_RUN  256
#define HTTP_BUF_SIZE     512
#define SEED              0xe34198031e0bULL

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

static long now_sec(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (long)ts.tv_sec;
}

static uint64_t lcg_next(uint64_t *state)
{
    *state = *state * 6364136223846793005ULL + 1442695040888963407ULL;
    return *state;
}

static uint32_t fnv1a(const void *data, size_t len)
{
    const unsigned char *p = (const unsigned char *)data;
    uint32_t h = 2166136261u;
    size_t i;
    for (i = 0; i < len; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static void set_io_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

/* Connect with a bounded wait. Returns 0 on success, -1 on failure. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int sec)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc, err = 0;
    socklen_t el = sizeof(err);
    fd_set wfds;
    struct timeval tv;

    if (flags < 0)
        return -1;
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS)
        return -1;

    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = sec;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0)
            return -1;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) != 0 || err != 0)
            return -1;
    }

    fcntl(fd, F_SETFL, flags);
    return 0;
}

/* Send a small CoAP-style GET datagram as UDP telemetry. */
static void udp_telemetry(const char *ip, uint64_t *rng)
{
    unsigned char pkt[16];
    struct sockaddr_in sa;
    int fd;
    uint16_t msg_id = (uint16_t)(lcg_next(rng) & 0xffff);
    const char *uri = "status";
    size_t ulen = strlen(uri);

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    set_io_timeouts(fd);

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(5683);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return;
    }

    /* CoAP header: ver=1, type=CON, TKL=0, code=GET, message id */
    pkt[0] = 0x40;
    pkt[1] = 0x01;
    pkt[2] = (unsigned char)(msg_id >> 8);
    pkt[3] = (unsigned char)(msg_id & 0xff);
    /* Uri-Path option (delta 11, length) followed by the path */
    pkt[4] = (unsigned char)(0xB0 | (ulen & 0x0f));
    memcpy(&pkt[5], uri, ulen);

    sendto(fd, pkt, 5 + ulen, 0, (struct sockaddr *)&sa, sizeof(sa));
    close(fd);
}

/* Attempt a TCP connection to ip:port within a short timeout. */
static int tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sa;
    int fd, ok;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_io_timeouts(fd);

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    ok = connect_timeout(fd, (struct sockaddr *)&sa, sizeof(sa), CONNECT_TIMEOUT);
    close(fd);
    return ok;
}

/* Resolve a host name to a dotted IPv4 string. */
static int resolve_host(const char *host, char *out, size_t outlen)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;

    if (inet_ntop(AF_INET, &((struct sockaddr_in *)res->ai_addr)->sin_addr,
                  out, (socklen_t)outlen) == NULL) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

/*
 * Plain HTTP/1.0 GET to ip:80. Stores the response in buf and returns the
 * HTTP status code, or -1 on any failure.
 */
static int http_get(const char *ip, const char *host_hdr, const char *path,
                    char *buf, size_t buflen)
{
    struct sockaddr_in sa;
    char req[256];
    int fd, code = -1;
    ssize_t n, total = 0;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_io_timeouts(fd);

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(80);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        goto out;

    if (connect_timeout(fd, (struct sockaddr *)&sa, sizeof(sa), CONNECT_TIMEOUT) != 0)
        goto out;

    snprintf(req, sizeof(req),
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: gw-poll/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host_hdr);

    if (send(fd, req, strlen(req), 0) < 0)
        goto out;

    memset(buf, 0, buflen);
    while ((size_t)total < buflen - 1) {
        n = recv(fd, buf + total, buflen - 1 - (size_t)total, 0);
        if (n <= 0)
            break;
        total += n;
    }

    if (total > 0)
        sscanf(buf, "HTTP/%*d.%*d %d", &code);

out:
    close(fd);
    return code;
}

/* Build and parse status records for child devices; returns a checksum. */
static uint32_t poll_child_devices(uint64_t *rng, double *mean_out, double *std_out,
                                   int *min_out, int *max_out)
{
    static const char *states[] = { "ok", "warn", "idle", "busy" };
    char rec[96];
    uint32_t sum_check = 2166136261u;
    double sum = 0.0, sumsq = 0.0;
    int i, minv = 1 << 30, maxv = -(1 << 30);

    for (i = 0; i < READINGS_PER_RUN; i++) {
        int value = (int)((lcg_next(rng) >> 33) % 1000);
        int dev = (int)((lcg_next(rng) >> 40) % 8);
        const char *st = states[(lcg_next(rng) >> 45) & 3];
        int parsed_dev = -1, parsed_val = -1;
        char parsed_state[16] = {0};

        snprintf(rec, sizeof(rec), "dev=%d;state=%s;val=%d", dev, st, value);
        if (sscanf(rec, "dev=%d;state=%15[^;];val=%d",
                   &parsed_dev, parsed_state, &parsed_val) == 3) {
            sum += parsed_val;
            sumsq += (double)parsed_val * parsed_val;
            if (parsed_val < minv) minv = parsed_val;
            if (parsed_val > maxv) maxv = parsed_val;
        }
        sum_check ^= fnv1a(rec, strlen(rec));
        sum_check *= 16777619u;
    }

    *mean_out = sum / READINGS_PER_RUN;
    *std_out = 0.0;
    {
        double var = sumsq / READINGS_PER_RUN - (*mean_out) * (*mean_out);
        if (var > 0.0) {
            /* Newton iterations for sqrt, avoiding a libm dependency. */
            double x = var, prev = 0.0;
            int k;
            for (k = 0; k < 20 && x != prev; k++) {
                prev = x;
                x = 0.5 * (x + var / x);
            }
            *std_out = x;
        }
    }
    *min_out = minv;
    *max_out = maxv;
    return sum_check;
}

/* Append a line to the telemetry log, rotate when large, and keep a state file. */
static void file_cycle(const char *line, uint32_t checksum, int iter, int *rotations)
{
    FILE *f;
    struct stat st;
    int saved_iter = -1;
    uint32_t saved_sum = 0;
    unsigned long long saved_seed = 0;

    f = fopen(LOG_PATH, "a");
    if (f) {
        fputs(line, f);
        fclose(f);
    }

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        rename(LOG_PATH, LOG_OLD_PATH);
        (*rotations)++;
        if (*rotations % 3 == 0)
            unlink(LOG_OLD_PATH);
    }

    f = fopen(STATE_PATH, "w");
    if (f) {
        fprintf(f, "seed=%llx iter=%d checksum=%08x\n",
                (unsigned long long)SEED, iter, (unsigned int)checksum);
        fclose(f);
    }

    /* Read the state file back and verify it. */
    f = fopen(STATE_PATH, "r");
    if (f) {
        if (fscanf(f, "seed=%llx iter=%d checksum=%x",
                   &saved_seed, &saved_iter, &saved_sum) != 3) {
            saved_iter = -1;
        }
        fclose(f);
    }
    if (saved_iter != iter || saved_sum != checksum || saved_seed != SEED)
        fprintf(stderr, "gw_poll: state verify mismatch at iter %d\n", iter);
}

static void sleep_seconds(long secs)
{
    if (secs > 0)
        sleep((unsigned int)secs);
}

int main(void)
{
    uint64_t rng = SEED;
    long start = now_sec();
    long elapsed = 0;
    int iter = 0;
    int rotations = 0;
    char http_buf[HTTP_BUF_SIZE];
    char line[256];
    size_t i;

    mkdir(GW_DIR, 0700);

    while (elapsed < RUN_SECONDS) {
        double mean, stddev;
        int minv, maxv, code;
        uint32_t checksum;
        char ip[INET_ADDRSTRLEN];

        iter++;

        /* Internal devices: UDP telemetry, TCP probe, and HTTP status request. */
        for (i = 0; i < N_INTERNAL; i++) {
            udp_telemetry(internal_hosts[i], &rng);
            tcp_probe(internal_hosts[i], 8080);
        }
        http_get("192.168.1.1", "192.168.1.1", "/status", http_buf, sizeof(http_buf));

        /* External hosts: DNS lookup followed by HTTP GET on port 80. */
        for (i = 0; i < N_EXTERNAL; i++) {
            if (resolve_host(external_hosts[i], ip, sizeof(ip)) == 0) {
                code = http_get(ip, external_hosts[i], "/", http_buf, sizeof(http_buf));
                if (code < 0)
                    code = 0;
            } else {
                code = 0;
            }
            snprintf(line, sizeof(line), "ext=%s;ip=%s;code=%d\n",
                     external_hosts[i], ip, code);
            if (code == 0)
                ip[0] = '\0';
        }

        /* CPU work: parse device records and compute statistics. */
        checksum = poll_child_devices(&rng, &mean, &stddev, &minv, &maxv);

        snprintf(line, sizeof(line),
                 "iter=%d;t=%ld;mean=%.2f;std=%.2f;min=%d;max=%d;crc=%08x\n",
                 iter, now_sec() - start, mean, stddev, minv, maxv,
                 (unsigned int)checksum);

        file_cycle(line, checksum, iter, &rotations);

        elapsed = now_sec() - start;
        if (elapsed >= RUN_SECONDS)
            break;
        {
            long remaining = RUN_SECONDS - elapsed;
            sleep_seconds(remaining < ITER_SLEEP_SEC ? remaining : ITER_SLEEP_SEC);
        }
        elapsed = now_sec() - start;
    }

    return 0;
}
