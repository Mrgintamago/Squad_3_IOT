#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS          120
#define SLEEP_STEP_SEC       3
#define IO_TIMEOUT_SEC      2
#define CONNECT_TIMEOUT_SEC 2
#define BATCH_LIMIT         16
#define MSG_MAX             256
#define LOG_MAX_BYTES       4096
#define HTTP_READ_MAX      1024
#define UDP_PORT            1883
#define TCP_PORT            1883
#define HTTP_PORT           80

#define READINGS_PATH       "/tmp/iot_readings.log"
#define ARCHIVE_PATH        "/tmp/iot_readings.1.log"
#define STATE_PATH          "/tmp/iot_state.dat"

#define SEED_VARIATION      0x8ef412969882ULL

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

struct batch {
    char msg[BATCH_LIMIT][MSG_MAX];
    int  count;
};

struct stats {
    unsigned long long seq;
    unsigned long long batches_sent;
    unsigned long long udp_sent;
    unsigned long long tcp_ok;
    unsigned long long http_ok;
    unsigned long long dns_ok;
    unsigned long long failures;
};

static uint32_t crc_table[256];
static uint64_t rng_state = SEED_VARIATION;

/* ---------- small utilities ---------- */

static void crc_init(void)
{
    uint32_t i, j, c;
    for (i = 0; i < 256; i++) {
        c = i;
        for (j = 0; j < 8; j++)
            c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        crc_table[i] = c;
    }
}

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t c = 0xFFFFFFFFu;
    size_t i;
    for (i = 0; i < len; i++)
        c = crc_table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

static uint32_t rng_next(void)
{
    /* xorshift64, seeded from the variation constant */
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state & 0xFFFFFFFFu);
}

static double rng_unit(void)
{
    return (double)rng_next() / 4294967296.0;
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a;
    double y = *(const double *)b;
    return (x > y) - (x < y);
}

/* ---------- sensor / batch handling ---------- */

static void make_reading(struct batch *b, unsigned long long seq, int sensor)
{
    double temp = 18.0 + rng_unit() * 12.0;
    double hum  = 35.0 + rng_unit() * 40.0;
    snprintf(b->msg[b->count], MSG_MAX,
             "devices/node%d/telemetry seq=%llu temp=%.2f hum=%.1f ts=%ld\n",
             sensor, seq, temp, hum, (long)time(NULL));
    b->count++;
}

static void append_readings(const struct batch *b)
{
    FILE *fp = fopen(READINGS_PATH, "a");
    int i;
    if (!fp)
        return;
    for (i = 0; i < b->count; i++)
        fputs(b->msg[i], fp);
    fclose(fp);
}

static void rotate_log_if_needed(void)
{
    struct stat st;
    if (stat(READINGS_PATH, &st) == 0 && st.st_size > LOG_MAX_BYTES) {
        rename(READINGS_PATH, ARCHIVE_PATH);
    }
}

static uint32_t read_tail_checksum(const char *path, long *lines_out)
{
    static unsigned char buf[LOG_MAX_BYTES * 2];
    FILE *fp = fopen(path, "rb");
    size_t n;
    long lines = 0;
    size_t i;
    uint32_t crc = 0;

    if (lines_out)
        *lines_out = 0;
    if (!fp)
        return 0;

    n = fread(buf, 1, sizeof buf, fp);
    fclose(fp);

    for (i = 0; i < n; i++)
        if (buf[i] == '\n')
            lines++;

    crc = crc32_buf(buf, n);
    if (lines_out)
        *lines_out = lines;
    return crc;
}

static void write_state(const struct stats *s)
{
    FILE *fp = fopen(STATE_PATH, "w");
    if (!fp)
        return;
    fprintf(fp, "seq=%llu\nbatches=%llu\nudp=%llu\ntcp_ok=%llu\nhttp_ok=%llu\ndns_ok=%llu\nfail=%llu\n",
            s->seq, s->batches_sent, s->udp_sent, s->tcp_ok,
            s->http_ok, s->dns_ok, s->failures);
    fclose(fp);
}

