#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS       120
#define IO_TIMEOUT_SEC    3
#define ROUND_SLEEP_SEC   5
#define READINGS          32
#define HTTP_BUF          2048
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_ROTATE_PATH   "/tmp/iot_telemetry.log.1"
#define STATE_PATH        "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES  4096

#define FW_MANIFEST_HOST  "example.com"
#define FW_MANIFEST_PATH  "/firmware/manifest.json"

static const char *const EXT_HOSTS[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define EXT_COUNT ((int)(sizeof EXT_HOSTS / sizeof EXT_HOSTS[0]))

/* Non-blocking connect bounded by a timeout. Returns 0 on success, -1 otherwise. */
static int connect_with_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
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

        tv.tv_sec = secs;
        tv.tv_usec = 0;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

/* Resolve host:port and open a TCP connection with timeouts. Returns fd or -1. */
static int tcp_connect(const char *host, const char *port)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0 || !res)
        return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        int s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        struct timeval tv;

        if (s < 0)
            continue;

        if (connect_with_timeout(s, ai->ai_addr, ai->ai_addrlen, IO_TIMEOUT_SEC) == 0) {
            tv.tv_sec = IO_TIMEOUT_SEC;
            tv.tv_usec = 0;
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
            setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
            fd = s;
            break;
        }
        close(s);
    }

    freeaddrinfo(res);
    return fd;
}

/* Plain HTTP/1.0 GET on port 80. Response is NUL-terminated in resp. Returns bytes read or -1. */
static long http_get(const char *host, const char *path, char *resp, size_t cap)
{
    char req[512];
    size_t total = 0;
    ssize_t r;
    int n, fd;

    fd = tcp_connect(host, "80");
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n < 0 || (size_t)n >= sizeof req || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    while (total + 1 < cap) {
        r = recv(fd, resp + total, cap - 1 - total, 0);
        if (r <= 0)
            break;
        total += (size_t)r;
    }
    resp[total] = '\0';

    close(fd);
    return (long)total;
}

/* DNS lookup for an IPv4 address. Writes dotted-quad to ip_out. Returns 0 on success. */
static int dns_lookup(const char *host, char *ip_out, size_t len)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res)
        return -1;

    sin = (struct sockaddr_in *)res->ai_addr;
    if (!inet_ntop(AF_INET, &sin->sin_addr, ip_out, (socklen_t)len)) {
        freeaddrinfo(res);
        return -1;
    }

    freeaddrinfo(res);
    return 0;
}

/* Fire-and-forget UDP telemetry datagram. */
static void udp_send(const char *ip, unsigned short port, const char *msg)
{
    struct sockaddr_in sin;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;

    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sin.sin_addr) == 1)
        sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sin, sizeof sin);

    close(fd);
}

/* Pull the value of "version" out of a JSON-like body. */
static void parse_version(const char *body, char *out, size_t cap)
{
    const char *p = strstr(body, "\"version\"");
    const char *q;
    size_t n;

    out[0] = '\0';
    if (!p)
        return;

    p = strchr(p + 9, '"');
    if (!p)
        return;
    p++;

    q = strchr(p, '"');
    if (!q)
        return;

    n = (size_t)(q - p);
    if (n >= cap)
        n = cap - 1;
    memcpy(out, p, n);
    out[n] = '\0';
}

static unsigned int lcg(unsigned int *state)
{
    *state = *state * 1103515245u + 12345u;
    return (*state >> 16) & 0x7fffu;
}

static unsigned int fletcher16(const unsigned char *d, size_t n)
{
    unsigned int a = 0, b = 0;
    size_t i;

    for (i = 0; i < n; i++) {
        a = (a + d[i]) % 255u;
        b = (b + a) % 255u;
    }
    return (b << 8) | a;
}

/* Mean, variance, min, max and median. Sorts v in place. */
static void compute_stats(double *v, int n, double *mean, double *var,
                          double *mn, double *mx, double *median)
{
    double s = 0.0, ss = 0.0;
    int i, j;

    *mn = *mx = v[0];
    for (i = 0; i < n; i++) {
        s += v[i];
        ss += v[i] * v[i];
        if (v[i] < *mn) *mn = v[i];
        if (v[i] > *mx) *mx = v[i];
    }
    *mean = s / n;
    *var = ss / n - (*mean) * (*mean);

    for (i = 1; i < n; i++) {
        double k = v[i];
        j = i - 1;
        while (j >= 0 && v[j] > k) {
            v[j + 1] = v[j];
            j--;
        }
        v[j + 1] = k;
    }
    *median = (n % 2) ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2.0;
}

