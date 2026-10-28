/* iot_telemetry.c - simulated sensor telemetry node (OpenWrt/musl, C99 + POSIX) */
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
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

#define RUN_SECONDS     120
#define LOOP_SLEEP_SEC  2
#define WORK_DIR        "/tmp/iot_telemetry"
#define READINGS_PATH   WORK_DIR "/readings.log"
#define READINGS_OLD    WORK_DIR "/readings.log.1"
#define STATE_PATH      WORK_DIR "/state.dat"
#define STATE_TMP       WORK_DIR "/state.dat.tmp"
#define ROTATE_BYTES    4096L
#define RING_SIZE       32
#define NET_TIMEOUT_MS  800
#define UDP_PORT        9000
#define HTTP_PORT       80
#define SEED_VALUE      0x5883aad8abf5ULL

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    long  ts;
    float temp_c;
    float hum_pct;
} reading_t;

typedef struct {
    float mean;
    float min;
    float max;
} stats_t;

static reading_t ring[RING_SIZE];
static size_t    ring_count = 0;
static size_t    ring_head  = 0;
static uint64_t  rng_state  = SEED_VALUE;

/* ---------- simulated sensors ---------- */

static uint32_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static float clampf(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void sample_sensors(long ts)
{
    reading_t r;
    reading_t prev;
    float dt, dh;

    if (ring_count > 0)
        prev = ring[(ring_head + RING_SIZE - 1) % RING_SIZE];
    else {
        prev.ts = ts;
        prev.temp_c = 22.0f;
        prev.hum_pct = 45.0f;
    }

    dt = ((int)(rng_next() % 201) - 100) / 100.0f;
    dh = ((int)(rng_next() % 401) - 200) / 100.0f;

    r.ts = ts;
    r.temp_c = clampf(prev.temp_c + dt * 0.3f, 5.0f, 45.0f);
    r.hum_pct = clampf(prev.hum_pct + dh * 0.5f, 20.0f, 90.0f);

    ring[ring_head] = r;
    ring_head = (ring_head + 1) % RING_SIZE;
    if (ring_count < RING_SIZE)
        ring_count++;
}

static stats_t ring_stats(void)
{
    stats_t s;
    double sum = 0.0;
    size_t i;

    s.mean = 0.0f;
    s.min = 0.0f;
    s.max = 0.0f;
    if (ring_count == 0)
        return s;

    s.min = s.max = ring[0].temp_c;
    for (i = 0; i < ring_count; i++) {
        float t = ring[i].temp_c;
        sum += t;
        if (t < s.min) s.min = t;
        if (t > s.max) s.max = t;
    }
    s.mean = (float)(sum / (double)ring_count);
    return s;
}

/* ---------- CPU work: checksum ---------- */

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        c ^= p[i];
        for (k = 0; k < 8; k++)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

/* ---------- networking (all failures are silent) ---------- */

static void set_sock_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = NET_TIMEOUT_MS / 1000;
    tv.tv_usec = (NET_TIMEOUT_MS % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_with_timeout(int fd, const struct sockaddr *sa, socklen_t len)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int err = 0;
    int rc;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    if (flags < 0)
        return -1;

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = NET_TIMEOUT_MS / 1000;
        tv.tv_usec = (NET_TIMEOUT_MS % 1000) * 1000;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
            rc = (err == 0) ? 0 : -1;
        } else {
            rc = -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return rc < 0 ? -1 : 0;
}

static void udp_send(const char *ip, const char *msg, size_t len)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(UDP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        (void)sendto(fd, msg, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static void http_get(int fd, const char *host)
{
    char req[256];
    char resp[512];
    int n;

    n = snprintf(req, sizeof req,
                 "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
                 "Connection: close\r\n\r\n", host);
    if (n <= 0 || (size_t)n >= sizeof req)
        return;
    if (send(fd, req, (size_t)n, 0) < 0)
        return;
    (void)recv(fd, resp, sizeof resp, 0);
}

static void tcp_probe_internal(const char *ip)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0)
        return;

    set_sock_timeouts(fd);
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(HTTP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1 &&
        connect_with_timeout(fd, (struct sockaddr *)&sa, sizeof sa) == 0)
        http_get(fd, ip);
    close(fd);
}

static void http_fetch_external(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *ai;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    /* DNS retry/timeout behaviour is governed by the resolver config. */
    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        set_sock_timeouts(fd);
        if (connect_with_timeout(fd, ai->ai_addr, ai->ai_addrlen) == 0) {
            http_get(fd, host);
            close(fd);
            break;
        }
        close(fd);
    }
    freeaddrinfo(res);
}

