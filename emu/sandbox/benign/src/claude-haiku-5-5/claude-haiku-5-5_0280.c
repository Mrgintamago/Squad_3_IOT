#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <errno.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS        120
#define TELEMETRY_PORT     5683
#define HTTP_PORT          80
#define CONNECT_TIMEOUT_S  2
#define IO_TIMEOUT_S       2
#define LOG_PATH           "/tmp/iot_telemetry.log"
#define LOG_ROLL_PATH      "/tmp/iot_telemetry.log.1"
#define STATE_PATH         "/tmp/iot_node_state.txt"
#define LOG_ROLL_BYTES     4096L
#define DEVICE_ID          "node-17435979"
#define SEED               0x17435979edfbULL

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

/* ---------- PRNG (xorshift64*) for simulated sensors ---------- */
static uint64_t rng_state = SEED;

static uint64_t rng_next(void)
{
    uint64_t x = rng_state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng_state = x;
    return x * 2685821657736338717ULL;
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 11) / 9007199254740992.0;
}

/* ---------- running statistics (Welford) ---------- */
typedef struct {
    unsigned n;
    double mean;
    double m2;
} stats_t;

static void stats_add(stats_t *st, double x)
{
    double delta;

    st->n++;
    delta = x - st->mean;
    st->mean += delta / st->n;
    st->m2 += delta * (x - st->mean);
}

static double stats_variance(const stats_t *st)
{
    return st->n > 1 ? st->m2 / (st->n - 1) : 0.0;
}

/* ---------- checksum ---------- */
static uint32_t fletcher32(const unsigned char *data, size_t len)
{
    uint32_t c0 = 0, c1 = 0;
    size_t i;

    for (i = 0; i < len; i++) {
        c0 = (c0 + data[i]) % 65535u;
        c1 = (c1 + c0) % 65535u;
    }
    return (c1 << 16) | c0;
}

/* ---------- socket helpers ---------- */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags, err = 0, rc, ok = -1;
    socklen_t elen = sizeof(err);
    fd_set wfds;
    struct timeval tv;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, len);
    if (rc == 0) {
        ok = 0;
    } else if (errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0 &&
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) == 0 &&
            err == 0)
            ok = 0;
    }

    fcntl(fd, F_SETFL, flags);
    return ok;
}

static void set_io_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = IO_TIMEOUT_S;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

/* Sends a request to an internal IPv4 address and returns bytes received. */
static size_t tcp_exchange(const char *ip, int port, const char *req,
                           unsigned char *resp, size_t rlen)
{
    struct sockaddr_in dst;
    ssize_t n;
    size_t got = 0;
    int fd;

    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &dst.sin_addr) != 1)
        return 0;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return 0;

    set_io_timeouts(fd);
    if (connect_timeout(fd, (struct sockaddr *)&dst, sizeof(dst), CONNECT_TIMEOUT_S) == 0) {
        if (send(fd, req, strlen(req), 0) > 0) {
            n = recv(fd, resp, rlen, 0);
            if (n > 0)
                got = (size_t)n;
        }
    }
    close(fd);
    return got;
}

/* Fire-and-forget UDP telemetry datagram. */
static void udp_telemetry(const char *ip, const char *payload, size_t len)
{
    struct sockaddr_in dst;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &dst.sin_addr) == 1)
        sendto(fd, payload, len, 0, (struct sockaddr *)&dst, sizeof(dst));

    close(fd);
}

/* Resolves a hostname and performs an HTTP GET on port 80.
 * The resolver applies its own timeout from resolv.conf. */
static size_t http_get_host(const char *host, unsigned char *resp, size_t rlen)
{
    struct addrinfo hints, *res = NULL, *ai;
    struct sockaddr_in sa;
    char req[256];
    size_t got = 0;
    ssize_t n;
    int fd;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0)
        return 0;

    snprintf(req, sizeof(req),
             "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: %s/1.0\r\nConnection: close\r\n\r\n",
             host, DEVICE_ID);

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        memcpy(&sa, ai->ai_addr, sizeof(sa));
        sa.sin_port = htons(HTTP_PORT);

        fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0)
            continue;

        set_io_timeouts(fd);
        if (connect_timeout(fd, (struct sockaddr *)&sa, sizeof(sa), CONNECT_TIMEOUT_S) == 0) {
            if (send(fd, req, strlen(req), 0) > 0) {
                n = recv(fd, resp, rlen, 0);
                if (n > 0)
                    got = (size_t)n;
            }
            close(fd);
            break;
        }
        close(fd);
    }

    freeaddrinfo(res);
    return got;
}

/* ---------- file helpers (all paths under /tmp) ---------- */
static void append_line(const char *path, const char *line)
{
    FILE *f = fopen(path, "a");

    if (!f)
        return;
    fputs(line, f);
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
    if (file_size(LOG_PATH) > LOG_ROLL_BYTES) {
        remove(LOG_ROLL_PATH);
        rename(LOG_PATH, LOG_ROLL_PATH);
    }
}

