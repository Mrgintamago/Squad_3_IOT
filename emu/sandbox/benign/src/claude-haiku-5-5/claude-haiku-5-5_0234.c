/*
 * gw_poller.c - CoAP-style gateway poller for OpenWrt (musl, C99/POSIX).
 * Polls child devices, samples local readings, keeps a small state file
 * and a rotating log under /tmp. Runs for about 120 seconds, then exits 0.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdarg.h>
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
#define CONNECT_TIMEOUT  2
#define IO_TIMEOUT       2
#define HTTP_BUF_SIZE    512
#define WINDOW_SIZE      16
#define ROTATE_BYTES     2048
#define COAP_PORT        5683
#define TELEMETRY_PORT   9000
#define PROBE_PORT       8080
#define SEED             480646182474ULL

#define STATE_FILE       "/tmp/gw_state.dat"
#define LOG_FILE         "/tmp/gw_gateway.log"
#define READINGS_FILE    "/tmp/gw_readings.csv"

static const char *child_nodes[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *ext_hosts[]   = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    unsigned cycles;
    unsigned coap_ok;
    unsigned tcp_ok;
    unsigned http_ok;
    unsigned dns_ok;
    unsigned last_crc;
} gw_state_t;

static time_t   g_start;
static uint32_t g_rng;

static uint32_t rnd(void)
{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 17;
    g_rng ^= g_rng << 5;
    return g_rng;
}

static long elapsed(void)
{
    return (long)(time(NULL) - g_start);
}

/* ---------- logging and files (all under /tmp) ---------- */

static void rotate_file(const char *path)
{
    char old[160];
    snprintf(old, sizeof old, "%s.1", path);
    remove(old);
    rename(path, old);
}

static void rotate_if_big(const char *path)
{
    struct stat st;
    if (stat(path, &st) == 0 && st.st_size > ROTATE_BYTES)
        rotate_file(path);
}

static void log_line(const char *fmt, ...)
{
    rotate_if_big(LOG_FILE);

    FILE *f = fopen(LOG_FILE, "a");
    if (!f)
        return;

    fprintf(f, "[%ld] ", (long)time(NULL));
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static void state_load(gw_state_t *s)
{
    memset(s, 0, sizeof *s);
    FILE *f = fopen(STATE_FILE, "r");
    if (!f)
        return;
    if (fscanf(f, "cycles=%u coap=%u tcp=%u http=%u dns=%u crc=%u",
               &s->cycles, &s->coap_ok, &s->tcp_ok,
               &s->http_ok, &s->dns_ok, &s->last_crc) != 6)
        memset(s, 0, sizeof *s);
    fclose(f);
}

static int state_save(const gw_state_t *s)
{
    FILE *f = fopen(STATE_FILE ".tmp", "w");
    if (!f)
        return -1;
    fprintf(f, "cycles=%u coap=%u tcp=%u http=%u dns=%u crc=%u\n",
            s->cycles, s->coap_ok, s->tcp_ok,
            s->http_ok, s->dns_ok, s->last_crc);
    if (fclose(f) != 0)
        return -1;
    return rename(STATE_FILE ".tmp", STATE_FILE);
}

/* ---------- CPU work: checksum and statistics ---------- */

static uint16_t crc16(const uint8_t *d, size_t n)
{
    uint16_t c = 0xFFFF;
    for (size_t i = 0; i < n; i++) {
        c ^= (uint16_t)((uint16_t)d[i] << 8);
        for (int b = 0; b < 8; b++)
            c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}

static void window_stats(const double *w, size_t n,
                         double *mean, double *var, double *mn, double *mx)
{
    double sum = 0.0, ss = 0.0;
    *mn = *mx = w[0];
    for (size_t i = 0; i < n; i++) {
        sum += w[i];
        if (w[i] < *mn) *mn = w[i];
        if (w[i] > *mx) *mx = w[i];
    }
    *mean = sum / (double)n;
    for (size_t i = 0; i < n; i++) {
        double d = w[i] - *mean;
        ss += d * d;
    }
    *var = ss / (double)n;
}

static void record_reading(gw_state_t *st, double *win, size_t *wn)
{
    double temp = 18.0 + (rnd() % 1500) / 100.0;
    double hum  = 30.0 + (rnd() % 4000) / 100.0;

    char line[96];
    int n = snprintf(line, sizeof line, "%u,%ld,%.2f,%.2f",
                     st->cycles, (long)time(NULL), temp, hum);
    uint16_t crc = crc16((const uint8_t *)line, (size_t)n);
    st->last_crc = crc;

    FILE *f = fopen(READINGS_FILE, "a");
    if (f) {
        fprintf(f, "%s,%04X\n", line, (unsigned)crc);
        fclose(f);
    }

    if (*wn < WINDOW_SIZE) {
        win[(*wn)++] = temp;
    } else {
        memmove(win, win + 1, (WINDOW_SIZE - 1) * sizeof *win);
        win[WINDOW_SIZE - 1] = temp;
    }
}

static size_t readback_readings(void)
{
    FILE *f = fopen(READINGS_FILE, "r");
    if (!f)
        return 0;

    char line[128];
    size_t ok = 0;
    while (fgets(line, sizeof line, f)) {
        unsigned cyc, crc_rd;
        long ts;
        double t, h;
        if (sscanf(line, "%u,%ld,%lf,%lf,%X", &cyc, &ts, &t, &h, &crc_rd) == 5)
            ok++;
    }
    fclose(f);
    return ok;
}

/* ---------- networking with short timeouts ---------- */

static int wait_writable(int fd, int timeout_sec)
{
    fd_set wf;
    FD_ZERO(&wf);
    FD_SET(fd, &wf);
    struct timeval tv = { timeout_sec, 0 };
    if (select(fd + 1, NULL, &wf, NULL, &tv) <= 0)
        return -1;

    int err = 0;
    socklen_t len = sizeof err;
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0)
        return -1;
    return err == 0 ? 0 : -1;
}

static int tcp_connect(const char *host, uint16_t port)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;
    char portstr[8];

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(portstr, sizeof portstr, "%u", (unsigned)port);

    if (getaddrinfo(host, portstr, &hints, &res) != 0)
        return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;

        int flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);

        int rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
        if (rc == 0 || (rc < 0 && errno == EINPROGRESS &&
                        wait_writable(fd, CONNECT_TIMEOUT) == 0)) {
            fcntl(fd, F_SETFL, flags);
            struct timeval tv = { IO_TIMEOUT, 0 };
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
            setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
            break;
        }
        close(fd);
        fd = -1;
    }

    freeaddrinfo(res);
    return fd;
}

