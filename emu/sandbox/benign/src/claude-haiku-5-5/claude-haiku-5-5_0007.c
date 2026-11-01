#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#define RUN_SECONDS        120
#define LOOP_INTERVAL_SEC  5
#define NET_TIMEOUT_SEC    2
#define CONNECT_TIMEOUT_MS 1500
#define SAMPLES_PER_CYCLE  64
#define LOG_ROTATE_BYTES   (64L * 1024L)
#define TAIL_BYTES         4096
#define SEED_VALUE         0x193969799b12ULL
#define TELEMETRY_PORT     9000
#define HTTP_PORT          80

#define LOG_PATH        "/tmp/sensor_readings.log"
#define LOG_BACKUP_PATH "/tmp/sensor_readings.log.1"
#define STATE_PATH      "/tmp/sensor_state.dat"
#define STATE_TMP_PATH  "/tmp/sensor_state.dat.tmp"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])

static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

struct sample {
    uint32_t ts;
    uint16_t t10;   /* temperature, tenths of a degree C */
    uint16_t h10;   /* humidity, tenths of a percent */
    uint32_t pres;  /* pressure, Pa */
};

static uint32_t crc_table[256];
static uint64_t rng_state = SEED_VALUE;

/* ---------- utilities ---------- */

static void crc_init(void)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        crc_table[i] = c;
    }
}

static uint32_t crc32_buf(uint32_t crc, const unsigned char *p, size_t n)
{
    crc = ~crc;
    for (size_t i = 0; i < n; i++)
        crc = crc_table[(crc ^ p[i]) & 0xFFu] ^ (crc >> 8);
    return ~crc;
}

static uint64_t rng_next(void)
{
    uint64_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    rng_state = x;
    return x;
}

static double now_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void sleep_sec(double seconds)
{
    struct timespec req;
    req.tv_sec = (time_t)seconds;
    req.tv_nsec = (long)((seconds - (double)req.tv_sec) * 1e9);
    nanosleep(&req, NULL);
}

static void put16(unsigned char *p, uint16_t v)
{
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
}

static void put32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
    p[2] = (unsigned char)((v >> 16) & 0xFF);
    p[3] = (unsigned char)((v >> 24) & 0xFF);
}

/* ---------- state and files (all under /tmp) ---------- */

static unsigned long load_cycle(void)
{
    unsigned long c = 0;
    FILE *fp = fopen(STATE_PATH, "r");
    if (!fp)
        return 0;
    if (fscanf(fp, "cycle=%lu", &c) != 1)
        c = 0;
    fclose(fp);
    return c;
}

static void save_state(unsigned long cycle, uint32_t crc)
{
    FILE *fp = fopen(STATE_TMP_PATH, "w");
    if (!fp)
        return;
    fprintf(fp, "cycle=%lu crc=%08lx\n", cycle, (unsigned long)crc);
    fclose(fp);
    rename(STATE_TMP_PATH, STATE_PATH);
}

static void rotate_log_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        unlink(LOG_BACKUP_PATH);
        rename(LOG_PATH, LOG_BACKUP_PATH);
    }
}

static void cleanup_old_files(void)
{
    unlink(LOG_BACKUP_PATH);
    unlink(STATE_TMP_PATH);
}

static uint32_t read_tail_crc(void)
{
    unsigned char buf[TAIL_BYTES];
    size_t n;
    size_t lines = 0;
    long size, off;
    FILE *fp = fopen(LOG_PATH, "rb");

    if (!fp)
        return 0;
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return 0;
    }
    size = ftell(fp);
    off = (size > TAIL_BYTES) ? (size - TAIL_BYTES) : 0;
    fseek(fp, off, SEEK_SET);
    n = fread(buf, 1, sizeof buf, fp);
    fclose(fp);

    for (size_t i = 0; i < n; i++)
        if (buf[i] == '\n')
            lines++;

    return crc32_buf(0, buf, n) ^ (uint32_t)lines;
}

/* ---------- sensor simulation, serialization, parsing ---------- */

static void gen_sample(struct sample *s, uint32_t ts)
{
    s->ts = ts;
    s->t10 = (uint16_t)(180 + (rng_next() % 170));      /* 18.0 .. 34.9 C */
    s->h10 = (uint16_t)(300 + (rng_next() % 500));      /* 30.0 .. 79.9 % */
    s->pres = (uint32_t)(98000 + (rng_next() % 4000));  /* Pa */
}

static size_t serialize_samples(const struct sample *s, size_t n, unsigned char *out)
{
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        put32(out + o, s[i].ts);   o += 4;
        put16(out + o, s[i].t10);  o += 2;
        put16(out + o, s[i].h10);  o += 2;
        put32(out + o, s[i].pres); o += 4;
    }
    return o;
}

/* Generates a batch of readings, writes them to the log, parses them back
 * and appends summary statistics. Returns the CRC of the raw binary batch. */