/* ---------- networking (all bounded by timeouts) ---------- */

static int tcp_connect_timeout(const char *host, const char *port)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family   = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        int s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        int flags, rc;
        struct timeval tv;

        if (s < 0)
            continue;

        flags = fcntl(s, F_GETFL, 0);
        fcntl(s, F_SETFL, flags | O_NONBLOCK);

        rc = connect(s, ai->ai_addr, ai->ai_addrlen);
        if (rc < 0 && errno == EINPROGRESS) {
            fd_set wfds;
            int err = 0;
            socklen_t len = sizeof err;

            tv.tv_sec  = CONNECT_TIMEOUT_SEC;
            tv.tv_usec = 0;
            FD_ZERO(&wfds);
            FD_SET(s, &wfds);

            if (select(s + 1, NULL, &wfds, NULL, &tv) > 0) {
                getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &len);
                if (err == 0)
                    rc = 0;
            }
        }

        if (rc == 0) {
            struct timeval io;
            fcntl(s, F_SETFL, flags);
            io.tv_sec  = IO_TIMEOUT_SEC;
            io.tv_usec = 0;
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
            setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
            fd = s;
            break;
        }
        close(s);
    }

    freeaddrinfo(res);
    return fd;
}

static int http_get(const char *host, const char *label, struct stats *st)
{
    char req[512];
    char resp[HTTP_READ_MAX];
    size_t total = 0;
    int fd, n;

    fd = tcp_connect_timeout(host, "80");
    if (fd < 0) {
        st->failures++;
        return -1;
    }

    snprintf(req, sizeof req,
             "GET /?src=%s HTTP/1.0\r\nHost: %s\r\nUser-Agent: node-telemetry/1.0\r\nConnection: close\r\n\r\n",
             label, host);

    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        st->failures++;
        return -1;
    }

    while (total < sizeof resp - 1) {
        n = (int)recv(fd, resp + total, sizeof resp - 1 - total, 0);
        if (n <= 0)
            break;
        total += (size_t)n;
    }
    resp[total] = '\0';
    close(fd);

    if (total > 0) {
        st->http_ok++;
        return (int)total;
    }
    st->failures++;
    return -1;
}

static void udp_telemetry(const char *host, const char *payload, size_t len, struct stats *st)
{
    struct addrinfo hints, *res = NULL;
    int fd;

    memset(&hints, 0, sizeof hints);
    hints.ai_family   = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;

    if (getaddrinfo(host, NULL, &hints, &res) != 0) {
        st->failures++;
        return;
    }

    fd = socket(res->ai_family, SOCK_DGRAM, 0);
    if (fd >= 0) {
        struct timeval io;
        io.tv_sec  = IO_TIMEOUT_SEC;
        io.tv_usec = 0;
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);

        if (res->ai_family == AF_INET)
            ((struct sockaddr_in *)res->ai_addr)->sin_port = htons(UDP_PORT);
        else if (res->ai_family == AF_INET6)
            ((struct sockaddr_in6 *)res->ai_addr)->sin6_port = htons(UDP_PORT);

        if (sendto(fd, payload, len, 0, res->ai_addr, res->ai_addrlen) >= 0)
            st->udp_sent++;
        else
            st->failures++;
        close(fd);
    } else {
        st->failures++;
    }
    freeaddrinfo(res);
}

static void tcp_attempt(const char *host, struct stats *st)
{
    int fd = tcp_connect_timeout(host, "1883");
    if (fd >= 0) {
        st->tcp_ok++;
        close(fd);
    } else {
        st->failures++;
    }
}

static void dns_lookup_and_fetch(const char *host, struct stats *st)
{
    struct addrinfo hints, *res = NULL;

    memset(&hints, 0, sizeof hints);
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, NULL, &hints, &res) == 0) {
        st->dns_ok++;
        freeaddrinfo(res);
        http_get(host, "ext", st);
    } else {
        st->failures++;
    }
}

/* ---------- disk / cpu phases ---------- */

static void maintain_files(int iter)
{
    if (iter % 5 == 0)
        remove(ARCHIVE_PATH);
    rotate_log_if_needed();
}

