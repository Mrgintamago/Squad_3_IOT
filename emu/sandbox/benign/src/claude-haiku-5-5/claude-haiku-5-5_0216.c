#define _DEFAULT_SOURCE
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

#define RUN_SECONDS         120
#define LOG_DIR             "/tmp/iot_telemetry"
#define LOG_PATH            LOG_DIR "/app.log"
#define STATE_PATH          LOG_DIR "/state.dat"
#define READINGS_PATH       LOG_DIR "/readings.csv"
#define LOG_MAX_BYTES       4096
#define LOG_MAX_AGE_SEC     30
#define LOG_KEEP            3
#define IO_TIMEOUT_SEC      2
#define CONNECT_TIMEOUT_MS  1500
#define UDP_PORT            5683
#define HTTP_PORT           80
#define READ_BUF            2048
#define READING_COUNT      64
#define LOOP_SLEEP_SEC      2

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL  (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL  (sizeof external_hosts / sizeof external_hosts[0])

static uint64_t rng_state = 0xa47485388dfcULL;

static uint64_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

/* ---------- CPU work ---------- */

static uint32_t crc32_buf(const unsigned char *d, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= d[i];
        for (int k = 0; k < 8; k++)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

/* Generate readings, write them to a CSV, read them back, and compute stats. */
static int readings_roundtrip(double *out_mean, double *out_var, uint32_t *out_crc)
{
    static double vals[READING_COUNT];
    static char buf[8192];
    FILE *f;
    size_t n;
    double sum = 0.0, sumsq = 0.0;
    int cnt = 0;
    char *line;

    for (int i = 0; i < READING_COUNT; i++)
        vals[i] = 20.0 + (double)(rng_next() % 10000) / 1000.0;

    f = fopen(READINGS_PATH, "w");
    if (!f)
        return -1;
    for (int i = 0; i < READING_COUNT; i++)
        fprintf(f, "%d,%.3f\n", i, vals[i]);
    fclose(f);

    f = fopen(READINGS_PATH, "r");
    if (!f)
        return -1;
    n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = '\0';

    line = strtok(buf, "\n");
    while (line) {
        double v;
        if (sscanf(line, "%*d,%lf", &v) == 1) {
            sum += v;
            sumsq += v * v;
            cnt++;
        }
        line = strtok(NULL, "\n");
    }
    if (cnt == 0)
        return -1;

    *out_mean = sum / cnt;
    *out_var = sumsq / cnt - (*out_mean) * (*out_mean);
    *out_crc = crc32_buf((const unsigned char *)buf, n);
    return 0;
}

/* ---------- Disk logging and rotation ---------- */

static void ensure_dir(void)
{
    mkdir(LOG_DIR, 0755); /* EEXIST is fine */
}

static long file_size(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0)
        return -1;
    return (long)st.st_size;
}

static void rotate_logs(void)
{
    char oldp[256], newp[256];

    snprintf(oldp, sizeof oldp, "%s.%d", LOG_PATH, LOG_KEEP);
    remove(oldp);

    for (int i = LOG_KEEP - 1; i >= 1; i--) {
        snprintf(oldp, sizeof oldp, "%s.%d", LOG_PATH, i);
        snprintf(newp, sizeof newp, "%s.%d", LOG_PATH, i + 1);
        rename(oldp, newp);
    }
    snprintf(newp, sizeof newp, "%s.1", LOG_PATH);
    rename(LOG_PATH, newp);
}

static void app_log(const char *msg)
{
    static time_t created = 0;
    time_t now = time(NULL);
    long sz;
    FILE *f;

    if (created == 0)
        created = now;

    sz = file_size(LOG_PATH);
    if ((sz >= 0 && sz > LOG_MAX_BYTES) || (now - created) > LOG_MAX_AGE_SEC) {
        rotate_logs();
        created = now;
    }

    f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%ld %s\n", (long)now, msg);
    fclose(f);
}

/* ---------- Persistent state ---------- */

static unsigned long load_state_iter(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned long v = 0;
    if (!f)
        return 0;
    if (fscanf(f, "iter=%lu", &v) != 1)
        v = 0;
    fclose(f);
    return v;
}

static void save_state(unsigned long iter, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iter=%lu\ncrc=%08x\n", iter, crc);
    fclose(f);
}

/* ---------- Networking ---------- */

static int make_addr(const char *ip, int port, struct sockaddr_in *a)
{
    memset(a, 0, sizeof *a);
    a->sin_family = AF_INET;
    a->sin_port = htons((uint16_t)port);
    return inet_pton(AF_INET, ip, &a->sin_addr) == 1 ? 0 : -1;
}

static void send_udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in a;
    int s;

    if (make_addr(ip, UDP_PORT, &a) != 0)
        return;
    s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0)
        return;
    sendto(s, payload, strlen(payload), 0, (struct sockaddr *)&a, sizeof a);
    close(s);
}

