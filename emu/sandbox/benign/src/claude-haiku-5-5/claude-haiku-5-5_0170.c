/*
 * telemetry_node.c - simulated environmental sensor node for OpenWrt (musl).
 * Samples temperature/humidity, keeps a rotating log under /tmp, sends UDP
 * telemetry, and performs periodic connectivity checks. Runs for ~120 s.
 */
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
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS         120
#define SAMPLE_INTERVAL     3
#define SEED                0x26382e582628ULL
#define IO_TIMEOUT_SEC      2
#define CONNECT_TIMEOUT_MS  2000
#define TELEMETRY_UDP_PORT  5683
#define HISTORY_LEN         64
#define DEVICE_ID           "env-node-07"

#define LOG_DIR             "/tmp/telemetry"
#define LOG_FILE            "/tmp/telemetry/readings.log"
#define LOG_OLD             "/tmp/telemetry/readings.log.old"
#define STATE_FILE          "/tmp/telemetry/state.dat"
#define LOG_ROTATE_BYTES    4096

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

typedef struct {
    double temp_c;
    double humidity;
} sample_t;

typedef struct {
    unsigned long n;
    double mean_t, m2_t;
    double mean_h, m2_h;
    double min_t, max_t;
} stats_t;

static uint64_t rng_state = SEED;

/* xorshift64*: deterministic for a given seed */
static uint32_t rng_next(void)
{
    rng_state ^= rng_state >> 12;
    rng_state ^= rng_state << 25;
    rng_state ^= rng_state >> 27;
    return (uint32_t)((rng_state * 0x2545F4914F6CDD1DULL) >> 32);
}

static double rng_unit(void)
{
    return (double)rng_next() / 4294967296.0;
}

/* ---------- sensors ---------- */

static void sensor_read(unsigned long tick, sample_t *s)
{
    int phase = (int)(tick % 40);
    double tri = (phase < 20) ? (double)phase : (double)(40 - phase);

    s->temp_c = 18.0 + tri * 0.2 + (rng_unit() - 0.5) * 0.6;
    s->humidity = 45.0 + (tri - 10.0) * 0.5 + (rng_unit() - 0.5) * 2.0;
}

static void stats_add(stats_t *st, const sample_t *s)
{
    double dt, dh;

    st->n++;
    if (st->n == 1) {
        st->min_t = st->max_t = s->temp_c;
    } else {
        if (s->temp_c < st->min_t) st->min_t = s->temp_c;
        if (s->temp_c > st->max_t) st->max_t = s->temp_c;
    }

    /* Welford's online mean/variance */
    dt = s->temp_c - st->mean_t;
    st->mean_t += dt / (double)st->n;
    st->m2_t += dt * (s->temp_c - st->mean_t);

    dh = s->humidity - st->mean_h;
    st->mean_h += dh / (double)st->n;
    st->m2_h += dh * (s->humidity - st->mean_h);
}

/* ---------- checksums and CPU work ---------- */