static uint32_t readback_checksum(const char *path, unsigned *lines)
{
    char buf[256];
    uint32_t sum = 0;
    unsigned count = 0;
    FILE *f = fopen(path, "r");

    if (!f) {
        *lines = 0;
        return 0;
    }
    while (fgets(buf, sizeof(buf), f)) {
        sum ^= fletcher32((const unsigned char *)buf, strlen(buf));
        count++;
    }
    fclose(f);
    *lines = count;
    return sum;
}

static void save_state(unsigned seq, double temp, double hum, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "device=%s seq=%u temp=%.2f hum=%.2f crc=%08lx\n",
            DEVICE_ID, seq, temp, hum, (unsigned long)crc);
    fclose(f);
}

static int load_state(unsigned *seq)
{
    char buf[128];
    int ok = 0;
    FILE *f = fopen(STATE_PATH, "r");

    if (!f)
        return 0;
    if (fgets(buf, sizeof(buf), f) && sscanf(buf, "device=%*s seq=%u", seq) == 1)
        ok = 1;
    fclose(f);
    return ok;
}

/* ---------- sensor simulation and parsing ---------- */
static void read_sensors(double *temp, double *hum)
{
    static double t_base = 21.0;
    static double h_base = 45.0;

    t_base += (rng_unit() - 0.5) * 0.2;
    h_base += (rng_unit() - 0.5) * 0.5;
    if (t_base < 15.0) t_base = 15.0;
    if (t_base > 30.0) t_base = 30.0;
    if (h_base < 30.0) h_base = 30.0;
    if (h_base > 70.0) h_base = 70.0;

    *temp = t_base + (rng_unit() - 0.5) * 0.4;
    *hum = h_base + (rng_unit() - 0.5) * 1.0;
}

static int parse_reading(const char *line, unsigned *seq, double *temp, double *hum)
{
    return sscanf(line, "dev=%*s seq=%u t=%lf h=%lf", seq, temp, hum) == 3;
}

/* ---------- main ---------- */
int main(void)
{
    time_t start = time(NULL);
    unsigned seq = 0;
    stats_t tstat = { 0, 0.0, 0.0 };
    stats_t hstat = { 0, 0.0, 0.0 };
    unsigned char rbuf[512];
    char line[256];
    char msg[256];
    char req[512];
    unsigned i, nlines = 0;

    if (load_state(&seq))
        ;  /* resume sequence numbering from previous run */

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        double temp, hum, pt, ph;
        unsigned pseq = 0;
        uint32_t crc;
        int secs_left;

        seq++;
        read_sensors(&temp, &hum);
        stats_add(&tstat, temp);
        stats_add(&hstat, hum);

        snprintf(line, sizeof(line), "dev=%s seq=%u t=%.2f h=%.2f\n",
                 DEVICE_ID, seq, temp, hum);

        if (parse_reading(line, &pseq, &pt, &ph) == 3) {
            crc = fletcher32((const unsigned char *)line, strlen(line));
            append_line(LOG_PATH, line);
            save_state(pseq, pt, ph, crc);
        } else {
            crc = 0;
        }

        rotate_log_if_needed();

        /* Telemetry to internal addresses: UDP datagram, plus TCP exchange on alternating hosts. */
        snprintf(msg, sizeof(msg), "%s crc=%08lx", line, (unsigned long)crc);
        for (i = 0; i < N_INTERNAL; i++) {
            udp_telemetry(internal_hosts[i], msg, strlen(msg));

            if (((seq + i) % 2) == 0) {
                snprintf(req, sizeof(req),
                         "POST /telemetry HTTP/1.0\r\nHost: %s\r\n"
                         "Content-Length: %lu\r\nConnection: close\r\n\r\n%s",
                         internal_hosts[i], (unsigned long)strlen(msg), msg);
                if (tcp_exchange(internal_hosts[i], HTTP_PORT, req, rbuf, sizeof(rbuf)) > 0)
                    crc ^= fletcher32(rbuf, sizeof(rbuf));
            }
        }

        /* External lookups and HTTP GETs every third iteration. */
        if (seq % 3 == 0) {
            for (i = 0; i < N_EXTERNAL; i++) {
                size_t got = http_get_host(external_hosts[i], rbuf, sizeof(rbuf));
                if (got > 0)
                    crc ^= fletcher32(rbuf, got);
            }
        }

        /* Periodic read-back of the log for integrity accounting. */
        if (seq % 5 == 0) {
            uint32_t sum = readback_checksum(LOG_PATH, &nlines);
            snprintf(msg, sizeof(msg), "readback seq=%u lines=%u sum=%08lx\n",
                     seq, nlines, (unsigned long)sum);
            append_line(LOG_PATH, msg);
        }

        /* Drop stale rolled log every tenth iteration. */
        if (seq % 10 == 0)
            remove(LOG_ROLL_PATH);

        secs_left = RUN_SECONDS - (int)difftime(time(NULL), start);
        if (secs_left > 0)
            sleep(secs_left < 2 ? (unsigned)secs_left : 2u);
    }

    snprintf(msg, sizeof(msg), "summary dev=%s n=%u t_var=%.4f h_var=%.4f\n",
             DEVICE_ID, tstat.n, stats_variance(&tstat), stats_variance(&hstat));
    append_line(LOG_PATH, msg);

    return 0;
}
