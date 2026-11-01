#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>

#define VARIATION_SEED     0x501463fd6f3fULL
#define RUN_SECONDS        120
#define LOOP_SLEEP_SEC     5
#define NET_TIMEOUT_SEC    3
#define BATCH_MAX          16
#define MSG_MAX            96
#define LOG_PATH           "/tmp/iot_readings.log"
#define LOG_ROTATE_BYTES   4096
#define STATE_PATH         "/tmp/iot_state.dat"

#define UDP_TELEMETRY_IP   "172.50.0.1"
#define UDP_TELEMETRY_PORT 5683
#define TCP_PROBE_IP       "172.50.0.2"
#define TCP_PROBE_PORT     1883
#define GATEWAY_IP         "192.168.1.1"
#define GATEWAY_PORT       80

static const char *ext_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define EXT_HOST_COUNT (sizeof(ext_hosts) / sizeof(ext_hosts[0]))

typedef struct {
    char   items[BATCH_MAX][MSG_MAX];
    size_t count;
} batch_t;

typedef struct {
    unsigned long iterations;
    unsigned long messages;
    unsigned int  checksum;
    unsigned long parsed;
} state_t;

typedef struct {
    unsigned long n;
    double mean;
    double m2;
} stats_t;

/* ---------- CPU helpers ---------- */

static unsigned int fletcher16(const unsigned char *data, size_t len)
{
    unsigned int s1 = 0, s2 = 0;
    size_t i;

    for (i = 0; i < len; i++) {
        s1 = (s1 + data[i]) % 255u;
        s2 = (s2 + s1) % 255u;
    }
    return (s2 << 8) | s1;
}

/* Welford running mean / variance */
static void stats_add(stats_t *s, double x)
{
    double d;

    s->n++;
    d = x - s->mean;
    s->mean += d / (double)s->n;
    s->m2 += d * (x - s->mean);
}

/* ---------- batch buffer ---------- */

static void batch_push(batch_t *b, const char *msg)
{
    if (b->count >= BATCH_MAX)
        return;
    strncpy(b->items[b->count], msg, MSG_MAX - 1);
    b->items[b->count][MSG_MAX - 1] = '\0';
    b->count++;
}

static size_t batch_serialize(const batch_t *b, char *out, size_t cap)
{
    size_t i, off = 0;

    for (i = 0; i < b->count; i++) {
        int n = snprintf(out + off, cap - off, "%s\n", b->items[i]);
        if (n < 0 || (size_t)n >= cap - off)
            break;
        off += (size_t)n;
    }
    out[off] = '\0';
    return off;
}

/* ---------- file helpers ---------- */

static int append_file(const char *path, const char *data, size_t len)
{
    ssize_t w;
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);

    if (fd < 0)
        return -1;
    w = write(fd, data, len);
    close(fd);
    return (w == (ssize_t)len) ? 0 : -1;
}

/* Read back the log, parse "R,ts,temp,hum" lines and return the count parsed */
static unsigned long verify_readings(stats_t *st)
{
    FILE *fp = fopen(LOG_PATH, "r");
    char line[MSG_MAX + 2];
    unsigned long parsed = 0;

    if (!fp)
        return 0;

    while (fgets(line, sizeof line, fp)) {
        long ts = 0;
        double t = 0.0, h = 0.0;

        if (sscanf(line, "R,%ld,%lf,%lf", &ts, &t, &h) == 3) {
            stats_add(st, t);
            parsed++;
        }
    }
    fclose(fp);
    return parsed;
}

static void rotate_log_if_needed(unsigned long iter)
{
    struct stat st;
    char rotated[] = LOG_PATH ".1";

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, rotated);

    if (iter % 7 == 0)
        unlink(rotated);
}

static void save_state(const state_t *s, double temp_mean)
{
    FILE *fp = fopen(STATE_PATH, "w");

    if (!fp)
        return;
    fprintf(fp, "iter %lu\nmsgs %lu\ncrc %04x\nparsed %lu\ntemp_mean %.3f\n",
            s->iterations, s->messages, s->checksum, s->parsed, temp_mean);
    fclose(fp);
}

static void load_state(state_t *s)
{
    FILE *fp = fopen(STATE_PATH, "r");
    unsigned int crc = 0;

    if (!fp)
        return;
    if (fscanf(fp, "iter %lu msgs %lu crc %x", &s->iterations, &s->messages, &crc) == 3)
        s->checksum = crc;
    fclose(fp);
}

/* ---------- network helpers ---------- */

static int resolve_ipv4(const char *host, char *ip_out, size_t cap)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, NULL, &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;

    sin = (struct sockaddr_in *)res->ai_addr;
    if (inet_ntop(AF_INET, &sin->sin_addr, ip_out, (socklen_t)cap) == NULL) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

