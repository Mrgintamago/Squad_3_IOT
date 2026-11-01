#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <stdint.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS      120
#define LOOP_SLEEP_SEC   2
#define CONNECT_TIMEOUT  2
#define IO_TIMEOUT       3
#define COAP_PORT        5683
#define HTTP_PORT        80
#define LOG_DIR          "/tmp/gw_telemetry"
#define LOG_FILE         LOG_DIR "/readings.log"
#define STATS_FILE       LOG_DIR "/stats.csv"
#define STATE_FILE       LOG_DIR "/state.dat"
#define STATE_TMP        LOG_DIR "/state.tmp"
#define LOG_MAX_BYTES    4096
#define VARIATION_SEED   0xbce9ff5d0303UL

#define N_INTERNAL 3
#define N_EXTERNAL 3

static const char *INTERNAL_IPS[N_INTERNAL]    = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *EXTERNAL_HOSTS[N_EXTERNAL]  = {"www.google.com", "www.bing.com", "example.com"};

typedef struct {
    uint32_t iterations;
    uint32_t http_ok;
    uint32_t http_fail;
    uint32_t tcp_ok;
    uint32_t crc;          /* must remain the last member */
} gw_state_t;

typedef struct {
    unsigned long n;
    double mean;
    double m2;
} running_t;

/* ---------- CPU helpers ---------- */

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return c ^ 0xFFFFFFFFu;
}

static void running_add(running_t *r, double x)
{
    double d;
    r->n++;
    d = x - r->mean;
    r->mean += d / (double)r->n;
    r->m2 += d * (x - r->mean);
}

static double running_var(const running_t *r)
{
    return r->n > 1 ? r->m2 / (double)(r->n - 1) : 0.0;
}

static double jitter(double base, double span)
{
    return base + ((double)rand() / RAND_MAX - 0.5) * span;
}

/* ---------- networking helpers ---------- */

static void set_io_timeout(int fd, int secs)
{
    struct timeval tv;
    tv.tv_sec = secs;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t el = sizeof err;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc > 0) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

static int resolve_host(const char *host, int port, int socktype, struct addrinfo **out)
{
    struct addrinfo hints;
    char portstr[8];

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = socktype;
    snprintf(portstr, sizeof portstr, "%d", port);
    return getaddrinfo(host, portstr, &hints, out);
}

/* Resolves host (DNS or numeric), connects with timeouts. Returns fd or -1. */
static int open_stream(const char *host, int port)
{
    struct addrinfo *res = NULL, *ai;
    int fd = -1;

    if (resolve_host(host, port, SOCK_STREAM, &res) != 0)
        return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        set_io_timeout(fd, IO_TIMEOUT);
        if (connect_timeout(fd, ai->ai_addr, ai->ai_addrlen, CONNECT_TIMEOUT) == 0)
            break;
        close(fd);
        fd = -1;
    }

    freeaddrinfo(res);
    return fd;
}

static void udp_telemetry(const char *host, const unsigned char *pkt, size_t len)
{
    struct addrinfo *res = NULL, *ai;

    if (resolve_host(host, COAP_PORT, SOCK_DGRAM, &res) != 0)
        return;

    for (ai = res; ai; ai = ai->ai_next) {
        int fd = socket(ai->ai_family, SOCK_DGRAM, 0);
        if (fd < 0)
            continue;
        set_io_timeout(fd, IO_TIMEOUT);
        sendto(fd, pkt, len, 0, ai->ai_addr, ai->ai_addrlen);
        close(fd);
        break;
    }

    freeaddrinfo(res);
}

static int http_get(const char *host, const char *path, char *buf, size_t cap)
{
    char req[320];
    int rl, fd;
    size_t total = 0;
    ssize_t r;

    rl = snprintf(req, sizeof req,
                  "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: gw-poll/1.0\r\n"
                  "Connection: close\r\n\r\n",
                  path, host);
    if (rl < 0 || (size_t)rl >= sizeof req)
        return -1;

    fd = open_stream(host, HTTP_PORT);
    if (fd < 0)
        return -1;

    if (send(fd, req, (size_t)rl, 0) != rl) {
        close(fd);
        return -1;
    }

    while (total + 1 < cap &&
           (r = recv(fd, buf + total, cap - 1 - total, 0)) > 0)
        total += (size_t)r;

    buf[total] = '\0';
    close(fd);
    return total > 0 ? (int)total : -1;
}

/* Returns HTTP status code, or -1 on failure. */
static int http_status(const char *host, const char *path)
{
    char resp[512];
    const char *sp;

    if (http_get(host, path, resp, sizeof resp) <= 0)
        return -1;
    if (strncmp(resp, "HTTP/", 5) != 0)
        return -1;
    sp = strchr(resp, ' ');
    return sp ? atoi(sp + 1) : -1;
}

/* ---------- file helpers (all paths under /tmp) ---------- */

static void ensure_dir(void)
{
    if (mkdir(LOG_DIR, 0755) != 0 && errno != EEXIST) {
        /* not fatal: appends will simply fail quietly */
    }
}

static int append_line(const char *path, const char *line)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return -1;
    fputs(line, f);
    return fclose(f);
}

