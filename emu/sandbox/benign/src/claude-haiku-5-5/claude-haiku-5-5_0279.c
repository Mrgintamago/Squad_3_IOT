#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define RUN_SECONDS      120
#define ITER_SLEEP       2
#define CONN_TIMEOUT     1
#define IO_TIMEOUT       2
#define TELEMETRY_PORT   9999
#define LOG_ROTATE_BYTES 8192
#define SEED             0x8e1b5a1f1232ULL

#define CONFIG_PATH "/tmp/iot_sync.conf"
#define CONFIG_TMP  "/tmp/iot_sync.conf.tmp"
#define LOG_PATH    "/tmp/iot_telemetry.log"
#define LOG_OLD     "/tmp/iot_telemetry.log.1"
#define READ_PATH   "/tmp/iot_readings.bin"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static uint64_t rng_state = SEED;

static uint32_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static uint32_t adler32(const unsigned char *d, size_t n)
{
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < n; i++) {
        a = (a + d[i]) % 65521;
        b = (b + a) % 65521;
    }
    return (b << 16) | a;
}

static void append_str(char *buf, size_t *len, size_t cap, const char *s)
{
    size_t n = strlen(s);
    if (*len + n + 1 > cap)
        return;
    memcpy(buf + *len, s, n);
    *len += n;
    buf[*len] = '\0';
}

/* Non-blocking connect with a timeout. Returns a blocking fd or -1. */
static int connect_timeout(const struct sockaddr *sa, socklen_t len, int timeout_sec)
{
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { timeout_sec, 0 };
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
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
    return fd;
}

/* Read config, bump counters, write it back atomically within /tmp. */
static void sync_config(void)
{
    static char in_buf[4096];
    char out_buf[4608];
    char tmp[128];
    size_t out_len = 0;
    size_t in_len = 0;
    long count = 0;
    int have_count = 0, have_port = 0;

    out_buf[0] = '\0';

    FILE *in = fopen(CONFIG_PATH, "r");
    if (in) {
        in_len = fread(in_buf, 1, sizeof in_buf - 1, in);
        fclose(in);
    }
    in_buf[in_len] = '\0';

    char *p = in_buf;
    while (*p) {
        char line[256];
        char *nl = strchr(p, '\n');
        size_t l = nl ? (size_t)(nl - p) : strlen(p);
        if (l >= sizeof line)
            l = sizeof line - 1;
        memcpy(line, p, l);
        line[l] = '\0';
        p = nl ? nl + 1 : p + strlen(p);

        if (strncmp(line, "sync_count=", 11) == 0) {
            count = strtol(line + 11, NULL, 10);
            have_count = 1;
            continue;
        }
        if (strncmp(line, "last_sync=", 10) == 0)
            continue;
        if (strncmp(line, "port=", 5) == 0)
            have_port = 1;

        append_str(out_buf, &out_len, sizeof out_buf, line);
        append_str(out_buf, &out_len, sizeof out_buf, "\n");
    }

    if (!have_count)
        count = 0;
    count++;

    if (!have_port) {
        append_str(out_buf, &out_len, sizeof out_buf, "server=172.50.0.1\n");
        append_str(out_buf, &out_len, sizeof out_buf, "port=8883\n");
    }

    snprintf(tmp, sizeof tmp, "sync_count=%ld\n", count);
    append_str(out_buf, &out_len, sizeof out_buf, tmp);
    snprintf(tmp, sizeof tmp, "last_sync=%ld\n", (long)time(NULL));
    append_str(out_buf, &out_len, sizeof out_buf, tmp);

    FILE *out = fopen(CONFIG_TMP, "w");
    if (out) {
        fwrite(out_buf, 1, out_len, out);
        fclose(out);
        rename(CONFIG_TMP, CONFIG_PATH);
    }
}

static void udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static void tcp_probe(const char *ip)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(80);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    int fd = connect_timeout((struct sockaddr *)&sa, sizeof sa, CONN_TIMEOUT);
    if (fd >= 0)
        close(fd);
}