/* ---------- files under /tmp only ---------- */

static void ensure_workdir(void)
{
    if (mkdir(WORK_DIR, 0700) != 0 && errno != EEXIST) {
        /* quiet: logging is best effort */
    }
}

static void append_reading(const char *line)
{
    FILE *f = fopen(READINGS_PATH, "a");

    if (!f)
        return;
    fputs(line, f);
    fputc('\n', f);
    fclose(f);
}

static void rotate_if_needed(void)
{
    struct stat st;

    if (stat(READINGS_PATH, &st) != 0)
        return;
    if ((long)st.st_size < ROTATE_BYTES)
        return;
    unlink(READINGS_OLD);
    rename(READINGS_PATH, READINGS_OLD);
}

static void write_state(long seq, long ts, int verified)
{
    FILE *f = fopen(STATE_TMP, "w");

    if (!f)
        return;
    fprintf(f, "seq=%ld\nlast_ts=%ld\nring=%lu\nlast_verified=%d\n",
            seq, ts, (unsigned long)ring_count, verified);
    fclose(f);
    rename(STATE_TMP, STATE_PATH);
}

/* Read back the last logged line and check its CRC. */
static int verify_last_line(void)
{
    char line[256];
    char *p;
    FILE *f;
    unsigned long want;
    uint32_t got;
    int have = 0;

    f = fopen(READINGS_PATH, "r");
    if (!f)
        return 0;
    while (fgets(line, sizeof line, f))
        have = 1;
    fclose(f);
    if (!have)
        return 0;

    p = strstr(line, ";crc=");
    if (!p || sscanf(p + 5, "%lx", &want) != 1)
        return 0;

    got = crc32_buf((const unsigned char *)line, (size_t)(p - line));
    return got == (uint32_t)want;
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    long seq = 0;
    size_t i;
    size_t ext_idx = 0;
    size_t int_idx = 0;
    char body[200];
    char pkt[256];

    ensure_workdir();

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        long now = (long)time(NULL);
        reading_t r;
        stats_t st;
        uint32_t crc;
        int n;
        int verified;

        seq++;
        sample_sensors(now);
        r = ring[(ring_head + RING_SIZE - 1) % RING_SIZE];
        st = ring_stats();

        n = snprintf(body, sizeof body,
                     "seq=%ld;ts=%ld;t=%.2f;h=%.2f;tmean=%.2f;tmin=%.2f;tmax=%.2f",
                     seq, r.ts, r.temp_c, r.hum_pct, st.mean, st.min, st.max);
        if (n > 0 && (size_t)n < sizeof body) {
            crc = crc32_buf((const unsigned char *)body, (size_t)n);
            snprintf(pkt, sizeof pkt, "%s;crc=%08lx", body, (unsigned long)crc);

            append_reading(pkt);

            for (i = 0; i < N_INTERNAL; i++)
                udp_send(internal_hosts[i], pkt, strlen(pkt));

            tcp_probe_internal(internal_hosts[int_idx]);
            int_idx = (int_idx + 1) % N_INTERNAL;

            if (seq % 2 == 0) {
                http_fetch_external(external_hosts[ext_idx]);
                ext_idx = (ext_idx + 1) % N_EXTERNAL;
            }
        }

        verified = verify_last_line();
        rotate_if_needed();
        if (seq % 10 == 0)
            unlink(READINGS_OLD);
        write_state(seq, now, verified);

        sleep(LOOP_SLEEP_SEC);
    }

    return 0;
}
