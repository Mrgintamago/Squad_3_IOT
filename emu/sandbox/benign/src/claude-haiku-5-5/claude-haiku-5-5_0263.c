/*
 * iot_telemetry.c - batching telemetry agent for an OpenWrt IoT node.
 * Built with the OpenWrt musl toolchain. Runs for about 120 seconds.
 * Variation seed: 6d094fe9669f
 */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <errno.h>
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

#define VARIATION_SEED   0x6d094fe9669fULL
#define RUN_SECONDS      120
#define SLEEP_MIN_S      4
#define SLEEP_MAX_S      6
#define BATCH_MAX        32
#define TOPIC_LEN        48
#define PAYLOAD_LEN      96
#define NET_TIMEOUT_S   2
#define HTTP_BUF_LEN     512
#define WINDOW           16
#define LOG_PATH         "/tmp/iot_readings.csv"
#define LOG_ROTATED      "/tmp/iot_readings.csv.1"
#define STATE_PATH       "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES 4096

struct reading {
    time_t ts;
    double temp;
    double humidity;
    unsigned int seq;
};

struct msg {
    char topic[TOPIC_LEN];
    char payload[PAYLOAD_LEN];
};

static struct msg batch[BATCH_MAX];
static int batch_len = 0;
static unsigned int seq_no = 0;
static int rotations = 0;
static uint32_t crc_table[256];
static double win_t[WINDOW];
static int win_n = 0;
static int win_pos = 0;

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

/* ---------- checksum ---------- */

static void crc_init(void)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : (c >> 1);
        crc_table[i] = c;
    }
}

static uint32_t crc32_update(uint32_t crc, const void *data, size_t len)
{
    const unsigned char *p = data;
    crc = ~crc;
    while (len--)
        crc = crc_table[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

/* ---------- sensor and statistics ---------- */

static void sample_sensor(struct reading *r)
{
    r->ts = time(NULL);
    r->temp = 18.0 + (rand() % 1000) / 100.0;
    r->humidity = 30.0 + (rand() % 4000) / 100.0;
    r->seq = ++seq_no;
}

static void window_push(double v)
{
    win_t[win_pos] = v;
    win_pos = (win_pos + 1) % WINDOW;
    if (win_n < WINDOW)
        win_n++;
}

static void window_stats(double *mean, double *var)
{
    double s = 0.0, ss = 0.0;
    for (int i = 0; i < win_n; i++)
        s += win_t[i];
    *mean = win_n ? s / win_n : 0.0;
    for (int i = 0; i < win_n; i++) {
        double d = win_t[i] - *mean;
        ss += d * d;
    }
    *var = win_n ? ss / win_n : 0.0;
}

/* ---------- batching ---------- */

static void batch_add(const char *topic, const char *payload)
{
    if (batch_len >= BATCH_MAX)
        return;
    snprintf(batch[batch_len].topic, TOPIC_LEN, "%s", topic);
    snprintf(batch[batch_len].payload, PAYLOAD_LEN, "%s", payload);
    batch_len++;
}

/* ---------- file helpers (only under /tmp) ---------- */

static int append_file(const char *path, const void *data, size_t len)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0)
        return -1;
    ssize_t w = write(fd, data, len);
    close(fd);
    return (w == (ssize_t)len) ? 0 : -1;
}

static void rotate_log_if_big(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) != 0)
        return;
    if (st.st_size < LOG_ROTATE_BYTES)
        return;
    remove(LOG_ROTATED);
    if (rename(LOG_PATH, LOG_ROTATED) == 0)
        rotations++;
}

static uint32_t verify_log_crc(void)
{
    FILE *f = fopen(LOG_PATH, "r");
    if (!f)
        return 0;
    uint32_t crc = 0;
    unsigned char buf[256];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        crc = crc32_update(crc, buf, n);
    fclose(f);
    return crc;
}

static void save_state(uint32_t log_crc)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "seq=%u\nrot=%d\ncrc=%08lx\n",
            seq_no, rotations, (unsigned long)log_crc);
    fclose(f);
}

static void load_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return;
    char line[64];
    unsigned int seq;
    int rot;
    if (fgets(line, sizeof line, f) && sscanf(line, "seq=%u", &seq) == 1)
        seq_no = seq;
    if (fgets(line, sizeof line, f) && sscanf(line, "rot=%d", &rot) == 1)
        rotations = rot;
    fclose(f);
}

/* ---------- network (short timeouts, failures are silent) ---------- */

