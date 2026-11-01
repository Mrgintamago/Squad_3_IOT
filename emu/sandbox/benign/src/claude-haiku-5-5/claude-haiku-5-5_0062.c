#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS       120
#define ITER_SLEEP_S      5
#define NET_TIMEOUT_MS    2000
#define LOG_PATH          "/tmp/sensor_telemetry.log"
#define LOG_ROTATED       "/tmp/sensor_telemetry.log.1"
#define STATE_PATH        "/tmp/sensor_state.dat"
#define LOG_ROTATE_BYTES  4096
#define RESP_MAX          1024
#define DEVICE_VERSION    "2.4.1"

static const unsigned long long SEED = 0x1a02f884f501ULL;

static const char *INTERNAL_IPS[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *EXTERNAL_HOSTS[] = {"www.google.com", "www.bing.com", "example.com"};
static const char *MANIFEST_HOST = "example.com";
static const char *MANIFEST_PATH = "/firmware/manifest.txt";

static void timestamp(char *buf, size_t n)
{
    time_t t = time(NULL);
    strftime(buf, n, "%Y-%m-%dT%H:%M:%S", localtime(&t));
}

static void append_log(const char *line)
{
    int fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0)
        return;
    if (write(fd, line, strlen(line)) < 0) {
        /* ignore write errors, logging is best effort */
    }
    close(fd);
}

static unsigned long adler_checksum(const unsigned char *p, size_t n)
{
    unsigned long a = 1, b = 0;
    for (size_t i = 0; i < n; i++) {
        a = (a + p[i]) % 65521UL;
        b = (b + a) % 65521UL;
    }
    return (b << 16) | a;
}

static void set_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = NET_TIMEOUT_MS / 1000;
    tv.tv_usec = (NET_TIMEOUT_MS % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Non-blocking connect with a bounded wait; returns a blocking socket or -1. */
static int tcp_connect(const char *host, const char *port)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai != NULL && fd < 0; ai = ai->ai_next) {
        int s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s < 0)
            continue;

        int flags = fcntl(s, F_GETFL, 0);
        fcntl(s, F_SETFL, flags | O_NONBLOCK);

        int ok = 0;
        if (connect(s, ai->ai_addr, ai->ai_addrlen) == 0) {
            ok = 1;
        } else if (errno == EINPROGRESS) {
            struct pollfd pfd;
            pfd.fd = s;
            pfd.events = POLLOUT;
            pfd.revents = 0;
            if (poll(&pfd, 1, NET_TIMEOUT_MS) == 1) {
                int err = 0;
                socklen_t el = sizeof err;
                if (getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && err == 0)
                    ok = 1;
            }
        }

        if (ok) {
            fcntl(s, F_SETFL, flags);
            set_timeouts(s);
            fd = s;
        } else {
            close(s);
        }
    }

    freeaddrinfo(res);
    return fd;
}

/* Minimal HTTP/1.0 GET; stores at most outlen-1 bytes of the response. */
static int http_get(const char *host, const char *path, char *out, size_t outlen)
{
    char req[512];
    size_t total = 0;
    ssize_t r;

    if (outlen == 0)
        return -1;

    int fd = tcp_connect(host, "80");
    if (fd < 0)
        return -1;

    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: sensor-agent/2.4\r\nConnection: close\r\n\r\n",
                     path, host);
    if (n < 0 || (size_t)n >= sizeof req || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    while (total + 1 < outlen &&
           (r = recv(fd, out + total, outlen - 1 - total, 0)) > 0)
        total += (size_t)r;

    close(fd);
    out[total] = '\0';
    return total > 0 ? (int)total : -1;
}

static int dns_resolve(const char *host, char *ipbuf, size_t n)
{
    struct addrinfo hints, *res = NULL;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || res == NULL)
        return -1;

    struct sockaddr_in *sin = (struct sockaddr_in *)res->ai_addr;
    if (inet_ntop(AF_INET, &sin->sin_addr, ipbuf, (socklen_t)n) == NULL) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

static void udp_telemetry(const char *ip, unsigned short port, const char *msg, size_t len)
{
    struct sockaddr_in sa;
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(s, msg, len, 0, (struct sockaddr *)&sa, sizeof sa);

    close(s);
}

/* Downloads only the manifest and reads the version field; nothing is written to disk. */
static void check_firmware_manifest(void)
{
    static char body[RESP_MAX];
    char ver[32];
    char line[160];

    int n = http_get(MANIFEST_HOST, MANIFEST_PATH, body, sizeof body);
    if (n <= 0) {
        append_log("manifest: unavailable\n");
        return;
    }

    char *p = strstr(body, "\r\n\r\n");
    p = p ? p + 4 : body;

    char *v = strstr(p, "version=");
    if (!v) {
        append_log("manifest: no version field\n");
        return;
    }

    v += strlen("version=");
    size_t k = strcspn(v, "\r\n");
    if (k >= sizeof ver)
        k = sizeof ver - 1;
    memcpy(ver, v, k);
    ver[k] = '\0';

    snprintf(line, sizeof line, "manifest: remote=%s local=%s update=%s\n",
             ver, DEVICE_VERSION, strcmp(ver, DEVICE_VERSION) ? "available" : "none");
    append_log(line);
}