/* Connect with a bounded timeout. Returns 0 on success, -1 otherwise. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, sa, len);
    if (rc != 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t el = sizeof err;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = (err == 0) ? 0 : -1;
        } else {
            rc = -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return rc == 0 ? 0 : -1;
}

static int tcp_probe(const char *ip, int port)
{
    struct sockaddr_in a;
    int s, rc;

    if (make_addr(ip, port, &a) != 0)
        return -1;
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0)
        return -1;
    rc = connect_timeout(s, (struct sockaddr *)&a, sizeof a, CONNECT_TIMEOUT_MS);
    close(s);
    return rc;
}

/* Send a minimal HTTP/1.0 GET over the given address. Returns status code or -1. */
static int http_get_addr(const struct sockaddr *sa, socklen_t len,
                         const char *host, const char *path)
{
    struct timeval tv;
    char req[512];
    char buf[READ_BUF];
    int status = -1;
    ssize_t n;
    int s;

    s = socket(sa->sa_family, SOCK_STREAM, 0);
    if (s < 0)
        return -1;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    if (connect_timeout(s, sa, len, CONNECT_TIMEOUT_MS) != 0) {
        close(s);
        return -1;
    }

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);
    send(s, req, strlen(req), 0);

    n = recv(s, buf, sizeof buf - 1, 0);
    if (n > 0) {
        buf[n] = '\0';
        sscanf(buf, "HTTP/%*s %d", &status);
    }

    close(s);
    return status;
}

static int http_get_internal(const char *ip)
{
    struct sockaddr_in a;
    if (make_addr(ip, HTTP_PORT, &a) != 0)
        return -1;
    return http_get_addr((struct sockaddr *)&a, sizeof a, ip, "/status");
}

static int http_get_external(const char *host)
{
    struct addrinfo hints, *res = NULL, *p;
    int status = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;

    for (p = res; p && status < 0; p = p->ai_next)
        status = http_get_addr(p->ai_addr, p->ai_addrlen, host, "/");

    freeaddrinfo(res);
    return status;
}

/* ---------- Main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    unsigned long iter;
    char msg[256];
    char payload[128];

    ensure_dir();
    iter = load_state_iter();

    for (;;) {
        double elapsed = difftime(time(NULL), start);
        double mean = 0.0, var = 0.0;
        uint32_t crc = 0;
        size_t i;

        if (elapsed >= RUN_SECONDS)
            break;
        iter++;

        /* CPU + disk: readings, stats, checksum */
        if (readings_roundtrip(&mean, &var, &crc) == 0)
            snprintf(msg, sizeof msg, "iter=%lu readings mean=%.3f var=%.3f crc=%08x",
                     iter, mean, var, crc);
        else
            snprintf(msg, sizeof msg, "iter=%lu readings unavailable", iter);
        app_log(msg);

        /* Occasionally delete the readings file */
        if (iter % 10 == 0)
            remove(READINGS_PATH);

        /* UDP telemetry to internal endpoints */
        snprintf(payload, sizeof payload, "{\"iter\":%lu,\"crc\":\"%08x\"}", iter, crc);
        for (i = 0; i < N_INTERNAL; i++)
            send_udp_telemetry(internal_hosts[i], payload);

        /* TCP connection attempt and HTTP GET to internal endpoints */
        for (i = 0; i < N_INTERNAL; i++) {
            int tcp_ok = tcp_probe(internal_hosts[i], HTTP_PORT);
            int status = http_get_internal(internal_hosts[i]);
            snprintf(msg, sizeof msg, "internal %s tcp=%s http_status=%d",
                     internal_hosts[i], tcp_ok == 0 ? "open" : "closed", status);
            app_log(msg);
        }

        /* DNS lookup and HTTP GET to external hosts */
        for (i = 0; i < N_EXTERNAL; i++) {
            int status = http_get_external(external_hosts[i]);
            snprintf(msg, sizeof msg, "external %s http_status=%d",
                     external_hosts[i], status);
            app_log(msg);
        }

        save_state(iter, crc);
        sleep(LOOP_SLEEP_SEC);
    }

    app_log("run complete");
    return 0;
}
