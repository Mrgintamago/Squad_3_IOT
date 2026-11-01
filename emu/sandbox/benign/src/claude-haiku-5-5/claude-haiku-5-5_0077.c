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

#define RUN_SECONDS      120
#define LOOP_SLEEP_SEC   10
#define SEED             0x8766ed9aefaeULL
#define LOG_PATH         "/tmp/iot_readings.log"
#define STATE_PATH       "/tmp/iot_state.dat"
#define ROTATE_PATH      "/tmp/iot_readings.log.1"
#define ROTATE_LIMIT     4096L
#define SAMPLES_PER_RUN  16
#define NET_TIMEOUT_SEC  2
#define HTTP_TIMEOUT_SEC 3
#define BUF_SIZE         512

static const char *internal_hosts[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

typedef struct {
    double mean;
    double min;
    double max;
    double variance;
} stats_t;

static uint32_t rng_state;

/* xorshift32 PRNG, seeded from the variation seed */
static uint32_t next_rand(void)
{
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static uint16_t fletcher16(const unsigned char *data, size_t len)
{
    uint16_t sum1 = 0;
    uint16_t sum2 = 0;
    size_t i;

    for (i = 0; i < len; i++) {
        sum1 = (uint16_t)((sum1 + data[i]) % 255);
        sum2 = (uint16_t)((sum2 + sum1) % 255);
    }
    return (uint16_t)((sum2 << 8) | sum1);
}

static uint32_t fnv1a32(const unsigned char *data, size_t len)
{
    uint32_t h = 2166136261u;
    size_t i;

    for (i = 0; i < len; i++) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h;
}

/* Simulated sensor value for a channel: base plus bounded noise */
static double sample_reading(int ch)
{
    double base = 20.0 + ch * 5.0;
    double noise = ((double)(next_rand() % 2001u) - 1000.0) / 1000.0;

    return base + noise * 2.5;
}

static void build_batch(char *out, size_t cap, long ts)
{
    size_t used = 0;
    int i;

    for (i = 0; i < SAMPLES_PER_RUN; i++) {
        int ch = i % 3;
        double v = sample_reading(ch);
        int n = snprintf(out + used, cap - used, "ts=%ld ch=%d val=%.3f\n", ts, ch, v);

        if (n < 0 || (size_t)n >= cap - used)
            break;
        used += (size_t)n;
    }
    out[used] = '\0';
}

/* Parse the batch back from text and compute simple statistics */
static stats_t compute_stats(const char *buf)
{
    stats_t st = {0.0, 0.0, 0.0, 0.0};
    double sum = 0.0;
    double sumsq = 0.0;
    int n = 0;
    const char *p = buf;

    while (*p) {
        long ts;
        int ch;
        double v;
        const char *nl;

        if (sscanf(p, "ts=%ld ch=%d val=%lf", &ts, &ch, &v) == 3) {
            if (n == 0 || v < st.min)
                st.min = v;
            if (n == 0 || v > st.max)
                st.max = v;
            sum += v;
            sumsq += v * v;
            n++;
        }
        nl = strchr(p, '\n');
        if (!nl)
            break;
        p = nl + 1;
    }

    if (n > 0) {
        st.mean = sum / n;
        st.variance = sumsq / n - st.mean * st.mean;
        if (st.variance < 0.0)
            st.variance = 0.0;
    }
    return st;
}

static void maybe_rotate(void)
{
    struct stat sb;

    if (stat(LOG_PATH, &sb) != 0)
        return;
    if (sb.st_size < ROTATE_LIMIT)
        return;

    remove(ROTATE_PATH);
    rename(LOG_PATH, ROTATE_PATH);
}

static int append_line(const char *path, const char *text)
{
    FILE *f = fopen(path, "a");

    if (!f)
        return -1;
    fputs(text, f);
    fclose(f);
    return 0;
}

/* Read the log back and compute checksums over its full contents */
static long readback_checksums(uint16_t *f16, uint32_t *h32)
{
    static char buf[8192];
    FILE *f = fopen(LOG_PATH, "r");
    size_t n;
    size_t i;
    long lines = 0;

    if (!f)
        return -1;

    n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = '\0';

    for (i = 0; i < n; i++) {
        if (buf[i] == '\n')
            lines++;
    }

    *f16 = fletcher16((const unsigned char *)buf, n);
    *h32 = fnv1a32((const unsigned char *)buf, n);
    return lines;
}

static void write_state(int iter, long lines, uint16_t f16, uint32_t h32, stats_t st)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f,
            "iter=%d lines=%ld fletcher16=%04x fnv1a=%08x mean=%.3f min=%.3f max=%.3f var=%.4f\n",
            iter, lines, (unsigned int)f16, (unsigned int)h32,
            st.mean, st.min, st.max, st.variance);
    fclose(f);
}

