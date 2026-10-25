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
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS        120
#define LOOP_SLEEP_MS     5000
#define READINGS_PER_LOOP    8
#define CONNECT_TIMEOUT_S    2
#define IO_TIMEOUT_S         2
#define TELEMETRY_PORT    9000
#define LOG_ROTATE_BYTES  4096
#define LOG_PATH   "/tmp/iot_sensor.log"
#define LOG_OLD    "/tmp/iot_sensor.log.1"
#define STATE_PATH "/tmp/iot_state.dat"
#define SEED_HEX   "0c87be41543e"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

typedef struct {
    long   n;
    double temp_sum;
    double temp_sumsq;
    double temp_min;
    double temp_max;
    double hum_sum;
} stats_t;

static uint32_t rng_state = 1;

static uint32_t rng_next(void)
{
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static double rng_unit(void)
{
    return (double)(rng_next() & 0xffffffu) / 16777216.0;
}

static uint32_t crc32_update(uint32_t crc, const unsigned char *buf, size_t len)
{
    size_t i;
    int k;

    crc = ~crc;
    for (i = 0; i < len; i++) {
        crc ^= buf[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
    }
    return ~crc;
}

static uint32_t fletcher32(const unsigned char *buf, size_t len)
{
    uint32_t s1 = 0xffff, s2 = 0xffff;
    size_t i;

    for (i = 0; i + 1 < len; i += 2) {
        uint16_t w = (uint16_t)(buf[i] | (buf[i + 1] << 8));
        s1 = (s1 + w) % 0xffff;
        s2 = (s2 + s1) % 0xffff;
    }
    if (len & 1) {
        s1 = (s1 + buf[len - 1]) % 0xffff;
        s2 = (s2 + s1) % 0xffff;
    }
    return (s2 << 16) | s1;
}

static double elapsed_seconds(const struct timespec *t0)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)(now.tv_sec - t0->tv_sec) +
           (double)(now.tv_nsec - t0->tv_nsec) / 1e9;
}

static void sleep_ms_capped(long ms, double elapsed)
{
    struct timespec ts;
    double remaining = RUN_SECONDS - elapsed;
    long capped = ms;

    if (remaining <= 0.0)
        return;
    if ((double)ms > remaining * 1000.0)
        capped = (long)(remaining * 1000.0);
    if (capped <= 0)
        return;

    ts.tv_sec = capped / 1000;
    ts.tv_nsec = (capped % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static void set_io_timeout(int fd, int secs)
{
    struct timeval tv;
    tv.tv_sec = secs;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Connect with a bounded wait; leaves the socket in blocking mode on success. */
static int connect_with_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0)
        return -1;
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, len);
    if (rc != 0) {
        if (errno != EINPROGRESS)
            return -1;

        fd_set wset;
        struct timeval tv;
        int err = 0;
        socklen_t elen = sizeof err;

        FD_ZERO(&wset);
        FD_SET(fd, &wset);
        tv.tv_sec = secs;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wset, NULL, &tv);
        if (rc <= 0)
            return -1;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) != 0 || err != 0)
            return -1;
    }

    fcntl(fd, F_SETFL, flags);
    return 0;
}

static void send_udp_telemetry(const char *ip, const char *payload, size_t len)
{
    struct sockaddr_in sa;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, payload, len, 0, (struct sockaddr *)&sa, sizeof sa);

    close(fd);
}

static void tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        connect_with_timeout(fd, (struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT_S);

    close(fd);
}

/* Resolves host (DNS lookup for names, no lookup for numeric addresses),
 * then sends a small HTTP/1.0 GET on port 80. Returns bytes received or -1. */
static long http_get(const char *host)
{
    struct addrinfo hints, *res = NULL, *ai;
    long got = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_NUMERICSERV;

    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;

        set_io_timeout(fd, IO_TIMEOUT_S);
        if (connect_with_timeout(fd, ai->ai_addr, ai->ai_addrlen, CONNECT_TIMEOUT_S) == 0) {
            char req[512];
            char buf[512];
            ssize_t r;
            int n;

            got = 0;
            n = snprintf(req, sizeof req,
                         "GET / HTTP/1.0\r\nHost: %s\r\n"
                         "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                         host);
            if (n > 0 && send(fd, req, (size_t)n, 0) == n) {
                while ((r = recv(fd, buf, sizeof buf, 0)) > 0) {
                    got += r;
                    if (got > 4096)
                        break;
                }
            }
        }

        close(fd);
        if (got >= 0)
            break;
    }

    freeaddrinfo(res);
    return got;
}

