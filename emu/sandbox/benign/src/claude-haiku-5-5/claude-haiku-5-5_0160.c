/* iot_telemetry.c - simulated sensor telemetry agent (OpenWrt / musl, C99 + POSIX) */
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
#include <sys/time.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define DEVICE_SEED      "d910daeb49bc"
#define RUN_SECONDS      120
#define LOOP_SLEEP_SEC   2
#define NET_TIMEOUT_SEC  2
#define WINDOW           16
#define ROTATE_BYTES     32768L
#define UDP_PORT         5683
#define HTTP_PORT        80
#define LOG_DIR          "/tmp/iot_telemetry"
#define LOG_PATH         LOG_DIR "/readings.log"
#define LOG_OLD_PATH     LOG_DIR "/readings.log.1"
#define STATE_PATH       LOG_DIR "/state.dat"
#define SCRATCH_PATH     LOG_DIR "/scratch.tmp"

static const char *internal_ips[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL ((int)(sizeof internal_ips / sizeof internal_ips[0]))
#define N_EXTERNAL ((int)(sizeof external_hosts / sizeof external_hosts[0]))

typedef struct {
    int  temp_cc;     /* temperature, hundredths of a degree C */
    int  hum_pct10;   /* relative humidity, tenths of a percent */
    long ts;
} reading_t;

typedef struct {
    int      tick;
    unsigned last_cs;
} state_t;

typedef struct {
    int mean;
    int min;
    int max;
    int var;
} stats_t;

static uint32_t rng_state = 1;

static uint32_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}

static uint32_t fnv1a(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    return h;
}

static unsigned fletcher16(const unsigned char *d, size_t n)
{
    unsigned s1 = 0, s2 = 0;
    size_t i;
    for (i = 0; i < n; i++) {
        s1 = (s1 + d[i]) % 255u;
        s2 = (s2 + s1) % 255u;
    }
    return (s2 << 8) | s1;
}

static void ensure_dir(void)
{
    (void)mkdir(LOG_DIR, 0755);
}

/* Simulated sensors: temperature and humidity with bounded random drift. */
static reading_t read_sensors(int tick)
{
    reading_t r;
    int drift = (int)(rng_next() % 41u) - 20;
    int wave  = (tick % 17) * 3;

    r.temp_cc   = 2150 + wave + drift;
    r.hum_pct10 = 450 + (int)(rng_next() % 101u) - 50;
    r.ts        = (long)time(NULL);
    return r;
}

static stats_t compute_stats(const int *v, int n)
{
    stats_t s;
    long sum = 0, sq = 0;
    int i;

    s.min = v[0];
    s.max = v[0];
    for (i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < s.min) s.min = v[i];
        if (v[i] > s.max) s.max = v[i];
    }
    s.mean = (int)(sum / n);
    for (i = 0; i < n; i++) {
        long d = (long)v[i] - s.mean;
        sq += d * d;
    }
    s.var = (int)(sq / n);
    return s;
}

/* Insertion sort on a copy of the window, returns the median. */
static int median_of(int *v, int n)
{
    int i, j;
    for (i = 1; i < n; i++) {
        int key = v[i];
        j = i - 1;
        while (j >= 0 && v[j] > key) {
            v[j + 1] = v[j];
            j--;
        }
        v[j + 1] = key;
    }
    return v[n / 2];
}

static void rotate_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > ROTATE_BYTES) {
        (void)remove(LOG_OLD_PATH);
        (void)rename(LOG_PATH, LOG_OLD_PATH);
    }
}

static int append_line(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f) return -1;
    fputs(line, f);
    fclose(f);
    return 0;
}

/* Read back the last log line and verify its Fletcher-16 checksum. */
static int verify_last_line(void)
{
    FILE *f;
    char buf[160];
    char last[160];
    char *comma;
    unsigned stored = 0, calc;

    last[0] = '\0';
    f = fopen(LOG_PATH, "r");
    if (!f) return -1;
    while (fgets(buf, sizeof buf, f)) {
        strncpy(last, buf, sizeof last - 1);
        last[sizeof last - 1] = '\0';
    }
    fclose(f);

    comma = strrchr(last, ',');
    if (!comma || sscanf(comma + 1, "%x", &stored) != 1) return -1;

    calc = fletcher16((const unsigned char *)last, (size_t)(comma - last));
    return (calc == stored) ? 0 : -1;
}

static void load_state(state_t *st)
{
    FILE *f = fopen(STATE_PATH, "r");
    st->tick = 0;
    st->last_cs = 0;
    if (!f) return;
    if (fscanf(f, "%d %x", &st->tick, &st->last_cs) != 2) {
        st->tick = 0;
        st->last_cs = 0;
    }
    fclose(f);
}

static void save_state(const state_t *st)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) return;
    fprintf(f, "%d %04x\n", st->tick, st->last_cs);
    fclose(f);
}