static void flush_batch(struct batch *b, struct stats *st)
{
    static char out[BATCH_LIMIT * MSG_MAX];
    static char dgram[1200];
    size_t off = 0;
    uint32_t crc;
    int i;

    if (b->count == 0)
        return;

    /* build a contiguous buffer and checksum it (CPU work) */
    for (i = 0; i < b->count; i++) {
        size_t l = strlen(b->msg[i]);
        if (off + l < sizeof out) {
            memcpy(out + off, b->msg[i], l);
            off += l;
        }
    }
    crc = crc32_buf((const unsigned char *)out, off);

    append_readings(b);

    /* batch digest datagram to the first internal telemetry endpoint */
    snprintf(dgram, sizeof dgram, "BATCH crc=%08x n=%d\n", crc, b->count);
    {
        size_t hlen = strlen(dgram);
        size_t take = off < sizeof dgram - hlen - 1 ? off : sizeof dgram - hlen - 1;
        memcpy(dgram + hlen, out, take);
        dgram[hlen + take] = '\0';
        udp_telemetry(internal_hosts[0], dgram, hlen + take, st);
    }

    st->batches_sent++;
    b->count = 0;
}

static void compute_stats(const struct batch *b)
{
    double vals[BATCH_LIMIT];
    double mean = 0.0, var = 0.0, median;
    int i, n = 0;

    /* values are regenerated from rng for statistics; cheap and deterministic */
    for (i = 0; i < b->count; i++) {
        vals[n++] = 18.0 + rng_unit() * 12.0;
    }
    if (n == 0)
        return;

    qsort(vals, n, sizeof vals[0], cmp_double);
    median = vals[n / 2];

    for (i = 0; i < n; i++)
        mean += vals[i];
    mean /= n;

    for (i = 0; i < n; i++)
        var += (vals[i] - mean) * (vals[i] - mean);
    var /= n;

    (void)median;
    (void)var;
}

/* ---------- main loop ---------- */

int main(void)
{
    struct batch b;
    struct stats st;
    time_t start = time(NULL);
    int iter = 0;
    int i;

    memset(&b, 0, sizeof b);
    memset(&st, 0, sizeof st);
    crc_init();

    while (1) {
        time_t now = time(NULL);
        long elapsed = (long)difftime(now, start);
        long remaining;
        long sleep_for;
        int k;

        if (elapsed >= RUN_SECONDS)
            break;

        iter++;

        /* 1. buffer telemetry, flush in batches */
        for (k = 0; k < 4; k++) {
            st.seq++;
            make_reading(&b, st.seq, (int)(rng_next() % 3) + 1);
            if (b.count >= BATCH_LIMIT)
                flush_batch(&b, &st);
        }
        flush_batch(&b, &st);
        compute_stats(&b);

        /* 2. internal network activity */
        for (i = 0; i < 3; i++) {
            char label[64];
            snprintf(label, sizeof label, "int%d", i);
            udp_telemetry(internal_hosts[i], "PING telemetry\n", 15, &st);
            tcp_attempt(internal_hosts[i], &st);
            http_get(internal_hosts[i], label, &st);
        }

        /* 3. external resolution and HTTP GET */
        for (i = 0; i < 3; i++)
            dns_lookup_and_fetch(external_hosts[i], &st);

        /* 4. disk activity: validate what was written, rotate/delete occasionally */
        {
            long lines = 0;
            uint32_t crc = read_tail_checksum(READINGS_PATH, &lines);
            (void)crc;
            (void)lines;
        }
        maintain_files(iter);
        write_state(&st);

        /* 5. sleep between iterations, never past the run budget */
        now = time(NULL);
        remaining = RUN_SECONDS - (long)difftime(now, start);
        if (remaining <= 0)
            break;
        sleep_for = remaining < SLEEP_STEP_SEC ? remaining : SLEEP_STEP_SEC;
        sleep((unsigned int)sleep_for);
    }

    flush_batch(&b, &st);
    write_state(&st);
    return 0;
}