static uint32_t crc32_update(uint32_t crc, const unsigned char *p, size_t n)
{
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static uint32_t cpu_work(const sample_t *hist, size_t count)
{
    uint32_t acc = 0;

    for (size_t i = 0; i < count; i++) {
        int32_t t = (int32_t)(hist[i].temp_c * 100.0);
        int32_t h = (int32_t)(hist[i].humidity * 100.0);

        acc = acc * 31u + (uint32_t)t;
        acc ^= (uint32_t)h + (acc << 7) + (acc >> 3);
    }
    for (int r = 0; r < 200; r++)
        acc = acc * 1664525u + 1013904223u;

    return acc;
}

/* ---------- file handling (only under /tmp/telemetry) ---------- */

static void ensure_dir(void)
{
    if (mkdir(LOG_DIR, 0700) < 0 && errno != EEXIST) {
        /* logging is best effort */
    }
}

static long file_size(const char *path)
{
    struct stat st;

    if (stat(path, &st) < 0)
        return 0;
    return (long)st.st_size;
}

static void append_line(const char *line)
{
    int fd = open(LOG_FILE, O_WRONLY | O_CREAT | O_APPEND, 0600);

    if (fd < 0)
        return;
    if (write(fd, line, strlen(line)) < 0) {
        /* ignore */
    }
    close(fd);
}

static void rotate_log_if_needed(void)
{
    if (file_size(LOG_FILE) > LOG_ROTATE_BYTES)
        rename(LOG_FILE, LOG_OLD);
}

/* Read the log back and return a CRC over its contents and its line count. */
static uint32_t readback_log(size_t *lines_out)
{
    unsigned char buf[512];
    uint32_t crc = 0;
    size_t lines = 0;
    ssize_t n;
    int fd = open(LOG_FILE, O_RDONLY);

    if (fd < 0) {
        *lines_out = 0;
        return 0;
    }
    while ((n = read(fd, buf, sizeof buf)) > 0) {
        crc = crc32_update(crc, buf, (size_t)n);
        for (ssize_t i = 0; i < n; i++)
            if (buf[i] == '\n')
                lines++;
    }
    close(fd);

    *lines_out = lines;
    return crc;
}

static unsigned long load_state(void)
{
    unsigned long seq = 0;
    FILE *fp = fopen(STATE_FILE, "r");

    if (fp) {
        if (fscanf(fp, "seq %lu", &seq) != 1)
            seq = 0;
        fclose(fp);
    }
    return seq;
}

static void save_state(unsigned long seq, uint32_t last_crc, size_t lines)
{
    FILE *fp = fopen(STATE_FILE, "w");

    if (!fp)
        return;
    fprintf(fp, "seq %lu\nlast_crc %08lx\nlines %lu\n",
            seq, (unsigned long)last_crc, (unsigned long)lines);
    fclose(fp);
}

/* ---------- networking with timeouts ---------- */

static int make_addr(const char *ip, uint16_t port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static void set_io_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
}

/* Non-blocking connect bounded by ms milliseconds. Returns 0 on success. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0)
        return -1;
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1) {
            int err = 0;
            socklen_t el = sizeof err;

            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            if (err) {
                errno = err;
                rc = -1;
            } else {
                rc = 0;
            }
        } else {
            errno = ETIMEDOUT;
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

/* Send UDP telemetry. Fire-and-forget; errors are ignored. */
static void send_udp_telemetry(const char *ip, const char *msg, size_t len)
{
    struct sockaddr_in sa;
    int fd;

    if (make_addr(ip, TELEMETRY_UDP_PORT, &sa) < 0)
        return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    set_io_timeouts(fd);
    sendto(fd, msg, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/*
 * Connect, optionally send a request, read a short reply.
 * Returns bytes read (>= 0) or -1 if the connection failed.
 */
static int tcp_request(const struct sockaddr *sa, socklen_t slen,
                       const char *req, char *resp, size_t resp_size)
{
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    int n = 0;

    if (fd < 0)
        return -1;
    set_io_timeouts(fd);

    if (connect_timeout(fd, sa, slen, CONNECT_TIMEOUT_MS) < 0) {
        close(fd);
        return -1;
    }
    if (req && send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }
    if (resp && resp_size > 1) {
        ssize_t r = recv(fd, resp, resp_size - 1, 0);
        n = r > 0 ? (int)r : 0;
        resp[n] = '\0';
    }
    close(fd);
    return n;
}

/* Plain HTTP GET; returns a CRC of the reply (0 on failure). */
static uint32_t http_get(const struct sockaddr *sa, socklen_t slen,
                         const char *host, const char *path)
{
    char req[256];
    char resp[512];
    int n;

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: " DEVICE_ID "/1.2\r\n"
             "Connection: close\r\n\r\n",
             path, host);

    n = tcp_request(sa, slen, req, resp, sizeof resp);
    if (n <= 0)
        return 0;
    return crc32_update(0, (const unsigned char *)resp, (size_t)n);
}

/* Resolve a host and run an HTTP GET against the first reachable address. */
static uint32_t external_check(const char *host)
{
    struct addrinfo hints, *res = NULL, *ai;
    uint32_t crc = 0;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    /* musl's resolver applies its own timeouts from resolv.conf */
    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || !res)
        return 0;

    for (ai = res; ai; ai = ai->ai_next) {
        crc = http_get(ai->ai_addr, ai->ai_addrlen, host, "/");
        if (crc != 0)
            break;
    }
    freeaddrinfo(res);
    return crc;
}

/* ---------- main loop ---------- */

int main(void)
{
    sample_t history[HISTORY_LEN];
    stats_t stats;
    unsigned long seq;
    unsigned long iter = 0;
    time_t start;
    uint32_t last_crc = 0;
    size_t last_lines = 0;

    signal(SIGPIPE, SIG_IGN);
    ensure_dir();

    memset(&stats, 0, sizeof stats);
    memset(history, 0, sizeof history);
    seq = load_state();
    start = time(NULL);

    while (time(NULL) - start < RUN_SECONDS) {
        sample_t s;
        char payload[320];
        char packet[352];
        uint32_t mix, crc;
        size_t hcount;
        time_t now = time(NULL);

        /* sample and compute */
        sensor_read(seq, &s);
        stats_add(&stats, &s);
        history[seq % HISTORY_LEN] = s;
        hcount = seq + 1 < HISTORY_LEN ? (size_t)(seq + 1) : HISTORY_LEN;
        mix = cpu_work(history, hcount);

        snprintf(payload, sizeof payload,
                 "dev=%s,seq=%lu,ts=%ld,t=%.2f,h=%.2f,tmin=%.2f,tmax=%.2f,"
                 "tmean=%.2f,hmean=%.2f,mix=%08lx",
                 DEVICE_ID, seq, (long)now, s.temp_c, s.humidity,
                 stats.min_t, stats.max_t, stats.mean_t, stats.mean_h,
                 (unsigned long)mix);
        crc = crc32_update(0, (const unsigned char *)payload, strlen(payload));
        snprintf(packet, sizeof packet, "%s,crc=%08lx\n",
                 payload, (unsigned long)crc);

        /* local log: append, rotate, read back */
        append_line(packet);
        rotate_log_if_needed();
        if (seq % 5 == 4) {
            last_crc = readback_log(&last_lines);
            if (iter % 10 == 9)
                unlink(LOG_OLD);
        }

        /* UDP telemetry to internal endpoints */
        for (size_t i = 0; i < N_INTERNAL; i++)
            send_udp_telemetry(internal_hosts[i], packet, strlen(packet));

        /* TCP connection attempts and a simple HTTP request, internal */
        if (seq % 3 == 0) {
            struct sockaddr_in sa;
            if (make_addr("172.50.0.1", 8080, &sa) == 0)
                tcp_request((struct sockaddr *)&sa, sizeof sa, NULL, NULL, 0);
            if (make_addr("172.50.0.2", 8080, &sa) == 0)
                tcp_request((struct sockaddr *)&sa, sizeof sa, NULL, NULL, 0);
        }
        if (seq % 3 == 1) {
            struct sockaddr_in sa;
            if (make_addr("192.168.1.1", 80, &sa) == 0) {
                char path[96];
                snprintf(path, sizeof path, "/cgi-bin/telemetry?dev=%s&seq=%lu",
                         DEVICE_ID, seq);
                crc ^= http_get((struct sockaddr *)&sa, sizeof sa,
                                "192.168.1.1", path);
            }
        }

        /* external DNS lookup and HTTP GET, periodically */
        if (seq % 4 == 2) {
            for (size_t i = 0; i < N_EXTERNAL; i++)
                crc ^= external_check(external_hosts[i]);
        }

        save_state(seq, crc, last_lines);

        seq++;
        iter++;

        /* sleep between iterations, never past the run budget */
        {
            long elapsed = (long)(time(NULL) - start);
            long remaining = RUN_SECONDS - elapsed;
            if (remaining > 0)
                sleep((unsigned)(remaining < SAMPLE_INTERVAL ? remaining : SAMPLE_INTERVAL));
        }
    }

    save_state(seq, last_crc, last_lines);
    return 0;
}