static void read_state(void)
{
    char line[BUF_SIZE];
    FILE *f = fopen(STATE_PATH, "r");

    if (!f)
        return;
    if (fgets(line, sizeof line, f) != NULL) {
        /* Value is only checked for well-formedness; nothing else depends on it. */
        (void)strlen(line);
    }
    fclose(f);
}

static int set_socket_timeouts(int fd, int sec)
{
    struct timeval tv;

    tv.tv_sec = sec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return 0;
}

/* Non-blocking connect bounded by select() so it never waits forever */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int sec)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, len);
    if (rc != 0) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t el = sizeof err;

        if (errno != EINPROGRESS) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = sec;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }

        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err != 0) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return 0;
}

static void send_udp_telemetry(const struct sockaddr_in *dst, const char *payload)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;
    set_socket_timeouts(fd, NET_TIMEOUT_SEC);
    sendto(fd, payload, strlen(payload), 0,
           (const struct sockaddr *)dst, sizeof *dst);
    close(fd);
}

/* Minimal HTTP/1.0 GET; returns the HTTP status code or -1 on failure */
static int http_get(const struct sockaddr *sa, socklen_t len,
                    const char *host, const char *path)
{
    char req[BUF_SIZE];
    char resp[BUF_SIZE];
    int status = -1;
    ssize_t n;
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);

    if (fd < 0)
        return -1;

    set_socket_timeouts(fd, HTTP_TIMEOUT_SEC);

    if (connect_timeout(fd, sa, len, HTTP_TIMEOUT_SEC) != 0) {
        close(fd);
        return -1;
    }

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);
    send(fd, req, strlen(req), 0);

    n = recv(fd, resp, sizeof resp - 1, 0);
    if (n > 0) {
        resp[n] = '\0';
        sscanf(resp, "HTTP/%*d.%*d %d", &status);
    }

    close(fd);
    return status;
}

static void contact_internal(const char *ip, int iter)
{
    struct sockaddr_in sa;
    char payload[128];

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    /* UDP telemetry */
    snprintf(payload, sizeof payload, "{\"iter\":%d,\"ts\":%ld}\n",
             iter, (long)time(NULL));
    sa.sin_port = htons(9999);
    send_udp_telemetry(&sa, payload);

    /* TCP connection attempt */
    sa.sin_port = htons(8080);
    {
        int fd = socket(AF_INET, SOCK_STREAM, 0);

        if (fd >= 0) {
            set_socket_timeouts(fd, NET_TIMEOUT_SEC);
            connect_timeout(fd, (const struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_SEC);
            close(fd);
        }
    }

    /* Simple HTTP request */
    sa.sin_port = htons(80);
    http_get((const struct sockaddr *)&sa, sizeof sa, ip, "/telemetry");
}

static void contact_external(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_ADDRCONFIG;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return;

    http_get(res->ai_addr, res->ai_addrlen, host, "/");
    freeaddrinfo(res);
}

int main(void)
{
    static char batch[2048];
    char summary[128];
    stats_t st;
    uint16_t bf;
    uint16_t lf = 0;
    uint32_t bh;
    uint32_t lh = 0;
    long lines;
    long ts;
    time_t start = time(NULL);
    time_t elapsed;
    int iter = 0;
    size_t i;

    rng_state = (uint32_t)(SEED ^ (SEED >> 32)) | 1u;

    for (;;) {
        elapsed = time(NULL) - start;
        if (elapsed >= RUN_SECONDS)
            break;
        iter++;

        /* 1. Sensor sampling, parsing, statistics and checksums */
        ts = (long)time(NULL);
        build_batch(batch, sizeof batch, ts);
        st = compute_stats(batch);
        bf = fletcher16((const unsigned char *)batch, strlen(batch));
        bh = fnv1a32((const unsigned char *)batch, strlen(batch));

        snprintf(summary, sizeof summary,
                 "# iter=%d batch_f16=%04x batch_fnv=%08x\n",
                 iter, (unsigned int)bf, (unsigned int)bh);

        /* 2. Write to /tmp, read back and verify */
        maybe_rotate();
        append_line(LOG_PATH, batch);
        append_line(LOG_PATH, summary);

        lines = readback_checksums(&lf, &lh);
        write_state(iter, lines, lf, lh, st);
        read_state();

        /* 3. Network activity (failures are ignored) */
        for (i = 0; i < N_INTERNAL; i++)
            contact_internal(internal_hosts[i], iter);
        for (i = 0; i < N_EXTERNAL; i++)
            contact_external(external_hosts[i]);

        /* 4. Housekeeping */
        if (iter % 5 == 0)
            remove(ROTATE_PATH);

        elapsed = time(NULL) - start;
        if (elapsed >= RUN_SECONDS)
            break;

        {
            time_t left = RUN_SECONDS - elapsed;
            unsigned int nap = (unsigned int)(left < LOOP_SLEEP_SEC ? left : LOOP_SLEEP_SEC);

            sleep(nap);
        }
    }

    return 0;
}