static void append_log(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");

    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

static int count_log_lines(void)
{
    char buf[256];
    int n = 0;
    FILE *f = fopen(LOG_PATH, "r");

    if (!f)
        return 0;
    while (fgets(buf, sizeof buf, f))
        n++;
    fclose(f);
    return n;
}

static void rotate_log_if_large(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_ROTATE_PATH);
        rename(LOG_PATH, LOG_ROTATE_PATH);
    }
}

static void save_state(int iter, const char *fw, unsigned int sum, int lines)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "iter=%d\nfw=%s\nsum=%04x\nlines=%d\n", iter, fw, sum, lines);
    fclose(f);
}

/* Read the previous state back. Returns number of fields recovered. */
static int load_state(int *iter, char *fw, size_t cap, unsigned int *sum)
{
    char line[128];
    int got = 0;
    FILE *f = fopen(STATE_PATH, "r");

    if (!f)
        return 0;

    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (sscanf(line, "iter=%d", iter) == 1) {
            got++;
        } else if (strncmp(line, "fw=", 3) == 0) {
            snprintf(fw, cap, "%s", line + 3);
            got++;
        } else if (sscanf(line, "sum=%x", sum) == 1) {
            got++;
        }
    }

    fclose(f);
    return got;
}

int main(void)
{
    time_t start = time(NULL);
    unsigned int seed = 0x3c74c941u;
    unsigned int state_sum = 0;
    char fw_version[64] = "unknown";
    static char resp[HTTP_BUF];
    int iter = 0;

    signal(SIGPIPE, SIG_IGN);
    load_state(&iter, fw_version, sizeof fw_version, &state_sum);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        double readings[READINGS];
        double mean, var, mn, mx, median;
        char line[256];
        char v[64] = "";
        unsigned int sum;
        int lines, i;

        iter++;

        /* 1. Firmware check: download the manifest only, nothing is written. */
        if (http_get(FW_MANIFEST_HOST, FW_MANIFEST_PATH, resp, sizeof resp) > 0) {
            parse_version(resp, v, sizeof v);
            if (v[0])
                snprintf(fw_version, sizeof fw_version, "%s", v);
        }

        /* 2. Sensor readings and statistics (CPU work). */
        for (i = 0; i < READINGS; i++)
            readings[i] = (double)(lcg(&seed) % 10000u) / 100.0;
        compute_stats(readings, READINGS, &mean, &var, &mn, &mx, &median);

        snprintf(line, sizeof line, "%d,%.2f,%.2f,%.2f,%.2f,%.2f,%s\n",
                 iter, mean, median, var, mn, mx, fw_version);
        sum = fletcher16((const unsigned char *)line, strlen(line));

        /* 3. Disk activity: append, rotate, read back, persist state. */
        append_log(line);
        rotate_log_if_large();
        if (iter % 10 == 0)
            remove(LOG_ROTATE_PATH);
        lines = count_log_lines();
        save_state(iter, fw_version, sum, lines);

        /* 4. Internal network: UDP telemetry, TCP attempt, HTTP GET. */
        snprintf(line, sizeof line, "dev=OWRT seq=%d mean=%.2f med=%.2f\n",
                 iter, mean, median);
        udp_send("172.50.0.1", 9000, line);

        {
            int fd = tcp_connect("172.50.0.2", "80");
            if (fd >= 0)
                close(fd);
        }

        http_get("192.168.1.1", "/", resp, sizeof resp);

        /* 5. External hosts: DNS lookup, then HTTP GET on port 80. */
        for (i = 0; i < EXT_COUNT; i++) {
            char addr[INET_ADDRSTRLEN] = "";

            if (dns_lookup(EXT_HOSTS[i], addr, sizeof addr) == 0) {
                snprintf(line, sizeof line, "dns host=%s ip=%s\n", EXT_HOSTS[i], addr);
                append_log(line);
                http_get(EXT_HOSTS[i], "/", resp, sizeof resp);
            }
        }

        /* 6. Wait before the next round. */
        sleep(ROUND_SLEEP_SEC);
    }

    return 0;
}
