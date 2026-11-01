#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>

#define RUN_SECONDS      120
#define LOOP_SLEEP_SEC   5
#define NET_TIMEOUT_SEC  2
#define HTTP_BUF_SIZE    4096
#define READINGS_N       64
#define LOG_PATH         "/tmp/iot_telemetry.log"
#define LOG_ROTATED      "/tmp/iot_telemetry.log.1"
#define STATE_PATH       "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES 4096
#define CURRENT_VERSION  3L

static const unsigned long long VARIATION_SEED = 0x8028ba1627edULL;

static const char *INTERNAL_UDP_IP = "172.50.0.1";
static const char *INTERNAL_TCP_IP = "172.50.0.2";
static const char *INTERNAL_HTTP_IP = "192.168.1.1";
static const char *EXTERNAL_HOSTS[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define EXTERNAL_COUNT ((int)(sizeof(EXTERNAL_HOSTS) / sizeof(EXTERNAL_HOSTS[0])))

static unsigned long long lcg_state = VARIATION_SEED;

static unsigned int lcg_next(void)
{
    lcg_state = lcg_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (unsigned int)((lcg_state >> 33) % 1000ULL);
}

/* Non-blocking connect bounded by a timeout. Returns 0 on success, -1 otherwise. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0)
        return -1;
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t elen = sizeof(err);

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
            rc = (err == 0) ? 0 : -1;
        } else {
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

/* Resolve host (name or numeric IPv4) and open a TCP connection with timeouts. */
static int open_tcp(const char *host, const char *port, int secs)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *p;
    struct timeval tv;
    int fd = -1;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_NUMERICSERV;

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (p = res; p != NULL; p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0)
            continue;

        tv.tv_sec = secs;
        tv.tv_usec = 0;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

        if (connect_timeout(fd, p->ai_addr, p->ai_addrlen, secs) == 0)
            break;

        close(fd);
        fd = -1;
    }

    freeaddrinfo(res);
    return fd;
}

/* Simple HTTP/1.0 GET. Response is stored in buf (NUL-terminated).
 * Returns number of bytes read, or -1 on failure. Failures are silent. */
static int http_get(const char *host, const char *path, char *buf, size_t cap)
{
    char req[512];
    size_t total = 0;
    ssize_t n;
    int fd;

    if (cap == 0)
        return -1;
    buf[0] = '\0';

    fd = open_tcp(host, "80", NET_TIMEOUT_SEC);
    if (fd < 0)
        return -1;

    snprintf(req, sizeof(req),
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);

    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    while (total + 1 < cap) {
        n = recv(fd, buf + total, cap - total - 1, 0);
        if (n <= 0)
            break;
        total += (size_t)n;
    }
    buf[total] = '\0';

    close(fd);
    return (int)total;
}

/* Fire-and-forget UDP telemetry datagram. */
static void udp_telemetry(const char *ip, unsigned short port, const char *msg)
{
    struct sockaddr_in dst;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &dst.sin_addr) == 1)
        sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&dst, sizeof(dst));

    close(fd);
}

/* Single TCP connection attempt with timeout. */
static int tcp_attempt(const char *ip, unsigned short port)
{
    struct sockaddr_in dst;
    struct timeval tv;
    int fd, rc;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &dst.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    rc = connect_timeout(fd, (struct sockaddr *)&dst, sizeof(dst), NET_TIMEOUT_SEC);
    close(fd);
    return rc;
}

/* Adler-32 checksum over a buffer (CPU work + integrity tag). */
static uint32_t adler32(const unsigned char *data, size_t len)
{
    uint32_t a = 1, b = 0;
    size_t i;

    for (i = 0; i < len; i++) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

/* Compute mean and variance of readings. */
static void compute_stats(const int *vals, int n, double *mean, double *var)
{
    double sum = 0.0, sq = 0.0, m;
    int i;

    for (i = 0; i < n; i++)
        sum += vals[i];
    m = sum / n;

    for (i = 0; i < n; i++)
        sq += (vals[i] - m) * (vals[i] - m);

    *mean = m;
    *var = sq / n;
}

/* Parse "version": <number> from a manifest body. Returns -1 if absent. */
static long parse_manifest_version(const char *body)
{
    const char *p = strstr(body, "\"version\"");
    char *end = NULL;
    long v;

    if (p == NULL)
        return -1;
    p = strchr(p, ':');
    if (p == NULL)
        return -1;

    v = strtol(p + 1, &end, 10);
    if (end == p + 1)
        return -1;
    return v;
}

/* Append one line to the telemetry log. */
static void append_log(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (f == NULL)
        return;
    fputs(line, f);
    fclose(f);
}

/* Rotate log if it grew past the threshold. */
static void rotate_log_if_needed(int iteration)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        rename(LOG_PATH, LOG_ROTATED);
    }
    if (iteration % 5 == 0)
        remove(LOG_ROTATED);
}

