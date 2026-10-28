#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>

#define RUN_SECONDS      120
#define CONN_TIMEOUT_SEC 2
#define CONF_PATH        "/tmp/iot_sync.conf"
#define STATE_PATH       "/tmp/iot_state.dat"
#define LOG_DIR          "/tmp/iot_logs"
#define LOG_PATH         "/tmp/iot_logs/readings.log"
#define LOG_ROT_PATH     "/tmp/iot_logs/readings.log.1"
#define LOG_ROTATE_BYTES 4096
#define TELEMETRY_PORT   9000
#define SYNC_PORT        8080
#define HTTP_PORT        80
#define SAMPLE_COUNT     32
#define CONF_MAX_KEYS   16
#define CONF_LINE_MAX   128

static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    char key[32];
    char val[CONF_LINE_MAX];
} conf_entry;

typedef struct {
    conf_entry e[CONF_MAX_KEYS];
    int n;
} conf_t;

typedef struct {
    unsigned long iter;
    unsigned int crc;
} state_t;

typedef struct {
    double mean;
    double var;
    unsigned int crc;
} stats_t;

static long remaining_secs(time_t start)
{
    long el = (long)(time(NULL) - start);
    return el >= RUN_SECONDS ? 0 : RUN_SECONDS - el;
}

/* ---------- checksum and CPU work ---------- */

