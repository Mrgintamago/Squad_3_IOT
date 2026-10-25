#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS       120
#define ITER_SLEEP_SEC    2
#define NET_TIMEOUT_SEC   2
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_BACKUP        "/tmp/iot_telemetry.log.1"
#define STATE_PATH        "/tmp/iot_agent.state"
#define LOG_ROTATE_BYTES  32768L
#define FW_VERSION        "3.4.1"
#define FW_MANIFEST_HOST  "example.com"
#define FW_MANIFEST_PATH  "/firmware/manifest.txt"
#define DEVICE_ID         "owrt-node-58"
#define READINGS_PER_ITER 16
#define RX_CAP            4096
#define READBACK_CAP      65536

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL ((int)(sizeof internal_hosts / sizeof internal_hosts[0]))
#define N_EXTERNAL ((int)(sizeof external_hosts / sizeof external_hosts[0]))

struct agent_state {
    unsigned long iterations;
    unsigned long udp_sent;
    unsigned long tcp_ok;
    unsigned long http_ok;
    unsigned long dns_ok;
};

static unsigned int rng_state = 0x5854835dU;

static unsigned int rng_next(void)
{
    rng_state = rng_state * 1103515245U + 12345U;
    return (rng_state >> 16) & 0x7fffU;
}

static unsigned long crc32_buf(const unsigned char *p, size_t n)
{
    unsigned long crc = 0xFFFFFFFFUL;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1UL) ? ((crc >> 1) ^ 0xEDB88320UL) : (crc >> 1);
    }
    return crc ^ 0xFFFFFFFFUL;
}

static void log_line(const char *tag, const char *text)
{
    FILE *f;
    time_t now = time(NULL);
    char ts[32];

    f = fopen(LOG_PATH, "a");
    if (f == NULL)
        return;
    strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%S", gmtime(&now));
    fprintf(f, "%s [%s] %s\n", ts, tag, text);
    fclose(f);
}

static void maybe_rotate_log(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && (long)st.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_BACKUP);
        rename(LOG_PATH, LOG_BACKUP);
    }
}

static void readback_stats(void)
{
    static char buf[READBACK_CAP];
    FILE *f;
    size_t n;
    char *p;
    char msg[160];
    double v, sum = 0.0, lo = 0.0, hi = 0.0;
    int count = 0;

    f = fopen(LOG_PATH, "r");
    if (f == NULL)
        return;
    n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = '\0';

    for (p = strstr(buf, "reading="); p != NULL; p = strstr(p + 8, "reading=")) {
        if (sscanf(p + 8, "%lf", &v) != 1)
            continue;
        if (count == 0 || v < lo)
            lo = v;
        if (count == 0 || v > hi)
            hi = v;
        sum += v;
        count++;
    }
    if (count > 0) {
        snprintf(msg, sizeof msg, "samples=%d mean=%.3f min=%.3f max=%.3f",
                 count, sum / count, lo, hi);
        log_line("stats", msg);
    }
}

static void load_state(struct agent_state *s)
{
    FILE *f = fopen(STATE_PATH, "r");

    if (f == NULL)
        return;
    if (fscanf(f, "iterations=%lu\nudp_sent=%lu\ntcp_ok=%lu\nhttp_ok=%lu\ndns_ok=%lu\n",
               &s->iterations, &s->udp_sent, &s->tcp_ok, &s->http_ok, &s->dns_ok) != 5)
        memset(s, 0, sizeof *s);
    fclose(f);
}

static void save_state(const struct agent_state *s)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (f == NULL)
        return;
    fprintf(f, "iterations=%lu\nudp_sent=%lu\ntcp_ok=%lu\nhttp_ok=%lu\ndns_ok=%lu\n",
            s->iterations, s->udp_sent, s->tcp_ok, s->http_ok, s->dns_ok);
    fclose(f);
}

static int make_ipv4(struct sockaddr_in *sa, const char *ip, int port)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons((unsigned short)port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static int connect_with_timeout(const struct sockaddr *sa, socklen_t slen, int secs)
{
    int fd, flags, rc, err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, slen);
    if (rc < 0 && errno != EINPROGRESS)
        goto fail;
    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0)
            goto fail;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0)
            goto fail;
    }

    fcntl(fd, F_SETFL, flags);
    tv.tv_sec = secs;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;

fail:
    close(fd);
    return -1;
}

static int udp_send(const char *ip, int port, const char *msg)
{
    struct sockaddr_in sa;
    int fd;
    ssize_t rc;

    if (make_ipv4(&sa, ip, port) < 0)
        return -1;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    rc = sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return rc < 0 ? -1 : 0;
}

static int tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd;

    if (make_ipv4(&sa, ip, port) < 0)
        return -1;
    fd = connect_with_timeout((struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_SEC);
    if (fd < 0)
        return -1;
    close(fd);
    return 0;
}

static long http_exchange(const struct sockaddr *sa, socklen_t slen,
                          const char *host, const char *path,
                          char *out, size_t cap)
{
    char req[512];
    size_t total = 0;
    ssize_t n;
    int fd, len;

    fd = connect_with_timeout(sa, slen, NET_TIMEOUT_SEC);
    if (fd < 0)
        return -1;

    len = snprintf(req, sizeof req,
                   "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/1.0\r\n"
                   "Connection: close\r\n\r\n", path, host);
    if (len < 0 || (size_t)len >= sizeof req) {
        close(fd);
        return -1;
    }
    if (send(fd, req, (size_t)len, 0) != len) {
        close(fd);
        return -1;
    }

    while (total + 1 < cap) {
        n = recv(fd, out + total, cap - 1 - total, 0);
        if (n <= 0)
            break;
        total += (size_t)n;
    }
    out[total] = '\0';
    close(fd);
    return (long)total;
}

