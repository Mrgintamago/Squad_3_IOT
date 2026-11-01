#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS       120
#define IO_TIMEOUT_SEC    2
#define LOOP_SLEEP_SEC    5
#define HTTP_PORT         80
#define TELEMETRY_PORT    5514
#define HTTP_BUF_SIZE     1024
#define READINGS_MAX      256
#define LOG_ROTATE_BYTES  4096
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define READINGS_PATH     "/tmp/iot_readings.bin"
#define STATE_PATH        "/tmp/iot_state.txt"
#define MANIFEST_PATH     "/tmp/iot_fw_manifest.json"
#define MANIFEST_HOST     "example.com"
#define MANIFEST_PATHURL  "/firmware/manifest.json"

static const char *INTERNAL_HOSTS[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };

static uint32_t rng_state = 0xe78710b7u;

struct reading {
    uint32_t ts;
    int32_t  value;
};

static uint32_t rng_next(void)
{
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state;
}

static uint32_t crc32_update(uint32_t crc, const unsigned char *p, size_t n)
{
    size_t i;
    int k;

    crc = ~crc;
    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
    }
    return ~crc;
}

static void log_line(const char *fmt, ...)
{
    struct stat st;
    char line[256];
    va_list ap;
    int fd;

    if (stat(LOG_PATH, &st) == 0 && st.st_size >= LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_PATH ".1");

    fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0)
        return;

    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);

    {
        char out[320];
        int n = snprintf(out, sizeof(out), "[%lu] %s\n", (unsigned long)time(NULL), line);
        if (n > 0)
            write(fd, out, (size_t)n);
    }
    close(fd);
}

static int connect_with_timeout(int fd, const struct sockaddr *sa, socklen_t len)
{
    int flags, rc, err = 0;
    socklen_t elen = sizeof(err);
    fd_set wfds;
    struct timeval tv;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = IO_TIMEOUT_SEC;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0)
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        else
            err = ETIMEDOUT;
        rc = (err == 0) ? 0 : -1;
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

static int tcp_open(const char *host, int port)
{
    struct addrinfo hints, *res = NULL;
    char portstr[8];
    struct timeval tv;
    int fd;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(portstr, sizeof(portstr), "%d", port);

    if (getaddrinfo(host, portstr, &hints, &res) != 0 || res == NULL)
        return -1;

    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        freeaddrinfo(res);
        return -1;
    }

    if (connect_with_timeout(fd, res->ai_addr, res->ai_addrlen) < 0) {
        freeaddrinfo(res);
        close(fd);
        return -1;
    }
    freeaddrinfo(res);

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    return fd;
}

static ssize_t http_get(const char *host, const char *path, char *buf, size_t cap)
{
    char req[512];
    size_t total = 0;
    ssize_t n;
    int fd, rlen;

    if (cap == 0)
        return -1;
    buf[0] = '\0';

    fd = tcp_open(host, HTTP_PORT);
    if (fd < 0)
        return -1;

    rlen = snprintf(req, sizeof(req),
                    "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/1.0\r\nConnection: close\r\n\r\n",
                    path, host);
    if (rlen <= 0 || send(fd, req, (size_t)rlen, 0) != rlen) {
        close(fd);
        return -1;
    }

    while (total < cap - 1) {
        n = recv(fd, buf + total, cap - 1 - total, 0);
        if (n <= 0)
            break;
        total += (size_t)n;
    }
    buf[total] = '\0';
    close(fd);
    return (ssize_t)total;
}

static int parse_status(const char *buf)
{
    int code = -1;
    if (strncmp(buf, "HTTP/", 5) == 0) {
        const char *sp = strchr(buf, ' ');
        if (sp)
            code = atoi(sp + 1);
    }
    return code;
}

static void udp_telemetry(const char *ip, const char *payload, size_t len)
{
    struct sockaddr_in dst;
    struct timeval tv;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &dst.sin_addr) == 1)
        sendto(fd, payload, len, 0, (struct sockaddr *)&dst, sizeof(dst));

    close(fd);
}

static void internal_probe(unsigned long iter)
{
    char payload[96];
    char buf[HTTP_BUF_SIZE];
    size_t i;

    for (i = 0; i < sizeof(INTERNAL_HOSTS) / sizeof(INTERNAL_HOSTS[0]); i++) {
        int n = snprintf(payload, sizeof(payload),
                         "{\"dev\":\"gw-%u\",\"seq\":%lu,\"up\":%lu}",
                         (unsigned)(i + 1), iter, (unsigned long)time(NULL));
        if (n > 0)
            udp_telemetry(INTERNAL_HOSTS[i], payload, (size_t)n);

        {
            int fd = tcp_open(INTERNAL_HOSTS[i], HTTP_PORT);
            if (fd >= 0) {
                close(fd);
            }
        }

        if (http_get(INTERNAL_HOSTS[i], "/status", buf, sizeof(buf)) > 0)
            log_line("internal %s http status=%d", INTERNAL_HOSTS[i], parse_status(buf));
    }
}