static unsigned int checksum_adler(const unsigned char *d, size_t n)
{
    unsigned int a = 1, b = 0;
    size_t i;
    for (i = 0; i < n; i++) {
        a = (a + d[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

static void cpu_work(unsigned long seed, stats_t *st)
{
    double samples[SAMPLE_COUNT];
    double sum = 0.0, sq = 0.0;
    char buf[SAMPLE_COUNT * 16];
    size_t off = 0;
    unsigned long x = seed * 2654435761UL + 12345UL;
    int i;

    for (i = 0; i < SAMPLE_COUNT; i++) {
        x = x * 1103515245UL + 12345UL;
        samples[i] = (double)((x >> 8) & 0xFFFF) / 65535.0 * 100.0;
        sum += samples[i];
    }
    st->mean = sum / SAMPLE_COUNT;

    for (i = 0; i < SAMPLE_COUNT; i++) {
        double d = samples[i] - st->mean;
        sq += d * d;
    }
    st->var = sq / SAMPLE_COUNT;

    for (i = 0; i < SAMPLE_COUNT; i++) {
        int w = snprintf(buf + off, sizeof(buf) - off, "%.2f,", samples[i]);
        if (w < 0 || (size_t)w >= sizeof(buf) - off)
            break;
        off += (size_t)w;
    }
    st->crc = checksum_adler((const unsigned char *)buf, off);
}

/* ---------- log and state files under /tmp ---------- */

static void log_append(const char *line)
{
    struct stat sb;
    FILE *f;

    if (stat(LOG_PATH, &sb) == 0 && sb.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_ROT_PATH);

    f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%s\n", line);
    fclose(f);
}

static void log_event(unsigned long iter, const char *stage, const char *detail)
{
    char line[256];
    snprintf(line, sizeof(line), "%s iter=%lu t=%ld %s",
             stage, iter, (long)time(NULL), detail);
    log_append(line);
}

static unsigned int log_tail_checksum(void)
{
    FILE *f;
    unsigned char buf[512];
    size_t n = 0;
    long sz, off;

    f = fopen(LOG_PATH, "r");
    if (!f)
        return 0;
    if (fseek(f, 0, SEEK_END) == 0) {
        sz = ftell(f);
        off = (sz > (long)sizeof(buf)) ? sz - (long)sizeof(buf) : 0;
        if (fseek(f, off, SEEK_SET) == 0)
            n = fread(buf, 1, sizeof(buf), f);
    }
    fclose(f);
    return checksum_adler(buf, n);
}

static void state_load(state_t *s)
{
    FILE *f;
    s->iter = 0;
    s->crc = 0;
    f = fopen(STATE_PATH, "r");
    if (!f)
        return;
    (void)fscanf(f, "%lu %u", &s->iter, &s->crc);
    fclose(f);
}

static void state_save(const state_t *s)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "%lu %u\n", s->iter, s->crc);
    fclose(f);
}

/* ---------- configuration file ---------- */

static const char *conf_get(const conf_t *c, const char *k)
{
    int i;
    for (i = 0; i < c->n; i++)
        if (strcmp(c->e[i].key, k) == 0)
            return c->e[i].val;
    return NULL;
}

static void conf_set(conf_t *c, const char *k, const char *v)
{
    int i;
    for (i = 0; i < c->n; i++) {
        if (strcmp(c->e[i].key, k) == 0) {
            snprintf(c->e[i].val, CONF_LINE_MAX, "%s", v);
            return;
        }
    }
    if (c->n < CONF_MAX_KEYS) {
        snprintf(c->e[c->n].key, sizeof(c->e[0].key), "%s", k);
        snprintf(c->e[c->n].val, CONF_LINE_MAX, "%s", v);
        c->n++;
    }
}

static void conf_load(conf_t *c)
{
    FILE *f;
    char line[CONF_LINE_MAX];
    char *eq, *nl;

    c->n = 0;
    f = fopen(CONF_PATH, "r");
    if (!f)
        return;
    while (fgets(line, sizeof(line), f)) {
        nl = strchr(line, '\n');
        if (nl)
            *nl = '\0';
        if (line[0] == '#' || line[0] == '\0')
            continue;
        eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = '\0';
        conf_set(c, line, eq + 1);
    }
    fclose(f);
}

static int conf_store(const conf_t *c)
{
    char tmp[64];
    FILE *f;
    int i;

    snprintf(tmp, sizeof(tmp), "%s.tmp", CONF_PATH);
    f = fopen(tmp, "w");
    if (!f)
        return -1;
    fprintf(f, "# device sync config\n");
    for (i = 0; i < c->n; i++)
        fprintf(f, "%s=%s\n", c->e[i].key, c->e[i].val);
    if (fclose(f) != 0)
        return -1;
    return rename(tmp, CONF_PATH);
}

/* ---------- sockets and HTTP ---------- */

static void set_io_timeouts(int fd, int sec)
{
    struct timeval tv;
    tv.tv_sec = sec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static int connect_timeout(const char *ip, int port, int timeout_sec)
{
    struct sockaddr_in addr;
    int fd, flags, rc, err;
    socklen_t len = sizeof(err);
    fd_set wfds;
    struct timeval tv;

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    if (inet_pton(AF_INET, ip, &addr.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }
        err = 0;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    set_io_timeouts(fd, timeout_sec);
    return fd;
}

static int send_all(int fd, const char *buf, size_t len)
{
    size_t off = 0;
    while (off < len) {
        ssize_t n = send(fd, buf + off, len - off, 0);
        if (n <= 0)
            return -1;
        off += (size_t)n;
    }
    return 0;
}

/* Returns the HTTP status code, or -1 on any failure. */
static int http_request(const char *ip, int port, const char *method,
                        const char *host, const char *path,
                        const char *body, size_t body_len)
{
    char req[1024];
    char resp[512];
    int fd, n, hl, status = -1;
    size_t total = 0;

    fd = connect_timeout(ip, port, CONN_TIMEOUT_SEC);
    if (fd < 0)
        return -1;

    hl = snprintf(req, sizeof(req),
                  "%s %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-sync/1.2\r\n"
                  "Connection: close\r\nContent-Length: %lu\r\n\r\n",
                  method, path, host, (unsigned long)body_len);
    if (hl < 0 || (size_t)hl >= sizeof(req)) {
        close(fd);
        return -1;
    }
    if (send_all(fd, req, (size_t)hl) != 0) {
        close(fd);
        return -1;
    }
    if (body_len > 0 && send_all(fd, body, body_len) != 0) {
        close(fd);
        return -1;
    }

    memset(resp, 0, sizeof(resp));
    while (total < sizeof(resp) - 1) {
        n = (int)recv(fd, resp + total, sizeof(resp) - 1 - total, 0);
        if (n <= 0)
            break;
        total += (size_t)n;
    }
    close(fd);

    if (total >= 12 && strncmp(resp, "HTTP/", 5) == 0) {
        char *sp = strchr(resp, ' ');
        if (sp)
            status = atoi(sp + 1);
    }
    return status;
}

static void udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in addr;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &addr.sin_addr) == 1)
        sendto(fd, payload, strlen(payload), 0,
               (struct sockaddr *)&addr, sizeof(addr));
    close(fd);
}

static int dns_resolve(const char *name, char *out, size_t outlen)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(name, NULL, &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;

    if (!inet_ntop(AF_INET, &((struct sockaddr_in *)res->ai_addr)->sin_addr,
                   out, (socklen_t)outlen)) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

/* ---------- network stages ---------- */

static void network_internal(unsigned long iter)
{
    char payload[128];
    char detail[128];
    int fd, st;

    snprintf(payload, sizeof(payload),
             "dev=gw-0044 seq=%lu type=telemetry\n", iter);
    udp_telemetry("172.50.0.1", payload);
    udp_telemetry("172.50.0.2", payload);

    fd = connect_timeout("172.50.0.1", HTTP_PORT, CONN_TIMEOUT_SEC);
    log_event(iter, "tcp", fd >= 0 ? "172.50.0.1:80 open" : "172.50.0.1:80 closed");
    if (fd >= 0)
        close(fd);

    fd = connect_timeout("172.50.0.2", TELEMETRY_PORT, CONN_TIMEOUT_SEC);
    log_event(iter, "tcp", fd >= 0 ? "172.50.0.2:9000 open" : "172.50.0.2:9000 closed");
    if (fd >= 0)
        close(fd);

    st = http_request("192.168.1.1", HTTP_PORT, "GET", "192.168.1.1", "/status",
                      NULL, 0);
    snprintf(detail, sizeof(detail), "192.168.1.1 /status status=%d", st);
    log_event(iter, "http", detail);
}

static void network_external(unsigned long iter)
{
    char ip[INET_ADDRSTRLEN];
    char detail[160];
    int i, st;

    for (i = 0; i < (int)(sizeof(external_hosts) / sizeof(external_hosts[0])); i++) {
        if (dns_resolve(external_hosts[i], ip, sizeof(ip)) != 0) {
            snprintf(detail, sizeof(detail), "%s resolve=fail", external_hosts[i]);
            log_event(iter, "dns", detail);
            continue;
        }
        st = http_request(ip, HTTP_PORT, "GET", external_hosts[i], "/", NULL, 0);
        snprintf(detail, sizeof(detail), "%s %s status=%d",
                 external_hosts[i], ip, st);
        log_event(iter, "http", detail);
    }
}

static void sync_config(unsigned long iter)
{
    conf_t c;
    const char *v;
    char buf[64];
    char body[1024];
    char line[160];
    FILE *f;
    size_t blen = 0;
    long count = 0;
    int status;

    conf_load(&c);
    if (!conf_get(&c, "device_id"))
        conf_set(&c, "device_id", "gw-0044");
    if (!conf_get(&c, "telemetry_interval"))
        conf_set(&c, "telemetry_interval", "30");

    v = conf_get(&c, "sync_count");
    if (v)
        count = atol(v);
    snprintf(buf, sizeof(buf), "%ld", count + 1);
    conf_set(&c, "sync_count", buf);
    snprintf(buf, sizeof(buf), "%ld", (long)time(NULL));
    conf_set(&c, "last_sync", buf);
    snprintf(buf, sizeof(buf), "%lu", iter);
    conf_set(&c, "sync_seq", buf);

    if (conf_store(&c) != 0) {
        log_event(iter, "sync", "store=fail");
        return;
    }

    f = fopen(CONF_PATH, "r");
    if (f) {
        blen = fread(body, 1, sizeof(body) - 1, f);
        fclose(f);
        body[blen] = '\0';
    }

    status = http_request("192.168.1.1", SYNC_PORT, "POST", "192.168.1.1",
                          "/config", body, blen);
    snprintf(line, sizeof(line), "post=%s status=%d",
             "192.168.1.1:8080/config", status);
    log_event(iter, "sync", line);
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    state_t st;
    stats_t cs;
    unsigned long iter;
    unsigned int tail;
    char line[256];
    long left;

    state_load(&st);
    iter = st.iter;
    mkdir(LOG_DIR, 0755);

    for (;;) {
        left = remaining_secs(start);
        if (left <= 0)
            break;

        iter++;

        cpu_work(iter, &cs);
        snprintf(line, sizeof(line),
                 "cpu iter=%lu mean=%.2f var=%.2f crc=%08x",
                 iter, cs.mean, cs.var, cs.crc);
        log_append(line);
        tail = log_tail_checksum();

        if (remaining_secs(start) > 0)
            network_internal(iter);
        if (iter % 3 == 0 && remaining_secs(start) > 0)
            network_external(iter);
        if (iter % 4 == 0 && remaining_secs(start) > 0)
            sync_config(iter);
        if (iter % 10 == 0)
            remove(LOG_ROT_PATH);

        st.iter = iter;
        st.crc = tail;
        state_save(&st);

        left = remaining_secs(start);
        if (left > 0)
            sleep((unsigned int)(left < 3 ? left : 3));
    }

    st.iter = iter;
    st.crc = log_tail_checksum();
    state_save(&st);
    return 0;
}
