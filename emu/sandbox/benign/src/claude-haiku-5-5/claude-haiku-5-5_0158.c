/*
 * iot_agent.c - heartbeat, telemetry and logging agent for an OpenWrt node.
 * Build: gcc -std=c99 -Wall -Wextra -o iot_agent iot_agent.c
 */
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

#define RUN_SECONDS         120
#define LOOP_SLEEP_SEC      4
#define NET_TIMEOUT_MS      800
#define CTRL_PORT           9000
#define TELEMETRY_PORT      5140
#define LOG_ROTATE_BYTES    1536
#define READINGS_PER_CYCLE  16
#define SEED                0xdfce7229a667ULL

static const char *CONTROLLER_IP = "192.168.1.1";
static const char *INTERNAL_IPS[] = { "172.50.0.1", "172.50.0.2" };
static const char *EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof INTERNAL_IPS / sizeof INTERNAL_IPS[0])
#define N_EXTERNAL (sizeof EXTERNAL_HOSTS / sizeof EXTERNAL_HOSTS[0])

static const char READINGS_PATH[] = "/tmp/iot_readings.log";
static const char ROTATED_PATH[]  = "/tmp/iot_readings.log.1";
static const char STATE_PATH[]    = "/tmp/iot_state.dat";
static const char STATE_TMP[]     = "/tmp/iot_state.tmp";

static uint64_t rng_state = SEED;
static uint32_t crc_table[256];

static uint32_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static void crc_init(void)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crc_table[i] = c;
    }
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++)
        c = crc_table[(c ^ p[i]) & 0xFFu] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

/* ---------- socket helpers ---------- */

static void set_timeouts(int fd, int ms)
{
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static void make_v4(const char *ip, uint16_t port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    inet_pton(AF_INET, ip, &sa->sin_addr);
}

/* Returns a connected blocking TCP fd with timeouts applied, or -1. */
static int connect_timeout(const struct sockaddr *sa, socklen_t len, int ms)
{
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        return -1;
    }

    if (connect(fd, sa, len) < 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv;
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t el = sizeof err;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) < 0 || err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    set_timeouts(fd, ms);
    return fd;
}

/* ---------- network activities ---------- */

static void heartbeat(int udp, uint32_t seq, long uptime, unsigned *missed)
{
    if (udp < 0) {
        (*missed)++;
        return;
    }

    struct sockaddr_in ctrl;
    make_v4(CONTROLLER_IP, CTRL_PORT, &ctrl);

    char pkt[96];
    int n = snprintf(pkt, sizeof pkt, "HB seq=%u uptime=%ld\n", (unsigned)seq, uptime);
    if (n > 0)
        sendto(udp, pkt, (size_t)n, 0, (struct sockaddr *)&ctrl, sizeof ctrl);

    char reply[96];
    struct sockaddr_in from;
    socklen_t fl = sizeof from;
    ssize_t r = recvfrom(udp, reply, sizeof reply - 1, 0, (struct sockaddr *)&from, &fl);
    if (r > 0) {
        unsigned rseq = 0;
        reply[r] = '\0';
        if (sscanf(reply, "ACK seq=%u", &rseq) == 1 && rseq == (unsigned)seq) {
            *missed = 0;
            return;
        }
    }
    (*missed)++;
}

static void send_telemetry(int udp, uint32_t seq, double mean, double var, uint32_t crc)
{
    if (udp < 0)
        return;

    char pkt[128];
    int n = snprintf(pkt, sizeof pkt, "TEL seq=%u mean=%.2f var=%.4f crc=%08x\n",
                     (unsigned)seq, mean, var, (unsigned)crc);
    if (n <= 0)
        return;

    for (size_t i = 0; i < N_INTERNAL; i++) {
        struct sockaddr_in dst;
        make_v4(INTERNAL_IPS[i], TELEMETRY_PORT, &dst);
        sendto(udp, pkt, (size_t)n, 0, (struct sockaddr *)&dst, sizeof dst);
    }
}

static void tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sa;
    make_v4(ip, port, &sa);
    int fd = connect_timeout((struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_MS);
    if (fd >= 0)
        close(fd);
}

/* Sends a minimal HTTP/1.1 GET and reads the status code. Returns 0 on success. */
static int http_get(const struct sockaddr *sa, socklen_t len, const char *host,
                    const char *path, int *status)
{
    int fd = connect_timeout(sa, len, NET_TIMEOUT_MS * 2);
    if (fd < 0)
        return -1;

    char req[256];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: iot-agent/1.0\r\n"
                     "Connection: close\r\n\r\n",
                     path, host);
    if (n <= 0 || (size_t)n >= sizeof req || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    char buf[512];
    ssize_t r = recv(fd, buf, sizeof buf - 1, 0);
    close(fd);
    if (r <= 0)
        return -1;

    buf[r] = '\0';
    int code = 0;
    if (sscanf(buf, "HTTP/%*d.%*d %d", &code) != 1)
        return -1;
    *status = code;
    return 0;
}

