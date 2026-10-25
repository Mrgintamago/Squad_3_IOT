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

#define VARIATION_SEED   "8bd78b596ea3"
#define RUN_SECONDS      120
#define IO_TIMEOUT_SEC   2
#define FW_VERSION       "1.0.4"
#define TELEMETRY_PORT   9000
#define HTTP_PORT        80
#define ROTATE_BYTES     4096

#define TELEMETRY_DIR    "/tmp/iot_telemetry"
#define LOG_FILE         TELEMETRY_DIR "/readings.log"
#define LOG_ROTATED      TELEMETRY_DIR "/readings.log.1"
#define STATE_FILE       TELEMETRY_DIR "/state.dat"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    uint32_t state;
} prng_t;

/* FNV-1a hash of the variation seed string. */
static uint32_t hash_seed(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    return h ? h : 1u;
}

/* xorshift32 pseudo-random generator. */
static uint32_t prng_next(prng_t *p)
{
    uint32_t x = p->state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    p->state = x;
    return x;
}

/* Bitwise CRC-32 over a buffer (CPU work for the readings). */
static uint32_t crc32_buf(const unsigned char *d, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= d[i];
        for (int k = 0; k < 8; k++) {
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
        }
    }
    return ~c;
}

static double monotonic_seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static void append_line(const char *line)
{
    int fd = open(LOG_FILE, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) {
        return;
    }
    ssize_t w = write(fd, line, strlen(line));
    (void)w;
    close(fd);
}

/* Rotate the log when it grows too large. Only paths inside TELEMETRY_DIR are touched. */
static void maybe_rotate(uint32_t iter)
{
    struct stat st;
    if (stat(LOG_FILE, &st) == 0 && st.st_size > ROTATE_BYTES) {
        rename(LOG_FILE, LOG_ROTATED);
    }
    if (iter % 4 == 0) {
        unlink(LOG_ROTATED);
    }
}

static size_t read_file(const char *path, unsigned char *buf, size_t cap)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        return 0;
    }
    size_t n = fread(buf, 1, cap, f);
    fclose(f);
    return n;
}

/* Reads the log back and computes simple statistics over the temperature field. */
static void analyze_readings(uint32_t *crc_out, double *mean_out, double *var_out, int *count_out)
{
    static unsigned char buf[ROTATE_BYTES + 1024];
    size_t n = read_file(LOG_FILE, buf, sizeof buf - 1);
    buf[n] = '\0';

    *crc_out = crc32_buf(buf, n);

    double sum = 0.0, sumsq = 0.0;
    int cnt = 0;
    for (char *p = strstr((char *)buf, " t="); p; p = strstr(p + 1, " t=")) {
        int v = atoi(p + 3);
        sum += v;
        sumsq += (double)v * (double)v;
        cnt++;
    }

    *count_out = cnt;
    if (cnt > 0) {
        *mean_out = sum / cnt;
        *var_out = sumsq / cnt - (*mean_out) * (*mean_out);
    } else {
        *mean_out = 0.0;
        *var_out = 0.0;
    }
}

static void write_state(uint32_t iter, uint32_t seq, uint32_t crc, int count)
{
    FILE *f = fopen(STATE_FILE, "w");
    if (!f) {
        return;
    }
    fprintf(f, "iter=%u\nseq=%u\ncrc=%08x\ncount=%d\n", iter, seq, crc, count);
    fclose(f);
}

/* Non-blocking connect with a bounded wait. Returns a blocking socket fd or -1. */
static int connect_timeout(const struct sockaddr_in *sa, int secs)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, (const struct sockaddr *)sa, sizeof *sa);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv;
        tv.tv_sec = secs;
        tv.tv_usec = 0;

        if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0) {
            int err = 0;
            socklen_t el = sizeof err;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }

    if (rc < 0) {
        close(fd);
        return -1;
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

static int resolve_ipv4(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL) {
        return -1;
    }
    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

static void send_udp_telemetry(const char *ip, uint16_t port, const char *payload)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return;
    }

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    }
    close(fd);
}

/* Simple HTTP/1.0 GET with bounded reads. Returns bytes received or -1. */
static ssize_t http_get(const struct sockaddr_in *sa, const char *host,
                        const char *path, unsigned char *buf, size_t cap)
{
    int fd = connect_timeout(sa, IO_TIMEOUT_SEC);
    if (fd < 0) {
        return -1;
    }

    char req[512];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: telemetry-agent/1.0\r\n"
                     "Connection: close\r\n\r\n",
                     path, host);
    if (n < 0 || (size_t)n >= sizeof req) {
        close(fd);
        return -1;
    }

    size_t sent = 0;
    while (sent < (size_t)n) {
        ssize_t w = send(fd, req + sent, (size_t)n - sent, 0);
        if (w <= 0) {
            close(fd);
            return -1;
        }
        sent += (size_t)w;
    }

    size_t got = 0;
    time_t deadline = time(NULL) + IO_TIMEOUT_SEC * 2;
    while (got < cap && time(NULL) < deadline) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(fd, &rfds);
        struct timeval tv;
        tv.tv_sec = IO_TIMEOUT_SEC;
        tv.tv_usec = 0;

        if (select(fd + 1, &rfds, NULL, NULL, &tv) <= 0) {
            break;
        }
        ssize_t rd = recv(fd, buf + got, cap - got, 0);
        if (rd <= 0) {
            break;
        }
        got += (size_t)rd;
    }

    close(fd);
    return (ssize_t)got;
}

