/*
 * iot_telemetry.c - heartbeat, telemetry and sensor logging agent for OpenWrt.
 * Plain C99 with POSIX sockets; no external libraries, no shell commands.
 */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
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

#define SEED_STR            "be629eb33171"
#define RUN_SECONDS         120
#define WORK_DIR            "/tmp/iot_be629eb33171"
#define LOG_PATH            WORK_DIR "/telemetry.log"
#define LOG_PATH_OLD        WORK_DIR "/telemetry.log.1"
#define STATE_PATH          WORK_DIR "/state.dat"
#define BATCH_PATH          WORK_DIR "/batch.csv"
#define LOG_ROTATE_BYTES    4096
#define HEARTBEAT_PORT      5683
#define CTRL_PORT           8080
#define HTTP_PORT           80
#define DNS_PORT            53
#define IO_TIMEOUT_SEC      1
#define CONNECT_TIMEOUT_MS  1000
#define READINGS_PER_ITER   32
#define MAX_MISSED          3
#define DNS_FALLBACK        "192.168.1.1"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

static uint32_t g_seed;
static unsigned long g_hb_ok, g_hb_lost, g_tcp_ok, g_dns_ok, g_http_ok;

static double mono_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static uint32_t fnv1a(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    return h;
}

static uint32_t xorshift32(uint32_t *st)
{
    uint32_t x = *st;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *st = x;
    return x;
}

static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;
    for (i = 0; i < len; i++) {
        crc ^= buf[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void log_line(const char *fmt, ...)
{
    va_list ap;
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static void ensure_workdir(void)
{
    if (mkdir(WORK_DIR, 0700) != 0 && errno != EEXIST) {
        /* Non-fatal: logging simply becomes a no-op. */
    }
}

static void rotate_logs(unsigned long iter)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_PATH_OLD);
    if (iter % 5 == 4)
        remove(LOG_PATH_OLD);
}

static unsigned long load_state(void)
{
    unsigned long iter = 0;
    unsigned int seed = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return 0;
    if (fscanf(f, "seed=%x iter=%lu hb_ok=%lu hb_lost=%lu",
               &seed, &iter, &g_hb_ok, &g_hb_lost) != 4 || seed != g_seed) {
        iter = 0;
        g_hb_ok = 0;
        g_hb_lost = 0;
    }
    fclose(f);
    return iter;
}

static void save_state(unsigned long iter)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "seed=%08x iter=%lu hb_ok=%lu hb_lost=%lu\n",
            g_seed, iter, g_hb_ok, g_hb_lost);
    fclose(f);
}

static void set_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int tcp_connect_to(uint32_t ip_be, uint16_t port)
{
    struct sockaddr_in sa;
    fd_set wfds;
    struct timeval tv;
    int fd, flags, rc, err;
    socklen_t el = sizeof err;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    sa.sin_addr.s_addr = ip_be;

    rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    if (rc != 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = 0;
        tv.tv_usec = CONNECT_TIMEOUT_MS * 1000;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        err = 0;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);  /* back to blocking; SO_*TIMEO bounds I/O */
    set_timeouts(fd);
    return fd;
}

static int udp_heartbeat(uint32_t ip_be, unsigned long seq)
{
    struct sockaddr_in sa, from;
    socklen_t fl = sizeof from;
    char msg[160], rep[128];
    int n, fd;
    uint32_t c;
    ssize_t r;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return 0;
    set_timeouts(fd);

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(HEARTBEAT_PORT);
    sa.sin_addr.s_addr = ip_be;

    n = snprintf(msg, sizeof msg, "HB seed=%08x seq=%lu t=%ld\n",
                 g_seed, seq, (long)time(NULL));
    c = crc32_buf((const unsigned char *)msg, (size_t)n);
    n += snprintf(msg + n, sizeof msg - (size_t)n, "crc=%08x\n", c);

    if (sendto(fd, msg, (size_t)n, 0, (struct sockaddr *)&sa, sizeof sa) < 0) {
        close(fd);
        return 0;
    }

    r = recvfrom(fd, rep, sizeof rep, 0, (struct sockaddr *)&from, &fl);
    close(fd);
    return r > 0;
}

static int tcp_probe(uint32_t ip_be)
{
    int fd = tcp_connect_to(ip_be, CTRL_PORT);
    if (fd < 0)
        return 0;
    close(fd);
    return 1;
}