static void http_probe(const char *ip, const char *path)
{
    struct sockaddr_in sa;
    int status = 0;
    make_v4(ip, 80, &sa);
    http_get((struct sockaddr *)&sa, sizeof sa, ip, path, &status);
}

static void resolve_and_get(const char *host)
{
    struct addrinfo hints, *res = NULL, *ai;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return;

    int tried = 0, status = 0;
    for (ai = res; ai && tried < 2; ai = ai->ai_next, tried++) {
        if (http_get(ai->ai_addr, ai->ai_addrlen, host, "/", &status) == 0)
            break;
    }
    freeaddrinfo(res);
}

/* ---------- disk activities ---------- */

static void rotate_if_big(void)
{
    struct stat st;
    if (stat(READINGS_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        remove(ROTATED_PATH);
        rename(READINGS_PATH, ROTATED_PATH);
    }
}

/* Generates a batch of readings, appends it to the log and returns its CRC. */
static uint32_t append_batch(uint32_t seq)
{
    char buf[1024];
    size_t used = 0;

    for (int i = 0; i < READINGS_PER_CYCLE; i++) {
        double v = 20.0 + (double)(rng_next() % 1000) / 100.0;
        int n = snprintf(buf + used, sizeof buf - used, "%u,%.2f\n", (unsigned)seq, v);
        if (n < 0 || (size_t)n >= sizeof buf - used)
            break;
        used += (size_t)n;
    }

    uint32_t crc = crc32_buf((const unsigned char *)buf, used);

    FILE *f = fopen(READINGS_PATH, "a");
    if (f) {
        fwrite(buf, 1, used, f);
        fclose(f);
    }
    return crc;
}

/* Reads the log back and computes mean and variance (Welford). Returns 0 on success. */
static int read_back_stats(double *mean, double *var)
{
    FILE *f = fopen(READINGS_PATH, "r");
    if (!f)
        return -1;

    char line[64];
    double v, m = 0.0, m2 = 0.0;
    long n = 0;

    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "%*u,%lf", &v) == 1) {
            n++;
            double d = v - m;
            m += d / (double)n;
            m2 += d * (v - m);
        }
    }
    fclose(f);

    if (n == 0)
        return -1;

    *mean = m;
    *var = (n > 1) ? m2 / (double)(n - 1) : 0.0;
    return 0;
}

static void save_state(uint32_t seq, unsigned missed, long uptime)
{
    FILE *f = fopen(STATE_TMP, "w");
    if (!f)
        return;
    fprintf(f, "seq=%u\nmissed=%u\nuptime=%ld\n", (unsigned)seq, missed, uptime);
    fclose(f);
    rename(STATE_TMP, STATE_PATH);
}

static int load_state(uint32_t *seq, unsigned *missed)
{
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return -1;

    unsigned s = 0, m = 0;
    int ok = fscanf(f, "seq=%u\nmissed=%u", &s, &m);
    fclose(f);

    if (ok != 2)
        return -1;
    *seq = s;
    *missed = m;
    return 0;
}

/* ---------- main ---------- */

int main(void)
{
    crc_init();

    time_t start = time(NULL);
    uint32_t seq = 0;
    unsigned missed = 0;
    load_state(&seq, &missed);

    int udp = socket(AF_INET, SOCK_DGRAM, 0);
    if (udp >= 0)
        set_timeouts(udp, 300);

    for (;;) {
        long elapsed = (long)(time(NULL) - start);
        if (elapsed >= RUN_SECONDS)
            break;

        seq++;

        /* 1. heartbeat to controller and reply tracking */
        heartbeat(udp, seq, elapsed, &missed);

        /* 2. disk: rotate, append, read back and compute statistics */
        rotate_if_big();
        uint32_t crc = append_batch(seq);
        double mean = 0.0, var = 0.0;
        if (read_back_stats(&mean, &var) != 0) {
            mean = 0.0;
            var = 0.0;
        }

        /* 3. telemetry to internal peers */
        send_telemetry(udp, seq, mean, var, crc);

        /* 4. internal TCP attempts and HTTP request */
        for (size_t i = 0; i < N_INTERNAL; i++)
            tcp_probe(INTERNAL_IPS[i], 8080);
        http_probe("192.168.1.1", "/status");

        /* 5. external DNS lookup and HTTP GET */
        for (size_t i = 0; i < N_EXTERNAL; i++)
            resolve_and_get(EXTERNAL_HOSTS[i]);

        /* 6. housekeeping */
        if (seq % 5 == 0)
            remove(ROTATED_PATH);
        save_state(seq, missed, (long)(time(NULL) - start));

        /* 7. sleep until next cycle, without exceeding the run window */
        long remaining = RUN_SECONDS - (long)(time(NULL) - start);
        if (remaining <= 0)
            break;
        sleep((unsigned)(remaining < LOOP_SLEEP_SEC ? remaining : LOOP_SLEEP_SEC));
    }

    if (udp >= 0)
        close(udp);
    return 0;
}