/* Fetches only a small manifest and compares its version. Never downloads firmware. */
static void check_firmware_manifest(void)
{
    static unsigned char buf[2048];
    struct sockaddr_in sa;

    if (resolve_ipv4("example.com", &sa) != 0) {
        return;
    }
    ssize_t n = http_get(&sa, "example.com", "/fw/manifest.json", buf, sizeof buf - 1);
    if (n <= 0) {
        return;
    }
    buf[n] = '\0';

    char *k = strstr((char *)buf, "\"version\"");
    if (!k) {
        return;
    }
    char *q1 = strchr(k + 9, '"');
    if (!q1) {
        return;
    }
    char *q2 = strchr(q1 + 1, '"');
    if (!q2 || (q2 - (q1 + 1)) >= 16) {
        return;
    }

    char ver[16];
    size_t vlen = (size_t)(q2 - (q1 + 1));
    memcpy(ver, q1 + 1, vlen);
    ver[vlen] = '\0';

    char line[128];
    snprintf(line, sizeof line, "fw manifest version=%s current=%s update=%s\n",
             ver, FW_VERSION, strcmp(ver, FW_VERSION) != 0 ? "available" : "none");
    append_line(line);
}

static void internal_traffic(const char *payload)
{
    for (size_t i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
        const char *ip = internal_hosts[i];
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof sa);
        sa.sin_family = AF_INET;
        sa.sin_port = htons(HTTP_PORT);
        if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
            continue;
        }

        send_udp_telemetry(ip, TELEMETRY_PORT, payload);

        int fd = connect_timeout(&sa, IO_TIMEOUT_SEC);
        if (fd >= 0) {
            close(fd);
        }
    }

    /* One simple HTTP request to the local gateway. */
    struct sockaddr_in gw;
    memset(&gw, 0, sizeof gw);
    gw.sin_family = AF_INET;
    gw.sin_port = htons(HTTP_PORT);
    if (inet_pton(AF_INET, "192.168.1.1", &gw.sin_addr) == 1) {
        static unsigned char resp[512];
        http_get(&gw, "192.168.1.1", "/", resp, sizeof resp);
    }
}

static void external_traffic(uint32_t *bytes_total)
{
    static unsigned char resp[1024];

    for (size_t i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
        struct sockaddr_in sa;
        if (resolve_ipv4(external_hosts[i], &sa) != 0) {
            continue;
        }
        ssize_t n = http_get(&sa, external_hosts[i], "/", resp, sizeof resp);
        if (n > 0) {
            *bytes_total += (uint32_t)n;
        }
    }
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);

    prng_t rng;
    rng.state = hash_seed(VARIATION_SEED);

    mkdir(TELEMETRY_DIR, 0755); /* EEXIST is fine */

    double start = monotonic_seconds();
    uint32_t seq = 0;
    uint32_t iter = 0;
    uint32_t bytes_total = 0;

    for (;;) {
        double elapsed = monotonic_seconds() - start;
        if (elapsed >= RUN_SECONDS) {
            break;
        }

        iter++;
        seq++;

        /* Simulated sensor reading, appended to the log. */
        int temp = 200 + (int)(prng_next(&rng) % 80) - 40;
        unsigned hum = prng_next(&rng) % 100;
        char line[160];
        snprintf(line, sizeof line, "seq=%u t=%d h=%u\n", seq, temp, hum);
        append_line(line);

        maybe_rotate(iter);

        /* Internal network activity. */
        char payload[128];
        snprintf(payload, sizeof payload, "dev=OWRT-%s seq=%u t=%d", VARIATION_SEED, seq, temp);
        internal_traffic(payload);

        /* External DNS lookups and HTTP GETs. */
        external_traffic(&bytes_total);

        /* Firmware manifest check, every fifth iteration. */
        if (iter % 5 == 1) {
            check_firmware_manifest();
        }

        /* Read back and analyse the log, then record state. */
        uint32_t crc = 0;
        double mean = 0.0, var = 0.0;
        int count = 0;
        analyze_readings(&crc, &mean, &var, &count);
        write_state(iter, seq, crc, count);

        printf("iter=%u seq=%u count=%d mean=%.1f var=%.1f crc=%08x bytes=%u\n",
               iter, seq, count, mean / 10.0, var / 100.0, crc, bytes_total);
        fflush(stdout);

        /* Sleep with jitter, but never past the overall run budget. */
        double remaining = RUN_SECONDS - (monotonic_seconds() - start);
        if (remaining <= 0.0) {
            break;
        }
        long sleep_for = 5000 + (long)(prng_next(&rng) % 3000);
        if ((double)sleep_for > remaining * 1000.0) {
            sleep_for = (long)(remaining * 1000.0);
        }
        sleep_ms(sleep_for);
    }

    return 0;
}
