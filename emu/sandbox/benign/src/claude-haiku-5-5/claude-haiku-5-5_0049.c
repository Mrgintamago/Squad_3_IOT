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

#define RUN_SECONDS      120
#define IO_TIMEOUT_SEC   2
#define CONN_TIMEOUT_SEC 2
#define HTTP_PORT        80
#define TELEMETRY_PORT   8125
#define PROBE_PORT       8080
#define CONFIG_PATH      "/tmp/telemetry_sync.conf"
#define LOG_PATH         "/tmp/telemetry.log"
#define STATE_PATH       "/tmp/telemetry_state.bin"
#define SCRATCH_FMT      "/tmp/telemetry_scratch_%u.dat"
#define SEED_STR         "60da79154d57"
#define LOG_ROTATE_BYTES 8192
#define READINGS         64
#define MAX_KV           32
#define RESP_BUF         2048
#define STATE_MAGIC      0x54454C45u

typedef struct {
    char key[32];
    char val[96];
} kv_t;

typedef struct {
    uint32_t magic;
    uint32_t iter;
    uint32_t crc;
    uint32_t count;
    long last_run;
} state_t;

static uint64_t rng_state = 1;
static kv_t kv[MAX_KV];
static int kv_count;

static const char *ext_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static uint64_t seed_from_string(const char *s)
{
    uint64_t h = 1469598103934665603ULL;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 1099511628211ULL;
    }
    return h ? h : 1;
}

static uint32_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    return ~crc;
}

static void set_io_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_with_timeout(int fd, const struct sockaddr *sa, socklen_t len)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc = -1;
    int err = 0;
    socklen_t el = sizeof err;
    fd_set wset;
    struct timeval tv;

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, sa, len);
    if (rc != 0 && errno == EINPROGRESS) {
        tv.tv_sec = CONN_TIMEOUT_SEC;
        tv.tv_usec = 0;
        FD_ZERO(&wset);
        FD_SET(fd, &wset);
        if (select(fd + 1, NULL, &wset, NULL, &tv) == 1) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return rc == 0 ? 0 : -1;
}

static int tcp_dial(const char *host, int port)
{
    struct addrinfo hints, *res, *p;
    char portstr[8];
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(portstr, sizeof portstr, "%d", port);

    if (getaddrinfo(host, portstr, &hints, &res) != 0)
        return -1;

    for (p = res; p; p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0)
            continue;
        if (connect_with_timeout(fd, p->ai_addr, p->ai_addrlen) == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);

    if (fd >= 0)
        set_io_timeouts(fd);
    return fd;
}

static long http_get(const char *host, const char *path, char *out, size_t outlen)
{
    char req[512];
    long total = 0;
    ssize_t r;
    int n, fd;

    fd = tcp_dial(host, HTTP_PORT);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.2\r\nConnection: close\r\n\r\n",
                 path, host);
    if (n < 0 || (size_t)n >= sizeof req || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    while (total < (long)outlen - 1) {
        r = recv(fd, out + total, outlen - 1 - (size_t)total, 0);
        if (r <= 0)
            break;
        total += (long)r;
    }
    out[total] = '\0';
    close(fd);
    return total;
}

static void udp_send(const char *ip, const char *payload)
{
    struct sockaddr_in dst;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    set_io_timeouts(fd);

    memset(&dst, 0, sizeof dst);
    dst.sin_family = AF_INET;
    dst.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &dst.sin_addr) == 1)
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&dst, sizeof dst);
    close(fd);
}

static void tcp_probe(const char *ip, int port)
{
    int fd = tcp_dial(ip, port);
    if (fd >= 0)
        close(fd);
}

static void kv_set(const char *k, const char *v)
{
    int i;

    for (i = 0; i < kv_count; i++) {
        if (strcmp(kv[i].key, k) == 0) {
            snprintf(kv[i].val, sizeof kv[i].val, "%s", v);
            return;
        }
    }
    if (kv_count < MAX_KV) {
        snprintf(kv[kv_count].key, sizeof kv[kv_count].key, "%s", k);
        snprintf(kv[kv_count].val, sizeof kv[kv_count].val, "%s", v);
        kv_count++;
    }
}

static void kv_parse(const char *text)
{
    char *dup = strdup(text);
    char *save = NULL;
    char *line;
    char *eq;

    if (!dup)
        return;
    for (line = strtok_r(dup, "\r\n", &save); line; line = strtok_r(NULL, "\r\n", &save)) {
        eq = strchr(line, '=');
        if (!eq || eq == line)
            continue;
        *eq = '\0';
        kv_set(line, eq + 1);
    }
    free(dup);
}