/* Resolve host, send a small HTTP/1.0 GET on port 80, return status code or -1. */
static int http_get(const char *host)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res)
        return -1;

    int fd = connect_timeout(res->ai_addr, res->ai_addrlen, CONN_TIMEOUT);
    freeaddrinfo(res);
    if (fd < 0)
        return -1;

    struct timeval tv = { IO_TIMEOUT, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    char req[256];
    int rl = snprintf(req, sizeof req,
                      "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-sync/1.2\r\n"
                      "Connection: close\r\n\r\n", host);
    if (rl < 0 || rl >= (int)sizeof req) {
        close(fd);
        return -1;
    }
    if (send(fd, req, (size_t)rl, 0) != rl) {
        close(fd);
        return -1;
    }

    char resp[1024];
    size_t total = 0;
    while (total < sizeof resp - 1) {
        ssize_t n = recv(fd, resp + total, sizeof resp - 1 - total, 0);
        if (n <= 0)
            break;
        total += (size_t)n;
    }
    resp[total] = '\0';
    close(fd);

    if (total >= 12 && strncmp(resp, "HTTP/", 5) == 0)
        return atoi(resp + 9);
    return -1;
}

/* Generate 16 pseudo-readings and compute simple statistics. */
static void make_readings(uint32_t r[16], double *mean, double *var,
                          uint32_t *mn, uint32_t *mx)
{
    double sum = 0.0, sq = 0.0;
    *mn = UINT32_MAX;
    *mx = 0;

    for (int i = 0; i < 16; i++) {
        r[i] = rng_next() % 1000;
        sum += r[i];
        if (r[i] < *mn) *mn = r[i];
        if (r[i] > *mx) *mx = r[i];
    }
    *mean = sum / 16.0;
    for (int i = 0; i < 16; i++) {
        double d = r[i] - *mean;
        sq += d * d;
    }
    *var = sq / 16.0;
}

static size_t read_back(const char *path, unsigned char *buf, size_t cap)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    size_t n = fread(buf, 1, cap, f);
    fclose(f);
    return n;
}

static void disk_work(int iter, const uint32_t r[16], double mean, double var,
                      uint32_t mn, uint32_t mx)
{
    unsigned char buf[8192];
    unsigned char raw[16 * sizeof(uint32_t)];
    memcpy(raw, r, sizeof raw);
    uint32_t cks = adler32(raw, sizeof raw);

    FILE *lf = fopen(LOG_PATH, "a");
    if (lf) {
        fprintf(lf, "iter=%d mean=%.2f var=%.2f min=%u max=%u cks=%08x\n",
                iter, mean, var, (unsigned)mn, (unsigned)mx, (unsigned)cks);
        fclose(lf);
    }

    FILE *bf = fopen(READ_PATH, "ab");
    if (bf) {
        fwrite(r, sizeof r[0], 16, bf);
        fclose(bf);
    }

    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_OLD);

    if (iter % 5 == 0) {
        size_t n = read_back(READ_PATH, buf, sizeof buf);
        uint32_t rb = adler32(buf, n);
        lf = fopen(LOG_PATH, "a");
        if (lf) {
            fprintf(lf, "readback iter=%d bytes=%zu cks=%08x\n", iter, n, (unsigned)rb);
            fclose(lf);
        }
    }

    if (iter % 10 == 0)
        remove(READ_PATH);
}

int main(void)
{
    static const char *dummy_unused = NULL;
    (void)dummy_unused;

    time_t start = time(NULL);
    int iter = 0;

    while (time(NULL) - start < RUN_SECONDS) {
        iter++;

        sync_config();

        char msg[128];
        snprintf(msg, sizeof msg, "iter=%d ts=%ld", iter, (long)time(NULL));

        for (size_t i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
            udp_telemetry(internal_hosts[i], msg);
            tcp_probe(internal_hosts[i]);
            http_get(internal_hosts[i]);
        }

        for (size_t i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
            http_get(external_hosts[i]);
        }

        uint32_t r[16];
        double mean, var;
        uint32_t mn, mx;
        make_readings(r, &mean, &var, &mn, &mx);
        disk_work(iter, r, mean, var, mn, mx);

        sleep(ITER_SLEEP);
    }

    return 0;
}
