/*
 * iot_telemetry.c - benign IoT device telemetry task for OpenWrt (musl libc).
 * Sends heartbeats to controllers, tracks missed replies, keeps readings and
 * state under /tmp, does light CPU work, and runs for about 120 seconds.
 */
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
#include <stddef.h>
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

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    2
#define IO_TIMEOUT_MS     800
#define TELEMETRY_PORT    9000
#define TCP_ATTEMPT_PORT  8080
#define HTTP_PORT         80
#define MAX_HTTP_READ     65536
#define HB_MAGIC          0x48424554u
#define HB_WIRE_LEN       24
#define DEVICE_ID         0x4EB031D8u
#define SEED_HEX          "4eb031d80b72"
#define SAMPLE_COUNT      64
#define LOG_ROTATE_BYTES  4096
#define WORK_DIR          "/tmp/iot_telemetry"
#define LOG_PATH          WORK_DIR "/readings.log"
#define LOG_ROTATED       WORK_DIR "/readings.log.1"
#define STATE_PATH        WORK_DIR "/state.dat"
#define STATE_TMP         WORK_DIR "/state.dat.tmp"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))

static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

struct heartbeat {
    uint32_t magic;
    uint32_t device_id;
    uint32_t seq;
    uint32_t uptime;
    uint32_t mean_centi;
    uint32_t checksum;
};

static uint64_t rng_state;

static uint32_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static void set_timeouts(int fd, int ms)
{
    struct timeval tv;

    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

/* Non-blocking connect bounded by select(); returns 0 on success. */
static int connect_with_timeout(int fd, const struct sockaddr *sa, socklen_t len, int ms)
{
    int flags, rc;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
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
            socklen_t el = sizeof(err);

            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

static int make_addr(const char *ip, unsigned short port, struct sockaddr_in *dst)
{
    memset(dst, 0, sizeof(*dst));
    dst->sin_family = AF_INET;
    dst->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &dst->sin_addr) == 1 ? 0 : -1;
}

static int resolve_http(const char *name, struct sockaddr_in *dst)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(name, NULL, &hints, &res);
    if (rc != 0 || res == NULL) {
        if (res)
            freeaddrinfo(res);
        return -1;
    }

    memset(dst, 0, sizeof(*dst));
    memcpy(dst, res->ai_addr,
           res->ai_addrlen < sizeof(*dst) ? res->ai_addrlen : sizeof(*dst));
    dst->sin_port = htons(HTTP_PORT);
    freeaddrinfo(res);
    return 0;
}

static size_t pack_heartbeat(const struct heartbeat *hb, unsigned char *out)
{
    uint32_t words[6];
    size_t i;

    words[0] = hb->magic;
    words[1] = hb->device_id;
    words[2] = hb->seq;
    words[3] = hb->uptime;
    words[4] = hb->mean_centi;
    words[5] = hb->checksum;

    for (i = 0; i < 6; i++) {
        uint32_t w = htonl(words[i]);
        memcpy(out + 4 * i, &w, 4);
    }
    return HB_WIRE_LEN;
}

static int send_heartbeat(const char *ip, const struct heartbeat *hb)
{
    unsigned char pkt[HB_WIRE_LEN];
    unsigned char reply[64];
    struct sockaddr_in dst;
    ssize_t n;
    int fd, rc = -1;

    if (make_addr(ip, TELEMETRY_PORT, &dst) != 0)
        return -1;

    pack_heartbeat(hb, pkt);

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    set_timeouts(fd, IO_TIMEOUT_MS);

    if (sendto(fd, pkt, sizeof(pkt), 0,
               (struct sockaddr *)&dst, sizeof(dst)) == (ssize_t)sizeof(pkt)) {
        n = recvfrom(fd, reply, sizeof(reply), 0, NULL, NULL);
        if (n > 0)
            rc = 0;
    }

    close(fd);
    return rc;
}

static int tcp_probe(const struct sockaddr_in *dst)
{
    int fd, rc;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_timeouts(fd, IO_TIMEOUT_MS);

    rc = connect_with_timeout(fd, (const struct sockaddr *)dst,
                              sizeof(*dst), IO_TIMEOUT_MS);
    close(fd);
    return rc;
}

static int http_get(const struct sockaddr_in *dst, const char *host, size_t *bytes)
{
    char req[256];
    char buf[512];
    size_t total = 0;
    ssize_t n;
    int fd, len;

    len = snprintf(req, sizeof(req),
                   "GET / HTTP/1.0\r\nHost: %s\r\n"
                   "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                   host);
    if (len <= 0 || (size_t)len >= sizeof(req))
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_timeouts(fd, IO_TIMEOUT_MS);

    if (connect_with_timeout(fd, (const struct sockaddr *)dst,
                             sizeof(*dst), IO_TIMEOUT_MS) != 0) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)len, 0) != len) {
        close(fd);
        return -1;
    }

    while ((n = recv(fd, buf, sizeof(buf), 0)) > 0 && total < MAX_HTTP_READ)
        total += (size_t)n;

    close(fd);
    *bytes = total;
    return total > 0 ? 0 : -1;
}

static void ensure_workdir(void)
{
    mkdir(WORK_DIR, 0755); /* EEXIST is fine */
}

static void simulate_samples(int *buf, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++)
        buf[i] = 1800 + (int)(rng_next() % 800); /* centi-degrees C */
}

