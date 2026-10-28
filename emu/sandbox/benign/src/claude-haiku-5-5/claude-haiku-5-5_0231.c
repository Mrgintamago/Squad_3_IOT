#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS        120
#define LOOP_SLEEP_SEC     5
#define DATA_DIR           "/tmp/iotdev"
#define LOG_PATH           DATA_DIR "/device.log"
#define STATE_PATH         DATA_DIR "/state.txt"
#define READINGS_PATH      DATA_DIR "/readings.csv"
#define LOG_ROTATE_BYTES   8192L
#define LOG_TAIL_BYTES     1024L
#define NET_TIMEOUT_SEC    2
#define READINGS_PER_CYCLE 16
#define UDP_TELEMETRY_PORT 5140
#define TCP_PROBE_PORT     8883
#define HTTP_PORT          80
#define SEED               0x60dc537ba4aeULL

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static time_t start_time;
static uint64_t rng_state = SEED;

/* ---------- small utilities ---------- */

static long elapsed_sec(void)
{
    return (long)(time(NULL) - start_time);
}

static uint32_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static uint32_t fnv1a(const unsigned char *data, size_t len)
{
    uint32_t h = 2166136261u;
    size_t i;
    for (i = 0; i < len; i++) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h;
}

static void ensure_data_dir(void)
{
    /* Failure (already exists) is fine. */
    mkdir(DATA_DIR, 0700);
}

/* ---------- device log ---------- */

static void log_line(const char *msg)
{
    struct stat st;
    FILE *f;
    time_t now = time(NULL);
    char ts[32];

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        rename(LOG_PATH, LOG_PATH ".1");
    }

    f = fopen(LOG_PATH, "a");
    if (!f) {
        return;
    }
    strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", localtime(&now));
    fprintf(f, "[%s] %s\n", ts, msg);
    fclose(f);
}

/* Read up to LOG_TAIL_BYTES from the end of the device log. */
static size_t read_log_tail(unsigned char *buf, size_t cap)
{
    FILE *f;
    long size, off, want;
    size_t got = 0;

    f = fopen(LOG_PATH, "rb");
    if (!f) {
        return 0;
    }
    if (fseek(f, 0, SEEK_END) == 0) {
        size = ftell(f);
        want = size < LOG_TAIL_BYTES ? size : LOG_TAIL_BYTES;
        if ((size_t)want > cap) {
            want = (long)cap;
        }
        off = size - want;
        if (fseek(f, off, SEEK_SET) == 0) {
            got = fread(buf, 1, (size_t)want, f);
        }
    }
    fclose(f);
    return got;
}

/* ---------- state file ---------- */

static uint32_t load_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned long v = 0;

    if (f) {
        if (fscanf(f, "%lu", &v) != 1) {
            v = 0;
        }
        fclose(f);
    }
    return (uint32_t)v;
}

static void save_state(uint32_t iter)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) {
        return;
    }
    fprintf(f, "%u\n", iter);
    fclose(f);
}

/* ---------- sensor readings: write, read back, statistics ---------- */

static void do_readings(uint32_t iter)
{
    FILE *f;
    int i;
    char line[64];
    long long sum = 0, sumsq = 0;
    long count = 0, vmin = 0, vmax = 0;
    unsigned int it, idx;
    int val;

    /* Append this cycle's readings. */
    f = fopen(READINGS_PATH, "a");
    if (f) {
        for (i = 0; i < READINGS_PER_CYCLE; i++) {
            int v = 200 + (int)(rng_next() % 100);   /* 20.0 .. 30.0 degC, x10 */
            fprintf(f, "%u,%d,%d\n", iter, i, v);
        }
        fclose(f);
    }

    /* Read everything back and compute simple statistics. */
    f = fopen(READINGS_PATH, "r");
    if (f) {
        while (fgets(line, sizeof line, f)) {
            if (sscanf(line, "%u,%u,%d", &it, &idx, &val) == 3) {
                if (count == 0) {
                    vmin = vmax = val;
                } else {
                    if (val < vmin) vmin = val;
                    if (val > vmax) vmax = val;
                }
                sum += val;
                sumsq += (long long)val * val;
                count++;
            }
        }
        fclose(f);
    }

    if (count > 0) {
        long long mean = sum / count;
        long long var = sumsq / count - mean * mean;
        char msg[160];
        snprintf(msg, sizeof msg,
                 "readings n=%ld mean=%lld var=%lld min=%ld max=%ld",
                 count, mean, var, vmin, vmax);
        log_line(msg);
    }

    /* Rotate: drop the readings file every fourth cycle. */
    if (iter % 4 == 0) {
        remove(READINGS_PATH);
    }
}

/* ---------- checksums over the log tail ---------- */