static int http_get(const char *host, uint32_t ip_be)
{
    char req[512], resp[256], *eol;
    int n, fd;
    ssize_t r;

    fd = tcp_connect_to(ip_be, HTTP_PORT);
    if (fd < 0)
        return 0;

    n = snprintf(req, sizeof req,
                 "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
                 "Connection: close\r\n\r\n", host);
    if (send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return 0;
    }

    r = recv(fd, resp, sizeof resp - 1, 0);
    close(fd);
    if (r <= 0)
        return 0;

    resp[r] = '\0';
    eol = strpbrk(resp, "\r\n");
    if (eol)
        *eol = '\0';
    log_line("http host=%s status=\"%s\"", host, resp);
    return 1;
}

static void read_nameserver(uint32_t *out)
{
    char line[128], addr[64];
    in_addr_t a;
    FILE *f;

    *out = inet_addr(DNS_FALLBACK);
    f = fopen("/etc/resolv.conf", "r");
    if (!f)
        return;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, " nameserver %63s", addr) == 1) {
            a = inet_addr(addr);
            if (a != INADDR_NONE) {
                *out = a;
                break;
            }
        }
    }
    fclose(f);
}

static size_t skip_name(const unsigned char *r, size_t rn, size_t pos)
{
    while (pos < rn) {
        unsigned char l = r[pos];
        if ((l & 0xC0) == 0xC0)
            return pos + 2;
        if (l == 0)
            return pos + 1;
        pos += (size_t)l + 1;
    }
    return rn;
}

static int dns_resolve_a(const char *name, uint32_t *ip_be)
{
    static uint16_t qid = 0;
    unsigned char q[512], r[512];
    size_t qn = 12, pos;
    const char *p = name;
    struct sockaddr_in sa;
    uint32_t ns;
    int fd, qd, an, i, type, rdlen;
    ssize_t rn;

    qid = (uint16_t)(qid + 0x9e37u + g_seed);
    memset(q, 0, sizeof q);
    q[0] = (unsigned char)(qid >> 8);
    q[1] = (unsigned char)(qid & 0xff);
    q[2] = 0x01;            /* recursion desired */
    q[5] = 0x01;            /* one question */

    while (*p) {
        const char *dot = strchr(p, '.');
        size_t len = dot ? (size_t)(dot - p) : strlen(p);
        if (len == 0 || len > 63 || qn + len + 6 > sizeof q)
            return 0;
        q[qn++] = (unsigned char)len;
        memcpy(q + qn, p, len);
        qn += len;
        p += len;
        if (*p == '.')
            p++;
    }
    q[qn++] = 0;
    q[qn++] = 0; q[qn++] = 1;   /* QTYPE  A  */
    q[qn++] = 0; q[qn++] = 1;   /* QCLASS IN */

    read_nameserver(&ns);

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return 0;
    set_timeouts(fd);

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(DNS_PORT);
    sa.sin_addr.s_addr = ns;

    if (sendto(fd, q, qn, 0, (struct sockaddr *)&sa, sizeof sa) < 0) {
        close(fd);
        return 0;
    }
    rn = recvfrom(fd, r, sizeof r, 0, NULL, NULL);
    close(fd);

    if (rn < 12)
        return 0;
    if ((((unsigned)r[0] << 8) | r[1]) != qid)
        return 0;
    if ((r[3] & 0x0F) != 0)     /* RCODE must be NOERROR */
        return 0;

    qd = (r[4] << 8) | r[5];
    an = (r[6] << 8) | r[7];
    pos = 12;
    for (i = 0; i < qd; i++) {
        pos = skip_name(r, (size_t)rn, pos);
        pos += 4;
    }
    for (i = 0; i < an; i++) {
        pos = skip_name(r, (size_t)rn, pos);
        if (pos + 10 > (size_t)rn)
            return 0;
        type = (r[pos] << 8) | r[pos + 1];
        rdlen = (r[pos + 8] << 8) | r[pos + 9];
        pos += 10;
        if (pos + (size_t)rdlen > (size_t)rn)
            return 0;
        if (type == 1 && rdlen == 4) {
            memcpy(ip_be, r + pos, 4);
            return 1;
        }
        pos += (size_t)rdlen;
    }
    return 0;
}

