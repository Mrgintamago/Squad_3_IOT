#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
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

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    5
#define IO_TIMEOUT_SEC    2
#define VARIATION_SEED    0x53f3065fU
#define SAMPLE_COUNT      64
#define MAX_KEYS          32
#define KEY_LEN           64
#define VAL_LEN           128

#define CONF_PATH         "/tmp/iot_sync.conf"
#define CONF_TMP_PATH     "/tmp/iot_sync.conf.tmp"
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_ROTATE_PATH   "/tmp/iot_telemetry.log.1"
#define LOG_ROTATE_BYTES  (16 * 1024)
#define STATE_PATH        "/tmp/iot_state.bin"

#define DEVICE_ID         "ow-node-01"
#define TELEMETRY_PORT    "9999"
#define HTTP_PORT         "80"
#define CONFIG_SERVER     "172.50.0.1"
#define TCP_PROBE_IP      "172.50.0.2"
#define ROUTER_IP         "192.168.1.1"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    char key[KEY_LEN];
    char val[VAL_LEN];
} kv_t;

typedef struct {
    kv_t items[MAX_KEYS];
    int count;
} conf_t;

struct state_rec {
    uint32_t magic;
    uint32_t iter;
    uint32_t log_lines;
    uint32_t cksum;
    double mean;
};

/* ---------- networking helpers ---------- */

static void set_io_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_ip(const char *ip, const char *port, int socktype)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = socktype;
    if (getaddrinfo(ip, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai != NULL && fd < 0; ai = ai->ai_next) {
        int s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        int rc, flags;

        if (s < 0)
            continue;

        if (socktype == SOCK_DGRAM) {
            if (connect(s, ai->ai_addr, ai->ai_addrlen) == 0) {
                set_io_timeouts(s);
                fd = s;
            } else {
                close(s);
            }
            continue;
        }

        /* Non-blocking connect with a bounded wait. */
        flags = fcntl(s, F_GETFL, 0);
        fcntl(s, F_SETFL, flags | O_NONBLOCK);
        rc = connect(s, ai->ai_addr, ai->ai_addrlen);
        if (rc < 0 && errno == EINPROGRESS) {
            fd_set wfds;
            struct timeval tv;
            int err = 0;
            socklen_t len = sizeof err;

            FD_ZERO(&wfds);
            FD_SET(s, &wfds);
            tv.tv_sec = IO_TIMEOUT_SEC;
            tv.tv_usec = 0;
            if (select(s + 1, NULL, &wfds, NULL, &tv) > 0 &&
                getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &len) == 0 &&
                err == 0)
                rc = 0;
        }

        if (rc == 0) {
            fcntl(s, F_SETFL, flags);
            set_io_timeouts(s);
            fd = s;
        } else {
            close(s);
        }
    }

    freeaddrinfo(res);
    return fd;
}

static int resolve_ipv4(const char *name, char *out, size_t outlen)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(name, NULL, &hints, &res) != 0 || res == NULL)
        return -1;

    sin = (struct sockaddr_in *)res->ai_addr;
    inet_ntop(AF_INET, &sin->sin_addr, out, (socklen_t)outlen);
    freeaddrinfo(res);
    return 0;
}

static long http_get(const char *ip, const char *host, const char *path,
                     char *buf, size_t buflen)
{
    char req[512];
    size_t total = 0;
    ssize_t n;
    int fd;

    if (buflen == 0)
        return -1;
    buf[0] = '\0';

    fd = connect_ip(ip, HTTP_PORT, SOCK_STREAM);
    if (fd < 0)
        return -1;

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-sync/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);

    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    while (total + 1 < buflen &&
           (n = recv(fd, buf + total, buflen - total - 1, 0)) > 0)
        total += (size_t)n;

    buf[total] = '\0';
    close(fd);
    return (long)total;
}

static void udp_send(const char *ip, const char *port, const char *msg)
{
    int fd = connect_ip(ip, port, SOCK_DGRAM);
    if (fd < 0)
        return;
    send(fd, msg, strlen(msg), 0);
    close(fd);
}

static void tcp_probe(const char *ip, const char *port)
{
    int fd = connect_ip(ip, port, SOCK_STREAM);
    if (fd >= 0)
        close(fd);
}

/* ---------- configuration file ---------- */