static uint32_t do_checksum(uint32_t iter)
{
    unsigned char buf[LOG_TAIL_BYTES];
    size_t n = read_log_tail(buf, sizeof buf);
    uint32_t crc = fnv1a(buf, n);
    char msg[96];

    snprintf(msg, sizeof msg, "log tail checksum iter=%u bytes=%lu crc=%08lx",
             iter, (unsigned long)n, (unsigned long)crc);
    log_line(msg);
    return crc;
}

/* ---------- networking (all operations have finite timeouts) ---------- */

/* Connect with a timeout. Leaves fd in blocking mode on success. */
static int connect_timed(int fd, const struct sockaddr *sa, socklen_t len)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc, err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        return -1;
    }

    rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        return -1;
    }

    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = NET_TIMEOUT_SEC;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            return -1;
        }
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0) {
            return -1;
        }
    }

    if (fcntl(fd, F_SETFL, flags) < 0) {
        return -1;
    }
    return 0;
}

static void set_io_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
}

/* Fire-and-forget UDP telemetry datagram. */
static void udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0) {
        return;
    }
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(UDP_TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    }
    close(fd);
}

/* TCP connection attempt; result only, no data exchanged. */
static int tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int ok = -1;

    if (fd < 0) {
        return -1;
    }
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((unsigned short)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        if (connect_timed(fd, (struct sockaddr *)&sa, sizeof sa) == 0) {
            ok = 0;
        }
    }
    close(fd);
    return ok;
}

/* Resolve a host name and return the first IPv4 result, or -1. */
static int resolve_ipv4(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, NULL, &hints, &res);
    if (rc != 0 || !res) {
        if (res) freeaddrinfo(res);
        return -1;
    }
    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

/* Simple HTTP/1.0 GET on port 80. Returns bytes received, or -1. */
static long http_get(const char *host, const struct sockaddr_in *addr, const char *path)
{
    struct sockaddr_in sa = *addr;
    char req[512];
    char buf[256];
    long total = 0;
    ssize_t r;
    int n, fd;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    set_io_timeouts(fd);
    sa.sin_port = htons(HTTP_PORT);

    if (connect_timed(fd, (struct sockaddr *)&sa, sizeof sa) != 0) {
        close(fd);
        return -1;
    }

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iotdev/1.0\r\n"
                 "Connection: close\r\n\r\n", path, host);
    if (n <= 0 || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    while ((r = recv(fd, buf, sizeof buf, 0)) > 0 && total < 4096) {
        total += r;
    }
    close(fd);
    return total > 0 ? total : -1;
}

static void do_network(uint32_t iter, uint32_t tail_crc)
{
    unsigned char tail[LOG_TAIL_BYTES];
    size_t i;
    char payload[192];
    char msg[160];
    struct sockaddr_in sa;
    long got;
    size_t n;

    /* Sync: send a short tail of the device log to the internal collector. */
    n = read_log_tail(tail, sizeof tail);
    snprintf(payload, sizeof payload,
             "telemetry iter=%u crc=%08lx tail=%lu", iter,
             (unsigned long)tail_crc, (unsigned long)n);
    udp_telemetry(internal_hosts[0], payload);

    /* Internal addresses: TCP probe and HTTP request. */
    for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
        int rc = tcp_probe(internal_hosts[i], TCP_PROBE_PORT);
        snprintf(msg, sizeof msg, "tcp probe %s:%d %s",
                 internal_hosts[i], TCP_PROBE_PORT, rc == 0 ? "open" : "unreachable");
        log_line(msg);
    }

    if (resolve_ipv4(internal_hosts[2], &sa) == 0) {
        got = http_get(internal_hosts[2], &sa, "/status");
        snprintf(msg, sizeof msg, "http GET %s/status bytes=%ld",
                 internal_hosts[2], got);
        log_line(msg);
    }

    /* External hosts: DNS lookup, then HTTP GET on port 80. */
    for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
        if (resolve_ipv4(external_hosts[i], &sa) != 0) {
            snprintf(msg, sizeof msg, "dns lookup %s failed", external_hosts[i]);
            log_line(msg);
            continue;
        }
        got = http_get(external_hosts[i], &sa, "/");
        snprintf(msg, sizeof msg, "http GET %s bytes=%ld", external_hosts[i], got);
        log_line(msg);
    }
}

/* ---------- main loop ---------- */

int main(void)
{
    uint32_t iter, crc;
    long left;

    start_time = time(NULL);
    ensure_data_dir();

    iter = load_state();
    log_line("device task start");

    while (elapsed_sec() < RUN_SECONDS) {
        iter++;

        do_readings(iter);
        crc = do_checksum(iter);
        do_network(iter, crc);
        save_state(iter);

        left = RUN_SECONDS - elapsed_sec();
        if (left <= 0) {
            break;
        }
        sleep((unsigned int)(left < LOOP_SLEEP_SEC ? left : LOOP_SLEEP_SEC));
    }

    log_line("device task stop");
    return 0;
}