/* Write a small scratch file, and remove it on every other tick. */
static void scratch_io(int tick)
{
    FILE *f = fopen(SCRATCH_PATH, "w");
    int i;
    if (!f) return;
    for (i = 0; i < 8; i++) {
        fprintf(f, "tick=%d slot=%d\n", tick, i);
    }
    fclose(f);
    if (tick % 2 == 0) {
        (void)remove(SCRATCH_PATH);
    }
}

static void set_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static void udp_send(const char *ip, const char *msg)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(UDP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        set_timeouts(fd);
        (void)sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof sa);
    }
    close(fd);
}

/* Non-blocking connect with a bounded wait. Returns a blocking fd or -1. */
static int connect_timeout(const struct sockaddr_in *sa)
{
    int fd, flags, rc, err = 0;
    socklen_t len = sizeof err;
    fd_set wfds;
    struct timeval tv;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    flags = fcntl(fd, F_GETFL, 0);
    (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)sa, sizeof *sa);
    if (rc != 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = NET_TIMEOUT_SEC;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        (void)getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    (void)fcntl(fd, F_SETFL, flags);
    set_timeouts(fd);
    return fd;
}

static void tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) return;

    fd = connect_timeout(&sa);
    if (fd >= 0) close(fd);
}

static int http_get(const struct sockaddr_in *sa, const char *host, const char *path)
{
    char req[320];
    char resp[256];
    int fd;
    int total = 0;
    ssize_t n;

    fd = connect_timeout(sa);
    if (fd < 0) return -1;

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);

    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }
    while ((n = recv(fd, resp, sizeof resp, 0)) > 0) {
        total += (int)n;
        if (total > 4096) break;
    }
    close(fd);
    return (total > 0) ? 0 : -1;
}

static int dns_then_http(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct sockaddr_in sa;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, NULL, &hints, &res);
    if (rc != 0 || res == NULL) return -1;

    memcpy(&sa, res->ai_addr, sizeof sa);
    freeaddrinfo(res);

    sa.sin_port = htons(HTTP_PORT);
    return http_get(&sa, host, "/");
}

int main(void)
{
    time_t start = time(NULL);
    state_t st;
    int window[WINDOW];
    int filled = 0, idx = 0, ext_idx = 0;
    int tick_no;

    rng_state = fnv1a(DEVICE_SEED) ^ (uint32_t)start;
    if (rng_state == 0) rng_state = 1;

    ensure_dir();
    load_state(&st);

    while (time(NULL) - start < RUN_SECONDS) {
        int i, med;
        stats_t s;
        int sorted[WINDOW];
        char body[96];
        char line[160];
        char msg[200];
        char path[64];
        unsigned cs;
        struct sockaddr_in sa;
        reading_t r;

        st.tick++;
        tick_no = st.tick;

        /* Sensor read and sliding window */
        r = read_sensors(tick_no);
        window[idx] = r.temp_cc;
        idx = (idx + 1) % WINDOW;
        if (filled < WINDOW) filled++;

        /* CPU work: statistics and median over the window */
        s = compute_stats(window, filled);
        memcpy(sorted, window, sizeof(int) * (size_t)filled);
        med = median_of(sorted, filled);

        /* Build and checksum the record */
        snprintf(body, sizeof body, "%ld,%d,%d", r.ts, r.temp_cc, r.hum_pct10);
        cs = fletcher16((const unsigned char *)body, strlen(body));
        snprintf(line, sizeof line, "%s,%04x\n", body, cs);

        /* Local logging with rotation and periodic readback */
        ensure_dir();
        rotate_if_needed();
        if (append_line(line) == 0 && tick_no % 5 == 0) {
            if (verify_last_line() != 0) {
                append_line("# readback mismatch\n");
            }
        }
        st.last_cs = cs;

        /* Telemetry to internal addresses */
        snprintf(msg, sizeof msg,
                 "dev=%s;t=%d;h=%d;med=%d;mean=%d;min=%d;max=%d;var=%d;cs=%04x",
                 DEVICE_SEED, r.temp_cc, r.hum_pct10, med,
                 s.mean, s.min, s.max, s.var, cs);
        for (i = 0; i < N_INTERNAL; i++) {
            udp_send(internal_ips[i], msg);
        }

        /* Simple HTTP request to the internal gateway */
        memset(&sa, 0, sizeof sa);
        sa.sin_family = AF_INET;
        sa.sin_port = htons(HTTP_PORT);
        if (inet_pton(AF_INET, "172.50.0.1", &sa.sin_addr) == 1) {
            snprintf(path, sizeof path, "/telemetry?cs=%04x", cs);
            (void)http_get(&sa, "172.50.0.1", path);
        }

        /* TCP connection attempts to internal peers */
        tcp_probe("172.50.0.2", HTTP_PORT);
        tcp_probe("192.168.1.1", HTTP_PORT);

        /* One external host per iteration, DNS lookup then HTTP GET */
        (void)dns_then_http(external_hosts[ext_idx]);
        ext_idx = (ext_idx + 1) % N_EXTERNAL;

        /* Scratch file create, write and delete */
        scratch_io(tick_no);

        save_state(&st);
        sleep(LOOP_SLEEP_SEC);
    }

    save_state(&st);
    return 0;
}