static void sensor_cycle(uint32_t *rng, unsigned long iter)
{
    double vals[READINGS_PER_ITER], sum = 0.0, sq = 0.0, mean, var;
    char buf[READINGS_PER_ITER * 12];
    int i, count = 0;
    size_t n;
    char *p, *e;
    FILE *f;

    f = fopen(BATCH_PATH, "w");
    if (!f)
        return;
    for (i = 0; i < READINGS_PER_ITER; i++) {
        uint32_t r = xorshift32(rng);
        double v = 21.0 + ((double)(r % 2000) / 1000.0 - 1.0) + 0.05 * (i % 4);
        fprintf(f, "%.3f\n", v);
    }
    fclose(f);

    f = fopen(BATCH_PATH, "r");
    if (!f)
        return;
    n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = '\0';

    p = buf;
    while (count < READINGS_PER_ITER) {
        double v = strtod(p, &e);
        if (e == p)
            break;
        vals[count++] = v;
        p = e;
    }
    if (count == 0)
        return;

    for (i = 0; i < count; i++)
        sum += vals[i];
    mean = sum / count;
    for (i = 0; i < count; i++)
        sq += (vals[i] - mean) * (vals[i] - mean);
    var = sq / count;

    log_line("sensor iter=%lu n=%d mean=%.3f var=%.5f crc=%08lx",
             iter, count, mean, var,
             (unsigned long)crc32_buf((const unsigned char *)buf, n));
}

int main(void)
{
    unsigned int missed[N_INTERNAL];
    unsigned long iter, hb_seq = 0;
    uint32_t rng;
    double start;
    size_t i, j;

    for (i = 0; i < N_INTERNAL; i++)
        missed[i] = 0;

    ensure_workdir();
    g_seed = fnv1a(SEED_STR);
    rng = g_seed ? g_seed : 1u;
    iter = load_state();

    start = mono_now();
    log_line("start seed=%08x run=%ds", g_seed, RUN_SECONDS);

    for (;;) {
        unsigned int interval, rem;
        double remaining;

        if (mono_now() - start >= RUN_SECONDS)
            break;

        iter++;
        rotate_logs(iter);

        /* Internal heartbeats, with backoff for controllers that stop replying */
        for (i = 0; i < N_INTERNAL; i++) {
            uint32_t ip;
            if (mono_now() - start >= RUN_SECONDS)
                break;
            ip = inet_addr(internal_hosts[i]);
            if (missed[i] >= MAX_MISSED && (iter % 2) == 0)
                continue;

            hb_seq++;
            if (udp_heartbeat(ip, hb_seq)) {
                g_hb_ok++;
                if (missed[i])
                    log_line("controller %s recovered after %u misses",
                             internal_hosts[i], missed[i]);
                missed[i] = 0;
            } else {
                g_hb_lost++;
                missed[i]++;
                if (missed[i] == MAX_MISSED)
                    log_line("controller %s: %u consecutive missed replies",
                             internal_hosts[i], missed[i]);
            }

            if (tcp_probe(ip))
                g_tcp_ok++;
        }

        /* External name resolution and plain HTTP GET */
        for (j = 0; j < N_EXTERNAL; j++) {
            uint32_t ip = 0;
            if (mono_now() - start >= RUN_SECONDS)
                break;
            if (dns_resolve_a(external_hosts[j], &ip)) {
                g_dns_ok++;
                if (http_get(external_hosts[j], ip))
                    g_http_ok++;
            } else {
                log_line("dns host=%s unresolved", external_hosts[j]);
            }
        }

        sensor_cycle(&rng, iter);
        save_state(iter);

        /* Sleep between iterations, jittered by the seed, capped by the run budget */
        interval = 2u + (unsigned int)((g_seed + iter) % 3u);
        remaining = RUN_SECONDS - (mono_now() - start);
        if (remaining <= 0)
            break;
        rem = (unsigned int)remaining;
        if (rem == 0)
            break;
        if (interval > rem)
            interval = rem;
        sleep(interval);
    }

    save_state(iter);
    log_line("done iter=%lu hb_ok=%lu hb_lost=%lu tcp_ok=%lu dns_ok=%lu http_ok=%lu",
             iter, g_hb_ok, g_hb_lost, g_tcp_ok, g_dns_ok, g_http_ok);
    return 0;
}