static void append_reading(long ts, int seq, uint32_t *batch_crc)
{
    char body[128];
    char line[160];
    double temp = 20.0 + 5.0 * rng_unit();
    double hum = 40.0 + 20.0 * rng_unit();
    size_t blen;
    uint32_t c;
    FILE *f;

    blen = (size_t)snprintf(body, sizeof body,
                            "ts=%ld,seq=%d,temp=%.2f,hum=%.2f",
                            ts, seq, temp, hum);
    c = crc32_update(0, (const unsigned char *)body, blen);
    *batch_crc = crc32_update(*batch_crc, (const unsigned char *)body, blen);
    snprintf(line, sizeof line, "%s,crc=%08x\n", body, c);

    f = fopen(LOG_PATH, "a");
    if (f) {
        fputs(line, f);
        fclose(f);
    }
}

static void rotate_log_if_needed(int iter)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size >= LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_OLD);

    if (iter % 5 == 4)
        unlink(LOG_OLD);
}

/* Reads the log back, parses each record and returns a CRC over the file. */
static uint32_t read_back_stats(stats_t *st)
{
    FILE *f;
    char line[256];
    uint32_t crc = 0;

    memset(st, 0, sizeof *st);
    st->temp_min = 1e9;
    st->temp_max = -1e9;

    f = fopen(LOG_PATH, "r");
    if (!f)
        return 0;

    while (fgets(line, sizeof line, f)) {
        double t, h;
        long ts;

        crc = crc32_update(crc, (const unsigned char *)line, strlen(line));
        if (sscanf(line, "ts=%ld,seq=%*d,temp=%lf,hum=%lf", &ts, &t, &h) == 3) {
            st->n++;
            st->temp_sum += t;
            st->temp_sumsq += t * t;
            st->hum_sum += h;
            if (t < st->temp_min)
                st->temp_min = t;
            if (t > st->temp_max)
                st->temp_max = t;
        }
    }

    fclose(f);
    return crc;
}

static void write_state(int iter, const stats_t *st, uint32_t log_crc)
{
    char tmp_path[64];
    FILE *f;
    double mean = st->n ? st->temp_sum / (double)st->n : 0.0;
    double var = st->n ? st->temp_sumsq / (double)st->n - mean * mean : 0.0;

    snprintf(tmp_path, sizeof tmp_path, "%s.tmp", STATE_PATH);
    f = fopen(tmp_path, "w");
    if (!f)
        return;

    fprintf(f, "iter=%d records=%ld temp_mean=%.3f temp_var=%.3f log_crc=%08x fletcher=%08x\n",
            iter, st->n, mean, var, log_crc,
            fletcher32((const unsigned char *)&log_crc, sizeof log_crc));
    fclose(f);
    rename(tmp_path, STATE_PATH);
}

static void network_round(const struct timespec *t0, const char *state_line)
{
    size_t i;
    size_t len = strlen(state_line);

    for (i = 0; i < N_INTERNAL; i++) {
        if (elapsed_seconds(t0) >= RUN_SECONDS)
            return;
        send_udp_telemetry(internal_hosts[i], state_line, len);
        tcp_probe(internal_hosts[i], 80);
    }

    if (elapsed_seconds(t0) < RUN_SECONDS)
        http_get("192.168.1.1");

    for (i = 0; i < N_EXTERNAL; i++) {
        if (elapsed_seconds(t0) >= RUN_SECONDS)
            return;
        http_get(external_hosts[i]);
    }
}

int main(void)
{
    struct timespec t0;
    int iter = 0;

    clock_gettime(CLOCK_MONOTONIC, &t0);
    rng_state = (uint32_t)strtoul(SEED_HEX, NULL, 16) ^ (uint32_t)time(NULL);
    if (rng_state == 0)
        rng_state = 0x9e3779b9u;

    for (;;) {
        double elapsed = elapsed_seconds(&t0);
        uint32_t batch_crc = 0;
        uint32_t log_crc;
        stats_t st;
        char state_line[256];
        int seq;
        long ts;

        if (elapsed >= RUN_SECONDS)
            break;

        ts = (long)time(NULL);
        for (seq = 0; seq < READINGS_PER_LOOP; seq++)
            append_reading(ts, iter * READINGS_PER_LOOP + seq, &batch_crc);

        rotate_log_if_needed(iter);

        log_crc = read_back_stats(&st);
        write_state(iter, &st, log_crc);

        snprintf(state_line, sizeof state_line,
                 "iter=%d,records=%ld,batch_crc=%08x,log_crc=%08x\n",
                 iter, st.n, batch_crc, log_crc);

        network_round(&t0, state_line);

        sleep_ms_capped(LOOP_SLEEP_MS, elapsed_seconds(&t0));
        iter++;
    }

    return 0;
}