static void conf_set(conf_t *c, const char *k, const char *v)
{
    int i;

    for (i = 0; i < c->count; i++) {
        if (strcmp(c->items[i].key, k) == 0) {
            snprintf(c->items[i].val, VAL_LEN, "%s", v);
            return;
        }
    }
    if (c->count < MAX_KEYS) {
        snprintf(c->items[c->count].key, KEY_LEN, "%s", k);
        snprintf(c->items[c->count].val, VAL_LEN, "%s", v);
        c->count++;
    }
}

static void conf_parse_line(conf_t *c, char *line)
{
    char *eq;
    size_t n = strlen(line);

    while (n > 0 && (line[n - 1] == '\r' || line[n - 1] == '\n'))
        line[--n] = '\0';

    if (line[0] == '#' || line[0] == '\0')
        return;

    eq = strchr(line, '=');
    if (eq == NULL)
        return;

    *eq = '\0';
    conf_set(c, line, eq + 1);
}

static void conf_parse_buffer(conf_t *c, char *buf)
{
    char *line = buf;

    while (line != NULL && *line != '\0') {
        char *nl = strchr(line, '\n');
        if (nl != NULL)
            *nl = '\0';
        conf_parse_line(c, line);
        line = (nl != NULL) ? nl + 1 : NULL;
    }
}

static void conf_load(const char *path, conf_t *c)
{
    char line[256];
    FILE *f = fopen(path, "r");

    if (f == NULL)
        return;
    while (fgets(line, sizeof line, f) != NULL)
        conf_parse_line(c, line);
    fclose(f);
}

static int conf_save(const conf_t *c)
{
    FILE *f = fopen(CONF_TMP_PATH, "w");
    int i;

    if (f == NULL)
        return -1;
    for (i = 0; i < c->count; i++)
        fprintf(f, "%s=%s\n", c->items[i].key, c->items[i].val);
    if (fclose(f) != 0)
        return -1;
    return rename(CONF_TMP_PATH, CONF_PATH);
}

static void now_string(char *out, size_t len)
{
    time_t t = time(NULL);
    struct tm tmv;

    gmtime_r(&t, &tmv);
    strftime(out, len, "%Y-%m-%dT%H:%M:%SZ", &tmv);
}

static void sync_config(unsigned iter)
{
    conf_t conf;
    char resp[2048];
    char stamp[32], num[16];
    char *body;
    long n;

    memset(&conf, 0, sizeof conf);
    conf_load(CONF_PATH, &conf);
    if (conf.count == 0) {
        conf_set(&conf, "device_id", DEVICE_ID);
        conf_set(&conf, "telemetry_interval", "5");
        conf_set(&conf, "log_level", "info");
    }

    n = http_get(CONFIG_SERVER, CONFIG_SERVER, "/device/config",
                 resp, sizeof resp);
    if (n > 0 && (body = strstr(resp, "\r\n\r\n")) != NULL)
        conf_parse_buffer(&conf, body + 4);

    now_string(stamp, sizeof stamp);
    snprintf(num, sizeof num, "%u", iter);
    conf_set(&conf, "last_sync", stamp);
    conf_set(&conf, "sync_count", num);
    conf_save(&conf);
}

/* ---------- CPU work ---------- */

static uint32_t fletcher32(const uint16_t *data, size_t n)
{
    uint32_t s1 = 0, s2 = 0;
    size_t i;

    for (i = 0; i < n; i++) {
        s1 = (s1 + data[i]) % 65535u;
        s2 = (s2 + s1) % 65535u;
    }
    return (s2 << 16) | s1;
}

static void cpu_work(uint32_t *lcg, double *mean_out, double *var_out,
                     uint32_t *cks_out)
{
    char csv[SAMPLE_COUNT * 8];
    uint16_t raw[SAMPLE_COUNT];
    double vals[SAMPLE_COUNT];
    double sum = 0.0, sq = 0.0, mean, var;
    char *p = csv;
    char *end;
    size_t i;

    /* Generate readings and format them as CSV. */
    for (i = 0; i < SAMPLE_COUNT; i++) {
        *lcg = *lcg * 1103515245u + 12345u;
        raw[i] = (uint16_t)((*lcg >> 16) & 0x3FFu);
        p += snprintf(p, (size_t)(csv + sizeof csv - p), "%s%.1f",
                      i ? "," : "", raw[i] / 10.0);
    }

    /* Parse them back and compute statistics. */
    p = csv;
    for (i = 0; i < SAMPLE_COUNT; i++) {
        vals[i] = strtod(p, &end);
        p = (*end == ',') ? end + 1 : end;
        sum += vals[i];
    }
    mean = sum / SAMPLE_COUNT;
    for (i = 0; i < SAMPLE_COUNT; i++)
        sq += (vals[i] - mean) * (vals[i] - mean);
    var = sq / SAMPLE_COUNT;

    *mean_out = mean;
    *var_out = var;
    *cks_out = fletcher32(raw, SAMPLE_COUNT);
}