static void sensor_stats(int iter)
{
    double vals[64], mean = 0.0, var = 0.0;
    unsigned char raw[64];
    char ts[32], line[200];

    for (int i = 0; i < 64; i++) {
        vals[i] = 20.0 + (rand() % 1000) / 100.0;
        raw[i] = (unsigned char)((int)(vals[i] * 10.0) & 0xFF);
        mean += vals[i];
    }
    mean /= 64.0;
    for (int i = 0; i < 64; i++)
        var += (vals[i] - mean) * (vals[i] - mean);
    var /= 64.0;

    timestamp(ts, sizeof ts);
    snprintf(line, sizeof line, "%s iter=%d mean=%.3f var=%.4f adler=%08lx\n",
             ts, iter, mean, var, adler_checksum(raw, sizeof raw));
    append_log(line);
}

static void rotate_log_if_needed(int iter)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_ROTATED);
    if (iter % 7 == 0)
        unlink(LOG_ROTATED);
}

static long read_back_lines(void)
{
    char buf[256];
    long n = 0;
    FILE *f = fopen(LOG_PATH, "r");
    if (!f)
        return 0;
    while (fgets(buf, sizeof buf, f))
        n++;
    fclose(f);
    return n;
}

static int load_state_iter(void)
{
    int iter = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return 0;
    if (fscanf(f, "iter=%d", &iter) != 1)
        iter = 0;
    fclose(f);
    return iter;
}

static void save_state(int iter, long elapsed)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iter=%d elapsed=%ld version=%s\n", iter, elapsed, DEVICE_VERSION);
    fclose(f);
}

int main(void)
{
    char msg[160], ip[INET_ADDRSTRLEN], ts[32], line[200], resp[RESP_MAX];
    time_t start = time(NULL);
    int iter = load_state_iter();

    srand((unsigned int)(SEED ^ (SEED >> 32)));

    for (;;) {
        long elapsed = (long)(time(NULL) - start);
        if (elapsed >= RUN_SECONDS)
            break;

        iter++;
        timestamp(ts, sizeof ts);

        /* UDP telemetry to internal devices */
        for (size_t i = 0; i < sizeof INTERNAL_IPS / sizeof INTERNAL_IPS[0]; i++) {
            int len = snprintf(msg, sizeof msg, "seq=%d dev=sensor-07 t=%s\n", iter, ts);
            if (len > 0)
                udp_telemetry(INTERNAL_IPS[i], 9000, msg, (size_t)len);
        }

        /* TCP connection attempt to an internal device */
        int tfd = tcp_connect("192.168.1.1", "8080");
        snprintf(line, sizeof line, "%s tcp 192.168.1.1:8080 %s\n", ts,
                 tfd >= 0 ? "connected" : "unreachable");
        append_log(line);
        if (tfd >= 0)
            close(tfd);

        /* Simple HTTP request to an internal device */
        int hn = http_get("172.50.0.1", "/status", resp, sizeof resp);
        snprintf(line, sizeof line, "%s http 172.50.0.1 bytes=%d\n", ts, hn > 0 ? hn : 0);
        append_log(line);

        /* DNS lookup and HTTP GET to external hosts */
        for (size_t i = 0; i < sizeof EXTERNAL_HOSTS / sizeof EXTERNAL_HOSTS[0]; i++) {
            if (dns_resolve(EXTERNAL_HOSTS[i], ip, sizeof ip) != 0) {
                snprintf(line, sizeof line, "%s dns %s unresolved\n", ts, EXTERNAL_HOSTS[i]);
                append_log(line);
                continue;
            }
            hn = http_get(EXTERNAL_HOSTS[i], "/", resp, sizeof resp);
            snprintf(line, sizeof line, "%s dns %s ip=%s http_bytes=%d\n",
                     ts, EXTERNAL_HOSTS[i], ip, hn > 0 ? hn : 0);
            append_log(line);
        }

        /* Firmware manifest check, every few iterations */
        if (iter == 1 || iter % 6 == 0)
            check_firmware_manifest();

        /* CPU work and log maintenance */
        sensor_stats(iter);
        rotate_log_if_needed(iter);
        snprintf(line, sizeof line, "%s readback lines=%ld\n", ts, read_back_lines());
        append_log(line);

        save_state(iter, elapsed);

        long remaining = RUN_SECONDS - (long)(time(NULL) - start);
        if (remaining <= 0)
            break;
        sleep(remaining < ITER_SLEEP_S ? (unsigned int)remaining : ITER_SLEEP_S);
    }

    return 0;
}