/* Read back the log and return its size in bytes and checksum. */
static void verify_log(uint32_t *sum_out, long *size_out)
{
    FILE *f = fopen(LOG_PATH, "r");
    unsigned char buf[512];
    uint32_t sum = 1, a = 1, b = 0;
    size_t n, i;
    long total = 0;

    *sum_out = 0;
    *size_out = 0;
    if (f == NULL)
        return;

    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        for (i = 0; i < n; i++) {
            a = (a + buf[i]) % 65521u;
            b = (b + a) % 65521u;
        }
        total += (long)n;
    }
    (void)sum;
    fclose(f);

    *sum_out = (b << 16) | a;
    *size_out = total;
}

/* Load and save the iteration counter in a small state file. */
static int load_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    int v = 0;

    if (f == NULL)
        return 0;
    if (fscanf(f, "%d", &v) != 1)
        v = 0;
    fclose(f);
    return v;
}

static void save_state(int iteration)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (f == NULL)
        return;
    fprintf(f, "%d\n", iteration);
    fclose(f);
}

int main(void)
{
    time_t start = time(NULL);
    int iteration;
    int readings[READINGS_N];
    char body[HTTP_BUF_SIZE];
    char line[512];
    char stamp[64];
    double mean = 0.0, var = 0.0;
    uint32_t log_sum = 0;
    long log_size = 0;
    int i, h;

    iteration = load_state();

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        time_t now;
        struct tm *tmp;
        long remote_version;
        uint32_t csum;
        int n;

        iteration++;
        now = time(NULL);
        tmp = gmtime(&now);
        strftime(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%SZ", tmp);

        /* Synthetic sensor readings + statistics. */
        for (i = 0; i < READINGS_N; i++)
            readings[i] = (int)lcg_next();
        compute_stats(readings, READINGS_N, &mean, &var);

        /* CPU work: checksum over a generated buffer. */
        {
            unsigned char blob[2048];
            for (i = 0; i < (int)sizeof(blob); i++)
                blob[i] = (unsigned char)(lcg_next() & 0xFF);
            csum = adler32(blob, sizeof(blob));
        }

        /* Internal telemetry: UDP datagram, TCP attempt, HTTP GET. */
        n = snprintf(line, sizeof(line), "iter=%d t=%s mean=%.2f var=%.2f csum=%08lx\n",
                     iteration, stamp, mean, var, (unsigned long)csum);
        if (n > 0)
            udp_telemetry(INTERNAL_UDP_IP, 9999, line);

        tcp_attempt(INTERNAL_TCP_IP, 80);

        http_get(INTERNAL_HTTP_IP, "/", body, sizeof(body));

        /* External hosts: DNS lookup via getaddrinfo, then HTTP GET on port 80. */
        for (h = 0; h < EXTERNAL_COUNT; h++)
            http_get(EXTERNAL_HOSTS[h], "/", body, sizeof(body));

        /* Firmware update check: manifest only, parsed in memory, never saved. */
        if (http_get("example.com", "/firmware/manifest.json", body, sizeof(body)) > 0) {
            remote_version = parse_manifest_version(body);
            if (remote_version > CURRENT_VERSION) {
                n = snprintf(line, sizeof(line), "iter=%d t=%s update_available=%ld\n",
                             iteration, stamp, remote_version);
                if (n > 0)
                    append_log(line);
            }
        }

        /* Persist readings to the log, rotate if needed, read back to verify. */
        rotate_log_if_needed(iteration);
        n = snprintf(line, sizeof(line), "iter=%d t=%s readings=%d mean=%.2f var=%.2f csum=%08lx\n",
                     iteration, stamp, READINGS_N, mean, var, (unsigned long)csum);
        if (n > 0)
            append_log(line);

        verify_log(&log_sum, &log_size);
        save_state(iteration);

        (void)log_sum;
        (void)log_size;

        sleep(LOOP_SLEEP_SEC);
    }

    return 0;
}