static int tcp_probe(const char *host, uint16_t port)
{
    int fd = tcp_connect(host, port);
    if (fd < 0)
        return 0;
    close(fd);
    return 1;
}

static int dns_lookup(const char *host, char *ipbuf, size_t len)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res)
        return -1;

    struct sockaddr_in *sin = (struct sockaddr_in *)res->ai_addr;
    const char *out = inet_ntop(AF_INET, &sin->sin_addr, ipbuf, (socklen_t)len);
    freeaddrinfo(res);
    return out ? 0 : -1;
}

static int http_get(const char *addr, uint16_t port, const char *host,
                    const char *path, size_t *rx_bytes)
{
    *rx_bytes = 0;
    int fd = tcp_connect(addr, port);
    if (fd < 0)
        return -1;

    char req[256];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: gw-poller/1.0\r\n"
                     "Connection: close\r\n\r\n", path, host);
    if (n <= 0 || (size_t)n >= sizeof req ||
        send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    char buf[HTTP_BUF_SIZE];
    size_t total = 0;
    for (;;) {
        ssize_t r = recv(fd, buf + total, sizeof buf - 1 - total, 0);
        if (r <= 0)
            break;
        total += (size_t)r;
        if (total >= sizeof buf - 1)
            break;
    }
    close(fd);
    buf[total] = '\0';
    *rx_bytes = total;

    int status = -1;
    if (total > 0 && sscanf(buf, "HTTP/%*d.%*d %d", &status) != 1)
        status = -1;
    return status;
}

static ssize_t udp_exchange(const char *ip, uint16_t port,
                            const void *tx, size_t txlen,
                            void *rx, size_t rxcap)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;

    struct timeval tv = { IO_TIMEOUT, 0 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

    ssize_t sent = sendto(fd, tx, txlen, 0, (struct sockaddr *)&sa, sizeof sa);
    ssize_t r = sent;
    if (sent == (ssize_t)txlen && rx && rxcap)
        r = recv(fd, rx, rxcap, 0);

    close(fd);
    return r;
}