static void maybe_rotate(void)
{
    struct stat sb;
    if (stat(LOG_FILE, &sb) == 0 && sb.st_size > LOG_MAX_BYTES) {
        unlink(LOG_FILE ".1");           /* drop the previous generation */
        rename(LOG_FILE, LOG_FILE ".1");
    }
}

static unsigned count_lines(const char *path)
{
    FILE *f = fopen(path, "r");
    char buf[256];
    unsigned n = 0;

    if (!f)
        return 0;
    while (fgets(buf, sizeof buf, f))
        n++;
    fclose(f);
    return n;
}

static int save_state(gw_state_t *st)
{
    FILE *f;
    size_t w;

    st->crc = crc32_buf((const unsigned char *)st, offsetof(gw_state_t, crc));
    f = fopen(STATE_TMP, "wb");
    if (!f)
        return -1;
    w = fwrite(st, sizeof *st, 1, f);
    if (fclose(f) != 0 || w != 1)
        return -1;
    return rename(STATE_TMP, STATE_FILE);
}

static int load_state(gw_state_t *st)
{
    FILE *f = fopen(STATE_FILE, "rb");
    size_t r;
    uint32_t want;

    if (!f)
        return -1;
    r = fread(st, sizeof *st, 1, f);
    fclose(f);
    if (r != 1)
        return -1;

    want = crc32_buf((const unsigned char *)st, offsetof(gw_state_t, crc));
    return want == st->crc ? 0 : -1;
}

/* ---------- application logic ---------- */

static size_t build_packet(unsigned char *pkt, size_t cap, uint16_t msgid, const char *text)
{
    size_t tl = strlen(text);

    if (tl + 4 > cap)
        return 0;
    pkt[0] = 0x40;                       /* ver 1, confirmable */
    pkt[1] = 0x02;                       /* POST-like code */
    pkt[2] = (unsigned char)(msgid >> 8);
    pkt[3] = (unsigned char)(msgid & 0xFF);
    memcpy(pkt + 4, text, tl);
    return tl + 4;
}

static void poll_internal(gw_state_t *st, unsigned iter)
{
    unsigned char pkt[160];
    char text[128];
    int i, fd, code;

    for (i = 0; i < N_INTERNAL; i++) {
        size_t len;
        uint32_t crc;

        snprintf(text, sizeof text, "node=%d seq=%u", i, iter);
        crc = crc32_buf((const unsigned char *)text, strlen(text));
        len = build_packet(pkt, sizeof pkt, (uint16_t)(iter * 8 + i), text);
        if (len > 0)
            udp_telemetry(INTERNAL_IPS[i], pkt, len);
        (void)crc;

        fd = open_stream(INTERNAL_IPS[i], HTTP_PORT);
        if (fd >= 0) {
            st->tcp_ok++;
            close(fd);
        }

        code = http_status(INTERNAL_IPS[i], "/status");
        if (code > 0)
            st->http_ok++;
        else
            st->http_fail++;
    }
}

static void poll_external(gw_state_t *st)
{
    int i, code;

    for (i = 0; i < N_EXTERNAL; i++) {
        code = http_status(EXTERNAL_HOSTS[i], "/");
        if (code > 0)
            st->http_ok++;
        else
            st->http_fail++;
    }
}

static int parse_reading(const char *line, unsigned *dev, double *temp, double *hum)
{
    return sscanf(line, "dev=%u temp=%lf hum=%lf", dev, temp, hum) == 3 ? 0 : -1;
}

static void process_readings(running_t *stats)
{
    unsigned d;

    for (d = 1; d <= 3; d++) {
        char line[128];
        unsigned dev;
        double t = jitter(21.5 + (double)d, 4.0);
        double h = jitter(45.0, 20.0);
        double pt, ph;

        snprintf(line, sizeof line, "dev=%u temp=%.2f hum=%.2f ts=%ld\n",
                 d, t, h, (long)time(NULL));
        append_line(LOG_FILE, line);

        if (parse_reading(line, &dev, &pt, &ph) == 0)
            running_add(stats, pt);
    }
}

static void write_summary(const running_t *s, unsigned iter)
{
    char line[128];

    snprintf(line, sizeof line, "%u,%lu,%.3f,%.3f\n",
             iter, s->n, s->mean, running_var(s));
    append_line(STATS_FILE, line);
}

/* ---------- main ---------- */

int main(void)
{
    gw_state_t st;
    running_t stats;
    time_t start = time(NULL);
    unsigned iter = 0;

    memset(&stats, 0, sizeof stats);
    srand((unsigned)(VARIATION_SEED ^ (unsigned long)start));

    ensure_dir();
    if (load_state(&st) != 0)
        memset(&st, 0, sizeof st);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        iter++;

        poll_internal(&st, iter);
        poll_external(&st);
        process_readings(&stats);

        maybe_rotate();
        write_summary(&stats, iter);

        if (iter % 10 == 0)
            unlink(STATS_FILE);          /* occasional cleanup of the summary */

        (void)count_lines(LOG_FILE);     /* read-back of the log */

        st.iterations = iter;
        save_state(&st);

        sleep(LOOP_SLEEP_SEC);
    }

    save_state(&st);
    return 0;
}