static uint32_t run_sensor_pass(unsigned long cycle, FILE *log)
{
    struct sample samples[SAMPLES_PER_CYCLE];
    unsigned char raw[SAMPLES_PER_CYCLE * 12];
    char lines[SAMPLES_PER_CYCLE][64];
    uint32_t base_ts = (uint32_t)time(NULL);
    size_t rawn;
    uint32_t crc;
    double tsum = 0.0, tsq = 0.0;
    unsigned long count = 0;
    unsigned tmin = UINT32_MAX, tmax = 0;

    for (size_t i = 0; i < SAMPLES_PER_CYCLE; i++)
        gen_sample(&samples[i], base_ts + (uint32_t)i);

    rawn = serialize_samples(samples, SAMPLES_PER_CYCLE, raw);
    crc = crc32_buf(0, raw, rawn);

    for (size_t i = 0; i < SAMPLES_PER_CYCLE; i++) {
        snprintf(lines[i], sizeof lines[i], "ts=%u t10=%u h10=%u p=%u\n",
                 (unsigned)samples[i].ts, (unsigned)samples[i].t10,
                 (unsigned)samples[i].h10, (unsigned)samples[i].pres);
        if (log)
            fputs(lines[i], log);
    }

    /* Parse the lines back and accumulate statistics. */
    for (size_t i = 0; i < SAMPLES_PER_CYCLE; i++) {
        unsigned pts, pt, ph, pp;
        if (sscanf(lines[i], "ts=%u t10=%u h10=%u p=%u", &pts, &pt, &ph, &pp) == 4) {
            tsum += pt;
            tsq += (double)pt * (double)pt;
            if (pt < tmin) tmin = pt;
            if (pt > tmax) tmax = pt;
            count++;
        }
    }

    if (count > 0 && log) {
        double mean = tsum / (double)count;
        double var = tsq / (double)count - mean * mean;
        fprintf(log, "summary cycle=%lu n=%lu t_min=%u t_max=%u t_mean=%.2f t_var=%.2f crc=%08lx\n",
                cycle, count, tmin, tmax, mean / 10.0, var / 100.0, (unsigned long)crc);
    }

    return crc;
}

/* ---------- networking (all operations are bounded by timeouts) ---------- */

static void set_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t salen, int timeout_ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc = -1;

    if (flags < 0)
        return -1;
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    if (connect(fd, sa, salen) == 0) {
        rc = 0;
    } else if (errno == EINPROGRESS) {
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;
        if (poll(&pfd, 1, timeout_ms) == 1) {
            int err = 0;
            socklen_t elen = sizeof err;
            if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) == 0 && err == 0)
                rc = 0;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

static int udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    int fd;
    ssize_t r;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    set_timeouts(fd);

    r = sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return (r < 0) ? -1 : 0;
}

static int tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    int fd, rc;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_timeouts(fd);

    rc = connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT_MS);
    close(fd);
    return rc;
}

/* Sends a minimal HTTP/1.0 GET and drains a bounded amount of the reply.
 * Returns 1 if any response bytes were received, 0 otherwise. */
static int http_exchange(int fd, const struct sockaddr *sa, socklen_t salen,
                         const char *host, const char *path)
{
    char req[256];
    unsigned char buf[1024];
    size_t total = 0;
    int n;

    if (connect_timeout(fd, sa, salen, CONNECT_TIMEOUT_MS) < 0)
        return 0;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: sensor-agent/1.0\r\nConnection: close\r\n\r\n",
                 path, host);
    if (n <= 0 || n >= (int)sizeof req)
        return 0;

    if (send(fd, req, (size_t)n, MSG_NOSIGNAL) < 0)
        return 0;

    for (;;) {
        ssize_t r = recv(fd, buf, sizeof buf, 0);
        if (r <= 0)
            break;
        total += (size_t)r;
        if (total >= 8192)
            break;
    }

    return total > 0;
}

static void http_internal(const char *ip, const char *path)
{
    struct sockaddr_in sa;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(HTTP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return;
    set_timeouts(fd);

    http_exchange(fd, (struct sockaddr *)&sa, sizeof sa, ip, path);
    close(fd);
}

static void http_external(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *ai;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_ADDRCONFIG;

    /* DNS resolution relies on the resolver's own timeouts. */
    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        int ok;
        if (fd < 0)
            continue;
        set_timeouts(fd);
        ok = http_exchange(fd, ai->ai_addr, ai->ai_addrlen, host, "/");
        close(fd);
        if (ok)
            break;
    }

    freeaddrinfo(res);
}

/* ---------- main loop ---------- */

static void run_cycle(unsigned long cycle)
{
    uint32_t crc = 0;
    uint32_t tail_crc;
    char payload[128];
    FILE *log;

    rotate_log_if_needed();

    log = fopen(LOG_PATH, "a");
    if (log) {
        crc = run_sensor_pass(cycle, log);
        fclose(log);
    }

    tail_crc = read_tail_crc();
    save_state(cycle, crc ^ tail_crc);

    if (cycle % 6 == 0)
        cleanup_old_files();

    for (size_t i = 0; i < N_INTERNAL; i++) {
        snprintf(payload, sizeof payload, "dev=sensor-07 cycle=%lu crc=%08lx\n",
                 cycle, (unsigned long)crc);
        udp_telemetry(internal_hosts[i], payload);
        tcp_probe(internal_hosts[i], HTTP_PORT);
    }

    http_internal("192.168.1.1", "/status");

    for (size_t i = 0; i < N_EXTERNAL; i++)
        http_external(external_hosts[i]);
}

int main(void)
{
    unsigned long cycle;
    double start;

    crc_init();
    cycle = load_cycle();
    start = now_sec();

    for (;;) {
        double elapsed = now_sec() - start;
        double nap;

        if (elapsed >= RUN_SECONDS)
            break;

        cycle++;
        run_cycle(cycle);

        elapsed = now_sec() - start;
        if (elapsed >= RUN_SECONDS)
            break;

        nap = RUN_SECONDS - elapsed;
        if (nap > LOOP_INTERVAL_SEC)
            nap = LOOP_INTERVAL_SEC;
        sleep_sec(nap);
    }

    return 0;
}