/* Connect with a bounded timeout; returns a blocking socket with timeouts set, or -1 */
static int connect_timeout(const char *ip, int port, int timeout_sec)
{
    struct sockaddr_in sa;
    struct timeval tv;
    fd_set wfds;
    socklen_t elen = sizeof(int);
    int fd, flags, err = 0, rc;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((unsigned short)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);

    tv.tv_sec = timeout_sec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

static void udp_send(const char *ip, int port, const void *buf, size_t len)
{
    struct sockaddr_in sa;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((unsigned short)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, buf, len, 0, (struct sockaddr *)&sa, sizeof sa);

    close(fd);
}

static void tcp_probe(const char *ip, int port)
{
    static const char ping[] = "PING\r\n";
    int fd = connect_timeout(ip, port, NET_TIMEOUT_SEC);

    if (fd < 0)
        return;
    send(fd, ping, sizeof ping - 1, 0);
    close(fd);
}

/* Returns 0 if an HTTP status line was received, -1 otherwise */
static int http_get(const char *ip, int port, const char *host, const char *path)
{
    char req[256];
    char resp[512];
    ssize_t r, total = 0;
    int fd, n;

    fd = connect_timeout(ip, port, NET_TIMEOUT_SEC);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\n"
                 "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                 path, host);
    if (n <= 0 || (size_t)n >= sizeof req) {
        close(fd);
        return -1;
    }
    if (send(fd, req, (size_t)n, 0) != (ssize_t)n) {
        close(fd);
        return -1;
    }

    r = recv(fd, resp, sizeof resp - 1, 0);
    if (r > 0) {
        resp[r] = '\0';
        total = r;
    }
    while (r > 0 && total < 4096) {
        r = recv(fd, resp, sizeof resp, 0);
        if (r > 0)
            total += r;
    }

    close(fd);
    return (total > 0 && strncmp(resp, "HTTP/", 5) == 0) ? 0 : -1;
}

/* ---------- batch flush ---------- */

static void batch_flush(batch_t *b, state_t *st)
{
    char wire[BATCH_MAX * MSG_MAX + 1];
    size_t len;

    if (b->count == 0)
        return;

    len = batch_serialize(b, wire, sizeof wire);
    st->checksum = fletcher16((const unsigned char *)wire, len);

    append_file(LOG_PATH, wire, len);
    udp_send(UDP_TELEMETRY_IP, UDP_TELEMETRY_PORT, wire, len);

    st->messages += b->count;
    b->count = 0;
}

/* ---------- main ---------- */

int main(void)
{
    batch_t batch;
    state_t state;
    stats_t temp_stats;
    stats_t file_stats;
    time_t start;
    unsigned long iter = 0;
    size_t i;

    srand((unsigned int)(VARIATION_SEED & 0xffffffffULL));

    memset(&batch, 0, sizeof batch);
    memset(&state, 0, sizeof state);
    memset(&temp_stats, 0, sizeof temp_stats);
    memset(&file_stats, 0, sizeof file_stats);

    load_state(&state);
    iter = state.iterations;
    start = time(NULL);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        char msg[MSG_MAX];
        time_t now = time(NULL);
        double temp, hum;

        iter++;

        /* sensor sampling and simple statistics */
        for (i = 0; i < 4; i++) {
            temp = 18.0 + ((double)rand() / RAND_MAX) * 12.0;
            hum  = 35.0 + ((double)rand() / RAND_MAX) * 40.0;
            snprintf(msg, sizeof msg, "R,%ld,%.2f,%.2f", (long)now, temp, hum);
            batch_push(&batch, msg);
            stats_add(&temp_stats, temp);
        }
        snprintf(msg, sizeof msg, "S,%ld,%lu,%lu", (long)now, iter, state.messages);
        batch_push(&batch, msg);

        /* batch and send every second iteration */
        if (iter % 2 == 0)
            batch_flush(&batch, &state);

        /* internal device traffic */
        udp_send(UDP_TELEMETRY_IP, UDP_TELEMETRY_PORT, "TELEM\n", 6);
        tcp_probe(TCP_PROBE_IP, TCP_PROBE_PORT);
        http_get(GATEWAY_IP, GATEWAY_PORT, GATEWAY_IP, "/status");

        /* external DNS lookup then HTTP GET on port 80 */
        for (i = 0; i < EXT_HOST_COUNT; i++) {
            char ip[INET_ADDRSTRLEN];

            if (resolve_ipv4(ext_hosts[i], ip, sizeof ip) == 0)
                http_get(ip, 80, ext_hosts[i], "/");
        }

        /* disk activity: rotate, read back and verify, persist state */
        rotate_log_if_needed(iter);
        state.parsed = verify_readings(&file_stats);
        state.iterations = iter;
        save_state(&state, temp_stats.mean);

        /* sleep without overrunning the run window */
        {
            double left = RUN_SECONDS - difftime(time(NULL), start);

            if (left > 0.0)
                sleep(left < LOOP_SLEEP_SEC ? (unsigned int)left : LOOP_SLEEP_SEC);
        }
    }

    batch_flush(&batch, &state);
    state.iterations = iter;
    save_state(&state, temp_stats.mean);

    return 0;
}