static void sample_stats(const int *buf, size_t n, double *mean, double *var,
                         int *mn, int *mx)
{
    double sum = 0.0, sq = 0.0;
    size_t i;

    *mn = *mx = buf[0];
    for (i = 0; i < n; i++) {
        sum += buf[i];
        if (buf[i] < *mn)
            *mn = buf[i];
        if (buf[i] > *mx)
            *mx = buf[i];
    }
    *mean = sum / (double)n;

    for (i = 0; i < n; i++) {
        double d = buf[i] - *mean;
        sq += d * d;
    }
    *var = sq / (double)n;
}

static void pack_samples(const int *buf, size_t n, unsigned char *out)
{
    size_t i;

    for (i = 0; i < n; i++) {
        out[2 * i] = (unsigned char)(buf[i] & 0xff);
        out[2 * i + 1] = (unsigned char)((buf[i] >> 8) & 0xff);
    }
}

static uint16_t fletcher16(const unsigned char *data, size_t len)
{
    uint32_t c0 = 0, c1 = 0;
    size_t i;

    for (i = 0; i < len; i++) {
        c0 = (c0 + data[i]) % 255;
        c1 = (c1 + c0) % 255;
    }
    return (uint16_t)((c1 << 8) | c0);
}

static void append_log(uint32_t seq, double mean, double var, int mn, int mx,
                       uint16_t cs, int reach)
{
    struct stat st;
    FILE *f;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_ROTATED);

    f = fopen(LOG_PATH, "a");
    if (!f)
        return;

    fprintf(f, "%ld seq=%lu mean=%.2f var=%.2f min=%d max=%d cs=%04x reach=%d\n",
            (long)time(NULL), (unsigned long)seq, mean, var, mn, mx,
            (unsigned)cs, reach);
    fclose(f);
}

static int write_state(uint32_t seq, const int *missed, size_t n)
{
    FILE *f;
    size_t i;

    f = fopen(STATE_TMP, "w");
    if (!f)
        return -1;

    fprintf(f, "seq %lu\n", (unsigned long)seq);
    for (i = 0; i < n; i++)
        fprintf(f, "missed%lu %d\n", (unsigned long)i, missed[i]);

    if (fclose(f) != 0)
        return -1;
    return rename(STATE_TMP, STATE_PATH);
}

static int read_state_seq(uint32_t *seq)
{
    FILE *f;
    unsigned int v = 0;
    int ok;

    f = fopen(STATE_PATH, "r");
    if (!f)
        return -1;

    ok = fscanf(f, "seq %u", &v) == 1;
    fclose(f);
    if (!ok)
        return -1;

    *seq = (uint32_t)v;
    return 0;
}

static long count_log_lines(void)
{
    char line[160];
    long lines = 0;
    FILE *f;

    f = fopen(LOG_PATH, "r");
    if (!f)
        return 0;

    while (fgets(line, sizeof(line), f))
        lines++;

    fclose(f);
    return lines;
}

int main(void)
{
    const time_t start = time(NULL);
    unsigned char raw[SAMPLE_COUNT * 2];
    int samples[SAMPLE_COUNT];
    int missed[N_INTERNAL];
    uint32_t seq = 0;
    uint32_t check = 0;
    unsigned int iter = 0;
    size_t i;

    signal(SIGPIPE, SIG_IGN);
    rng_state = strtoull(SEED_HEX, NULL, 16);
    memset(missed, 0, sizeof(missed));
    ensure_workdir();

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        double mean, var;
        int mn, mx, reach = 0;
        uint16_t cs;

        seq++;
        iter++;

        /* Local sensor processing and checksum */
        simulate_samples(samples, SAMPLE_COUNT);
        sample_stats(samples, SAMPLE_COUNT, &mean, &var, &mn, &mx);
        pack_samples(samples, SAMPLE_COUNT, raw);
        cs = fletcher16(raw, sizeof(raw));

        /* Heartbeats to internal controllers, tracking missed replies */
        for (i = 0; i < N_INTERNAL; i++) {
            struct heartbeat hb;

            hb.magic = HB_MAGIC;
            hb.device_id = DEVICE_ID;
            hb.seq = seq;
            hb.uptime = (uint32_t)(time(NULL) - start);
            hb.mean_centi = (uint32_t)mean;
            hb.checksum = cs;

            if (send_heartbeat(internal_hosts[i], &hb) == 0) {
                missed[i] = 0;
                reach++;
            } else {
                missed[i]++;
            }
        }

        /* Internal TCP connection attempt and simple HTTP request */
        {
            struct sockaddr_in dst;
            size_t got = 0;

            if (make_addr(internal_hosts[1], TCP_ATTEMPT_PORT, &dst) == 0)
                (void)tcp_probe(&dst);

            if (make_addr(internal_hosts[2], HTTP_PORT, &dst) == 0)
                (void)http_get(&dst, internal_hosts[2], &got);
        }

        /* External hosts: DNS lookup, then HTTP GET on port 80 */
        for (i = 0; i < N_EXTERNAL; i++) {
            struct sockaddr_in dst;
            size_t got = 0;

            if (resolve_http(external_hosts[i], &dst) == 0)
                (void)http_get(&dst, external_hosts[i], &got);
        }

        /* Disk activity under /tmp */
        append_log(seq, mean, var, mn, mx, cs, reach);
        if (write_state(seq, missed, N_INTERNAL) == 0)
            (void)read_state_seq(&check);
        (void)count_log_lines();

        if (iter % 10 == 0)
            unlink(LOG_ROTATED);

        sleep(LOOP_SLEEP_SEC + (int)(rng_next() % 2));
    }

    /* Cleanup of files this program created under /tmp only */
    unlink(LOG_PATH);
    unlink(LOG_ROTATED);
    unlink(STATE_PATH);
    rmdir(WORK_DIR);

    return 0;
}