static int connect_timeout(const char *host, int port, int timeout_s)
{
    struct addrinfo hints, *res = NULL;
    char portstr[8];
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(portstr, sizeof portstr, "%d", port);

    if (getaddrinfo(host, portstr, &hints, &res) != 0 || !res)
        return -1;

    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        freeaddrinfo(res);
        return -1;
    }

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);

    if (rc != 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc != 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { timeout_s, 0 };
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t el = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    struct timeval io = { timeout_s, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
    return fd;
}

static int http_get(const char *host, int port, const char *path)
{
    int fd = connect_timeout(host, port, NET_TIMEOUT_S);
    if (fd < 0)
        return -1;

    char req[256];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: iot-telemetry/1.0\r\n"
                     "Connection: close\r\n\r\n", path, host);
    if (n <= 0 || (size_t)n >= sizeof req) {
        close(fd);
        return -1;
    }
    send(fd, req, (size_t)n, 0);

    char resp[HTTP_BUF_LEN];
    ssize_t got = recv(fd, resp, sizeof resp - 1, 0);
    close(fd);
    if (got <= 0)
        return -1;

    resp[got] = '\0';
    int status = 0;
    sscanf(resp, "HTTP/%*d.%*d %d", &status);
    return status;
}

static int udp_send(const char *host, int port, const void *buf, size_t len)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, host, &sa.sin_addr) != 1)
        return -1;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;

    ssize_t n = sendto(fd, buf, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return (n == (ssize_t)len) ? 0 : -1;
}

/* ---------- batch flush ---------- */

static void batch_flush(void)
{
    if (batch_len == 0)
        return;

    char buf[BATCH_MAX * (TOPIC_LEN + PAYLOAD_LEN + 4)];
    size_t off = 0;
    for (int i = 0; i < batch_len; i++) {
        int n = snprintf(buf + off, sizeof buf - off, "%s %s\n",
                         batch[i].topic, batch[i].payload);
        if (n < 0 || (size_t)n >= sizeof buf - off)
            break;
        off += (size_t)n;
    }

    append_file(LOG_PATH, buf, off);
    udp_send(internal_hosts[0], 1883, buf, off);
    batch_len = 0;
}

/* ---------- periodic network activity ---------- */

static void network_round(int iter)
{
    char payload[PAYLOAD_LEN];

    int fd = connect_timeout(internal_hosts[1], 1883, NET_TIMEOUT_S);
    snprintf(payload, sizeof payload, "result=%d", fd >= 0 ? 1 : 0);
    if (fd >= 0)
        close(fd);
    batch_add("iot/node01/tcp", payload);

    int st = http_get(internal_hosts[2], 80, "/status");
    snprintf(payload, sizeof payload, "status=%d", st);
    batch_add("iot/node01/http", payload);

    if (iter % 6 == 0) {
        for (size_t i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
            int es = http_get(external_hosts[i], 80, "/");
            snprintf(payload, sizeof payload, "%s status=%d",
                     external_hosts[i], es);
            batch_add("iot/node01/ext", payload);
        }
    }
}

/* ---------- main loop ---------- */

static void sleep_until_next(time_t deadline)
{
    int span = SLEEP_MAX_S - SLEEP_MIN_S + 1;
    int s = SLEEP_MIN_S + rand() % span;
    time_t now = time(NULL);
    if (now + s > deadline)
        s = (int)(deadline - now);
    if (s > 0)
        sleep((unsigned int)s);
}

int main(void)
{
    time_t start = time(NULL);
    time_t deadline = start + RUN_SECONDS;

    unsigned long long mix = VARIATION_SEED ^ (unsigned long long)start;
    srand((unsigned int)(mix ^ (mix >> 32)));

    crc_init();
    load_state();

    int iter = 0;
    uint32_t log_crc = 0;

    while (time(NULL) < deadline) {
        struct reading r;
        sample_sensor(&r);
        window_push(r.temp);

        char payload[PAYLOAD_LEN];
        snprintf(payload, sizeof payload,
                 "seq=%u,ts=%ld,t=%.2f,h=%.2f",
                 r.seq, (long)r.ts, r.temp, r.humidity);
        uint32_t c = crc32_update(0, payload, strlen(payload));
        snprintf(payload, sizeof payload,
                 "seq=%u,ts=%ld,t=%.2f,h=%.2f,crc=%08lx",
                 r.seq, (long)r.ts, r.temp, r.humidity, (unsigned long)c);
        batch_add("iot/node01/telemetry", payload);

        iter++;

        if (iter % 4 == 0) {
            double mean, var;
            window_stats(&mean, &var);
            snprintf(payload, sizeof payload, "mean_t=%.2f,var_t=%.4f", mean, var);
            batch_add("iot/node01/stats", payload);
        }

        if (iter % 3 == 0)
            network_round(iter);

        if (batch_len >= BATCH_MAX / 2 || iter % 4 == 0)
            batch_flush();

        rotate_log_if_big();

        if (iter % 5 == 0)
            log_crc = verify_log_crc();

        save_state(log_crc);

        sleep_until_next(deadline);
    }

    batch_flush();
    save_state(verify_log_crc());
    return 0;
}