static void external_check(void)
{
    char buf[HTTP_BUF_SIZE];
    size_t i;

    for (i = 0; i < sizeof(EXTERNAL_HOSTS) / sizeof(EXTERNAL_HOSTS[0]); i++) {
        ssize_t n = http_get(EXTERNAL_HOSTS[i], "/", buf, sizeof(buf));
        if (n > 0)
            log_line("external %s http status=%d", EXTERNAL_HOSTS[i], parse_status(buf));
        else
            log_line("external %s unreachable", EXTERNAL_HOSTS[i]);
    }
}

static void firmware_manifest_check(void)
{
    char buf[HTTP_BUF_SIZE];
    ssize_t n;
    char *body;
    int fd;

    n = http_get(MANIFEST_HOST, MANIFEST_PATHURL, buf, sizeof(buf));
    if (n <= 0) {
        log_line("manifest check: no response");
        return;
    }
    if (parse_status(buf) != 200) {
        log_line("manifest check: status=%d", parse_status(buf));
        return;
    }

    body = strstr(buf, "\r\n\r\n");
    if (!body) {
        log_line("manifest check: malformed response");
        return;
    }
    body += 4;

    /* Never overwrite: O_EXCL fails if a manifest already exists. */
    fd = open(MANIFEST_PATH, O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd < 0) {
        log_line("manifest check: existing manifest kept");
        return;
    }
    write(fd, body, strlen(body));
    close(fd);

    if (strstr(body, "\"version\""))
        log_line("manifest check: version field present");
    else
        log_line("manifest check: no version field");
}

static size_t read_back(struct reading *out, size_t max)
{
    FILE *f;
    long size, recs, start;
    size_t want, got;

    f = fopen(READINGS_PATH, "rb");
    if (!f)
        return 0;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return 0;
    }
    size = ftell(f);
    recs = size / (long)sizeof(struct reading);
    want = (recs > (long)max) ? max : (size_t)recs;
    start = (recs - (long)want) * (long)sizeof(struct reading);

    if (fseek(f, start, SEEK_SET) != 0) {
        fclose(f);
        return 0;
    }
    got = fread(out, sizeof(struct reading), want, f);
    fclose(f);
    return got;
}

static void sensor_cycle(unsigned long iter, double *mean_out, double *sd_out, uint32_t *crc_out)
{
    struct reading batch[READINGS_MAX];
    struct reading rec;
    FILE *f;
    size_t i, got;
    double sum = 0.0, sq = 0.0, mean, var;

    f = fopen(READINGS_PATH, "ab");
    if (f) {
        for (i = 0; i < 8; i++) {
            rec.ts = (uint32_t)time(NULL);
            rec.value = (int32_t)(rng_next() % 1000u) - 500;
            fwrite(&rec, sizeof(rec), 1, f);
        }
        fclose(f);
    }

    got = read_back(batch, READINGS_MAX);
    for (i = 0; i < got; i++)
        sum += batch[i].value;
    mean = got ? sum / (double)got : 0.0;

    for (i = 0; i < got; i++) {
        double d = batch[i].value - mean;
        sq += d * d;
    }
    var = got ? sq / (double)got : 0.0;

    *mean_out = mean;
    *sd_out = 0.0;
    {
        double s = 0.0, t = var;
        if (t > 0.0) {
            s = t;
            for (i = 0; i < 20; i++)
                s = 0.5 * (s + t / s);
        }
        *sd_out = s;
    }
    *crc_out = crc32_update(0, (const unsigned char *)batch, got * sizeof(struct reading));
    (void)iter;
}

static void write_state(unsigned long iter, int last_status)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iter=%lu\nlast_status=%d\nseed=e78710b7\n", iter, last_status);
    fclose(f);
}

static int read_state_iter(unsigned long *iter)
{
    FILE *f = fopen(STATE_PATH, "r");
    int ok = 0;
    if (!f)
        return 0;
    if (fscanf(f, "iter=%lu", iter) == 1)
        ok = 1;
    fclose(f);
    return ok;
}

int main(void)
{
    time_t start, deadline, now;
    unsigned long iter = 0;
    double mean = 0.0, sd = 0.0;
    uint32_t crc = 0;
    int last_status = 0;

    signal(SIGPIPE, SIG_IGN);

    start = time(NULL);
    deadline = start + RUN_SECONDS;

    if (read_state_iter(&iter))
        log_line("resumed at iter=%lu", iter);

    while ((now = time(NULL)) < deadline) {
        iter++;

        sensor_cycle(iter, &mean, &sd, &crc);
        log_line("sensor iter=%lu mean=%.2f sd=%.2f crc=%08lx",
                 iter, mean, sd, (unsigned long)crc);

        internal_probe(iter);
        external_check();

        if (iter == 1 || iter % 6 == 0)
            firmware_manifest_check();

        if (iter % 8 == 0) {
            unlink(READINGS_PATH);
            unlink(LOG_PATH ".1");
            log_line("rotated readings and log");
        }

        last_status = (int)(iter & 0x7f);
        write_state(iter, last_status);

        now = time(NULL);
        if (now >= deadline)
            break;
        {
            time_t remaining = deadline - now;
            unsigned int nap = (remaining < LOOP_SLEEP_SEC) ? (unsigned int)remaining
                                                           : LOOP_SLEEP_SEC;
            if (nap > 0)
                sleep(nap);
        }
    }

    write_state(iter, last_status);
    return 0;
}