static void sync_config(uint32_t iter)
{
    char buf[1024];
    char resp[RESP_BUF];
    char num[32];
    char tmp[64];
    char *body;
    FILE *f;
    size_t n;
    long got;
    int i;

    kv_count = 0;
    f = fopen(CONFIG_PATH, "r");
    if (f) {
        n = fread(buf, 1, sizeof buf - 1, f);
        buf[n] = '\0';
        fclose(f);
        kv_parse(buf);
    }
    if (kv_count == 0) {
        kv_set("interval", "5");
        kv_set("mode", "telemetry");
    }

    got = http_get("192.168.1.1", "/config", resp, sizeof resp);
    if (got > 0 && (body = strstr(resp, "\r\n\r\n")) != NULL)
        kv_parse(body + 4);

    snprintf(num, sizeof num, "%ld", (long)time(NULL));
    kv_set("last_sync", num);
    snprintf(num, sizeof num, "%u", (unsigned)iter);
    kv_set("sequence", num);

    snprintf(tmp, sizeof tmp, "%s.tmp", CONFIG_PATH);
    f = fopen(tmp, "w");
    if (!f)
        return;
    for (i = 0; i < kv_count; i++)
        fprintf(f, "%s=%s\n", kv[i].key, kv[i].val);
    fclose(f);
    rename(tmp, CONFIG_PATH);
}

static void sensor_work(uint32_t iter, char *payload, size_t plen, state_t *st)
{
    uint32_t raw[READINGS];
    uint32_t mn, mx;
    double sum = 0.0, sq = 0.0, mean, var;
    int i;

    for (i = 0; i < READINGS; i++) {
        raw[i] = 1800u + rng_next() % 1200u;
        sum += raw[i];
        sq += (double)raw[i] * (double)raw[i];
    }
    mn = mx = raw[0];
    for (i = 1; i < READINGS; i++) {
        if (raw[i] < mn) mn = raw[i];
        if (raw[i] > mx) mx = raw[i];
    }
    mean = sum / READINGS;
    var = sq / READINGS - mean * mean;

    st->crc = crc32_buf((const unsigned char *)raw, sizeof raw);
    st->iter = iter;

    snprintf(payload, plen,
             "dev=gw-%06x seq=%u mean=%.2f min=%.2f max=%.2f var=%.2f crc=%08x",
             (unsigned)(rng_state & 0xFFFFFFu), (unsigned)iter,
             mean / 100.0, mn / 100.0, mx / 100.0, var / 10000.0, (unsigned)st->crc);
}

static void append_log(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");

    if (!f)
        return;
    fprintf(f, "%ld %s\n", (long)time(NULL), line);
    fclose(f);
}

static void rotate_log(void)
{
    struct stat sb;
    char rot[64];

    if (stat(LOG_PATH, &sb) == 0 && sb.st_size > LOG_ROTATE_BYTES) {
        snprintf(rot, sizeof rot, "%s.1", LOG_PATH);
        rename(LOG_PATH, rot);
    }
}

static void save_state(const state_t *st)
{
    FILE *f = fopen(STATE_PATH, "wb");

    if (!f)
        return;
    fwrite(st, sizeof *st, 1, f);
    fclose(f);
}

static int load_state(state_t *st)
{
    FILE *f = fopen(STATE_PATH, "rb");
    int ok;

    if (!f)
        return 0;
    ok = fread(st, sizeof *st, 1, f) == 1 && st->magic == STATE_MAGIC;
    fclose(f);
    return ok;
}

static void scratch_roundtrip(uint32_t iter, const char *payload)
{
    char path[64];
    char back[256];
    FILE *f;
    size_t n;

    snprintf(path, sizeof path, SCRATCH_FMT, (unsigned)iter);
    f = fopen(path, "w");
    if (!f)
        return;
    fputs(payload, f);
    fclose(f);

    f = fopen(path, "r");
    if (f) {
        n = fread(back, 1, sizeof back - 1, f);
        back[n] = '\0';
        fclose(f);
        if (strcmp(back, payload) == 0)
            append_log("scratch-verified");
    }

    if (iter > 1 && iter % 3 == 0) {
        snprintf(path, sizeof path, SCRATCH_FMT, (unsigned)(iter - 1));
        unlink(path);
    }
}

static void external_lookups(void)
{
    char resp[RESP_BUF];
    int i;

    for (i = 0; i < (int)(sizeof ext_hosts / sizeof ext_hosts[0]); i++)
        http_get(ext_hosts[i], "/", resp, sizeof resp);
}

int main(void)
{
    time_t start = time(NULL);
    state_t st;
    uint32_t iter = 0;
    char payload[256];
    char resp[RESP_BUF];
    long pause, remain;

    rng_state = seed_from_string(SEED_STR);

    memset(&st, 0, sizeof st);
    st.magic = STATE_MAGIC;
    if (load_state(&st))
        iter = st.iter;

    while ((long)(time(NULL) - start) < RUN_SECONDS) {
        iter++;

        rotate_log();
        sync_config(iter);

        sensor_work(iter, payload, sizeof payload, &st);
        st.count++;
        st.last_run = (long)time(NULL);
        save_state(&st);
        append_log(payload);
        scratch_roundtrip(iter, payload);

        udp_send("172.50.0.1", payload);
        tcp_probe("172.50.0.2", PROBE_PORT);
        http_get("192.168.1.1", "/status", resp, sizeof resp);

        external_lookups();

        remain = RUN_SECONDS - (long)(time(NULL) - start);
        if (remain <= 0)
            break;
        pause = 3 + (long)(rng_next() % 5u);
        if (pause > remain)
            pause = remain;
        sleep((unsigned)pause);
    }

    return 0;
}