/* Minimal CoAP CON GET for /status with a short token. */
static size_t coap_build_get(uint8_t *out, uint16_t msg_id, const char *token)
{
    size_t tl = strlen(token);
    if (tl > 8)
        tl = 8;

    out[0] = (uint8_t)(0x40 | tl);      /* ver 1, type CON, token length */
    out[1] = 0x01;                      /* code 0.01 GET */
    out[2] = (uint8_t)(msg_id >> 8);
    out[3] = (uint8_t)(msg_id & 0xFF);
    memcpy(out + 4, token, tl);

    size_t p = 4 + tl;
    const char *seg = "status";
    size_t sl = strlen(seg);
    out[p++] = (uint8_t)(0xB0 | sl);    /* option 11 (Uri-Path), short length */
    memcpy(out + p, seg, sl);
    p += sl;
    return p;
}

/* ---------- gateway tasks ---------- */

static void poll_children(gw_state_t *st)
{
    uint8_t pkt[32], rx[64];
    size_t count = sizeof child_nodes / sizeof child_nodes[0];

    for (size_t i = 0; i < count; i++) {
        size_t n = coap_build_get(pkt, (uint16_t)(st->cycles * 7 + i), "gw");
        ssize_t r = udp_exchange(child_nodes[i], COAP_PORT, pkt, n, rx, sizeof rx);
        if (r > 0)
            st->coap_ok++;
        log_line("coap status node=%s rx=%ld", child_nodes[i], (long)r);

        char tel[96];
        int tn = snprintf(tel, sizeof tel,
                          "gw-telemetry cycle=%u node=%s crc=%04X",
                          st->cycles, child_nodes[i], st->last_crc);
        if (tn > 0)
            udp_exchange(child_nodes[i], TELEMETRY_PORT, tel, (size_t)tn, NULL, 0);
    }
}

static void probe_internal(gw_state_t *st)
{
    size_t count = sizeof child_nodes / sizeof child_nodes[0];

    for (size_t i = 0; i < count; i++) {
        if (tcp_probe(child_nodes[i], PROBE_PORT))
            st->tcp_ok++;

        size_t bytes = 0;
        int code = http_get(child_nodes[i], 80, child_nodes[i], "/status", &bytes);
        if (code > 0)
            st->http_ok++;
        log_line("internal node=%s http=%d bytes=%lu",
                 child_nodes[i], code, (unsigned long)bytes);
    }
}

static void probe_external(gw_state_t *st)
{
    size_t count = sizeof ext_hosts / sizeof ext_hosts[0];

    for (size_t i = 0; i < count; i++) {
        char ip[INET_ADDRSTRLEN] = "";
        if (dns_lookup(ext_hosts[i], ip, sizeof ip) != 0) {
            log_line("dns failed host=%s", ext_hosts[i]);
            continue;
        }
        st->dns_ok++;

        size_t bytes = 0;
        int code = http_get(ip, 80, ext_hosts[i], "/", &bytes);
        if (code > 0)
            st->http_ok++;
        log_line("external host=%s ip=%s http=%d bytes=%lu",
                 ext_hosts[i], ip, code, (unsigned long)bytes);
    }
}

static void housekeeping(unsigned cycle)
{
    rotate_if_big(READINGS_FILE);

    if (cycle % 6 == 0) {
        char old[160];
        snprintf(old, sizeof old, "%s.1", READINGS_FILE);
        remove(old);
    }
}

int main(void)
{
    g_rng = (uint32_t)(SEED ^ (SEED >> 32));
    if (g_rng == 0)
        g_rng = 1;
    g_start = time(NULL);

    gw_state_t st;
    state_load(&st);
    log_line("gateway start cycles=%u", st.cycles);

    double window[WINDOW_SIZE];
    size_t wn = 0;

    while (elapsed() < RUN_SECONDS) {
        st.cycles++;

        poll_children(&st);
        probe_internal(&st);
        probe_external(&st);
        record_reading(&st, window, &wn);

        if (wn > 0) {
            double mean, var, mn, mx;
            window_stats(window, wn, &mean, &var, &mn, &mx);
            log_line("window n=%lu mean=%.3f var=%.3f min=%.2f max=%.2f",
                     (unsigned long)wn, mean, var, mn, mx);
        }

        log_line("readback parsed=%lu", (unsigned long)readback_readings());

        if (state_save(&st) == 0) {
            gw_state_t chk;
            state_load(&chk);
            if (chk.cycles != st.cycles)
                log_line("state mismatch expected=%u got=%u", st.cycles, chk.cycles);
        }

        housekeeping(st.cycles);

        long left = RUN_SECONDS - elapsed();
        if (left <= 0)
            break;

        unsigned pause = 3 + rnd() % 5;
        if ((long)pause > left)
            pause = (unsigned)left;
        sleep(pause);
    }

    log_line("gateway stop cycles=%u", st.cycles);
    return 0;
}