/* ---------- disk work ---------- */

static void disk_work(unsigned iter, double mean, double var, uint32_t cks)
{
    struct state_rec rec, back;
    struct stat st;
    char stamp[32];
    char line[256];
    FILE *f;
    int lines = 0;

    now_string(stamp, sizeof stamp);
    f = fopen(LOG_PATH, "a");
    if (f != NULL) {
        fprintf(f, "%s iter=%u mean=%.3f var=%.3f cksum=%08lx\n",
                stamp, iter, mean, var, (unsigned long)cks);
        fclose(f);
    }

    /* Rotate the log once it grows past the limit. */
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_ROTATE_PATH);
        rename(LOG_PATH, LOG_ROTATE_PATH);
    }

    /* Read the log back and count its lines. */
    f = fopen(LOG_PATH, "r");
    if (f != NULL) {
        while (fgets(line, sizeof line, f) != NULL)
            lines++;
        fclose(f);
    }

    /* Write and verify a small binary state file. */
    rec.magic = 0x49544f31u;
    rec.iter = iter;
    rec.log_lines = (uint32_t)lines;
    rec.cksum = cks;
    rec.mean = mean;

    f = fopen(STATE_PATH, "wb");
    if (f != NULL) {
        fwrite(&rec, sizeof rec, 1, f);
        fclose(f);
    }

    f = fopen(STATE_PATH, "rb");
    if (f != NULL) {
        if (fread(&back, sizeof back, 1, f) != 1 ||
            back.magic != rec.magic || back.iter != rec.iter) {
            fclose(f);
            remove(STATE_PATH);
        } else {
            fclose(f);
        }
    }

    if (iter % 7 == 0)
        remove(LOG_ROTATE_PATH);
}

/* ---------- network work ---------- */

static void net_work(unsigned iter, double mean, uint32_t cks)
{
    char msg[128];
    char resolved[INET_ADDRSTRLEN];
    char resp[512];
    const char *ext;
    size_t i;

    snprintf(msg, sizeof msg, "dev=%s seq=%u mean=%.3f cksum=%08lx\n",
             DEVICE_ID, iter, mean, (unsigned long)cks);

    /* Telemetry datagrams to the internal addresses. */
    for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++)
        udp_send(internal_hosts[i], TELEMETRY_PORT, msg);

    /* TCP connection attempt and HTTP request to internal hosts. */
    tcp_probe(TCP_PROBE_IP, HTTP_PORT);
    http_get(ROUTER_IP, ROUTER_IP, "/", resp, sizeof resp);

    /* DNS lookup, then HTTP GET, rotating through the external hosts. */
    ext = external_hosts[iter % (sizeof external_hosts / sizeof external_hosts[0])];
    if (resolve_ipv4(ext, resolved, sizeof resolved) == 0)
        http_get(resolved, ext, "/", resp, sizeof resp);
}

/* ---------- main ---------- */

int main(void)
{
    time_t start = time(NULL);
    uint32_t lcg = VARIATION_SEED;
    unsigned iter = 0;

    signal(SIGPIPE, SIG_IGN);

    for (;;) {
        double mean = 0.0, var = 0.0;
        uint32_t cks = 0;
        long remain;

        if (difftime(time(NULL), start) >= RUN_SECONDS)
            break;

        iter++;
        cpu_work(&lcg, &mean, &var, &cks);
        disk_work(iter, mean, var, cks);
        net_work(iter, mean, cks);
        sync_config(iter);

        remain = RUN_SECONDS - (long)difftime(time(NULL), start);
        if (remain <= 0)
            break;
        sleep(remain < LOOP_SLEEP_SEC ? (unsigned)remain : LOOP_SLEEP_SEC);
    }

    return 0;
}