static long http_get_ip(const char *ip, const char *path, char *out, size_t cap)
{
    struct sockaddr_in sa;

    if (make_ipv4(&sa, ip, 80) < 0)
        return -1;
    return http_exchange((struct sockaddr *)&sa, sizeof sa, ip, path, out, cap);
}

static long http_get_name(const char *host, const char *path, char *out, size_t cap)
{
    struct addrinfo hints, *res = NULL;
    long n;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return -1;
    n = http_exchange(res->ai_addr, res->ai_addrlen, host, path, out, cap);
    freeaddrinfo(res);
    return n;
}

static int dns_lookup(const char *host, char *addr_out, size_t cap)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || res == NULL)
        return -1;
    sin = (struct sockaddr_in *)res->ai_addr;
    inet_ntop(AF_INET, &sin->sin_addr, addr_out, (socklen_t)cap);
    freeaddrinfo(res);
    return 0;
}

static void check_firmware_manifest(void)
{
    static char resp[RX_CAP];
    char remote[32] = "";
    char msg[192];
    char *p;
    long n;

    n = http_get_name(FW_MANIFEST_HOST, FW_MANIFEST_PATH, resp, sizeof resp);
    if (n <= 0) {
        log_line("fw", "manifest unavailable (offline or no response)");
        return;
    }
    p = strstr(resp, "version=");
    if (p != NULL)
        sscanf(p + 8, "%31[^\r\n]", remote);
    if (remote[0] == '\0') {
        log_line("fw", "manifest received but no version field");
        return;
    }
    snprintf(msg, sizeof msg, "local=%s remote=%s update=%s", FW_VERSION, remote,
             strcmp(remote, FW_VERSION) == 0 ? "no" : "available");
    log_line("fw", msg);
}

int main(void)
{
    struct agent_state st;
    time_t start;
    unsigned int iter = 0;
    int i, j;
    double readings[READINGS_PER_ITER];
    static unsigned char payload[2048];
    static char rx[RX_CAP];
    char msg[256];
    char ip_buf[INET_ADDRSTRLEN];
    size_t plen;

    memset(&st, 0, sizeof st);
    load_state(&st);
    start = time(NULL);
    rng_state ^= (unsigned int)start;
    log_line("boot", "iot agent started");

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        iter++;
        st.iterations++;

        /* CPU: synthesize sensor readings and summarize them */
        for (j = 0; j < READINGS_PER_ITER; j++) {
            readings[j] = 20.0 + (double)(rng_next() % 1000) / 100.0;
            snprintf(msg, sizeof msg, "reading=%.3f", readings[j]);
            log_line("sensor", msg);
        }

        /* CPU: checksum over the batch of readings */
        plen = 0;
        for (j = 0; j < READINGS_PER_ITER; j++)
            plen += (size_t)snprintf((char *)payload + plen, sizeof payload - plen,
                                     "%.2f;", readings[j]);
        snprintf(msg, sizeof msg, "dev=%s seq=%u crc=%08lx", DEVICE_ID, iter,
                 crc32_buf(payload, plen));
        log_line("crc", msg);

        /* Network: internal endpoints (UDP telemetry, TCP attempt, HTTP) */
        for (i = 0; i < N_INTERNAL; i++) {
            snprintf(msg, sizeof msg, "telemetry dev=%s seq=%u t=%ld",
                     DEVICE_ID, iter, (long)time(NULL));
            if (udp_send(internal_hosts[i], 9001, msg) == 0)
                st.udp_sent++;
            if (tcp_probe(internal_hosts[i], 8080) == 0)
                st.tcp_ok++;
            if (http_get_ip(internal_hosts[i], "/status", rx, sizeof rx) > 0)
                st.http_ok++;
        }

        /* Network: external endpoints (DNS lookup, then HTTP GET on port 80) */
        for (i = 0; i < N_EXTERNAL; i++) {
            if (dns_lookup(external_hosts[i], ip_buf, sizeof ip_buf) == 0) {
                st.dns_ok++;
                snprintf(msg, sizeof msg, "resolved %s -> %s", external_hosts[i], ip_buf);
                log_line("dns", msg);
                if (http_get_name(external_hosts[i], "/", rx, sizeof rx) > 0)
                    st.http_ok++;
            } else {
                snprintf(msg, sizeof msg, "lookup failed %s", external_hosts[i]);
                log_line("dns", msg);
            }
        }

        /* Firmware manifest check: read-only, nothing is written or installed */
        if (iter % 5 == 1)
            check_firmware_manifest();

        /* Disk: rotate, read back, prune the backup occasionally */
        maybe_rotate_log();
        readback_stats();
        if (iter % 15 == 0)
            remove(LOG_BACKUP);

        snprintf(msg, sizeof msg, "iter=%u udp=%lu tcp=%lu http=%lu dns=%lu",
                 iter, st.udp_sent, st.tcp_ok, st.http_ok, st.dns_ok);
        log_line("status", msg);
        save_state(&st);

        sleep(ITER_SLEEP_SEC);
    }

    save_state(&st);
    log_line("boot", "iot agent finished");
    return 0;
}
