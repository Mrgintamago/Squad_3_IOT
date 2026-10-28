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

#define DEVICE_SEED       "a32780a25497"
#define RUN_SECONDS       120
#define LOOP_PERIOD_SEC   5
#define LOG_MAX_BYTES     (16 * 1024)
#define LOG_MAX_AGE_SEC   60
#define NET_TIMEOUT_MS    800
#define HTTP_RESP_MAX     512
#define READ_CHUNK        1024
#define SAMPLES_PER_LOOP  16

static const char *LOG_PATH      = "/tmp/iot_telemetry.log";
static const char *READINGS_PATH = "/tmp/iot_readings.csv";
static const char *STATE_PATH    = "/tmp/iot_state.dat";

static const char *INTERNAL_IPS[]   = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };

static double mono_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void sleep_seconds(double secs)
{
    struct timespec req;
    if (secs <= 0)
        return;
    req.tv_sec = (time_t)secs;
    req.tv_nsec = (long)((secs - (double)req.tv_sec) * 1e9);
    while (nanosleep(&req, &req) == -1 && errno == EINTR) {
    }
}

static uint32_t seed_from_string(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    return h;
}

static uint32_t lcg_next(uint32_t *state)
{
    *state = *state * 1103515245u + 12345u;
    return (*state >> 16) & 0x7fffu;
}

static uint32_t adler32_update(uint32_t adler, const unsigned char *buf, size_t len)
{
    uint32_t a = adler & 0xffffu;
    uint32_t b = adler >> 16;
    size_t i;
    for (i = 0; i < len; i++) {
        a = (a + buf[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

static int path_allowed(const char *p)
{
    return strncmp(p, "/tmp/", 5) == 0 && strstr(p, "..") == NULL;
}

static void rotate_if_needed(const char *path)
{
    struct stat st;
    char rotated[256];
    time_t now = time(NULL);

    if (!path_allowed(path) || stat(path, &st) != 0)
        return;
    if (st.st_size <= LOG_MAX_BYTES && (now - st.st_mtime) <= LOG_MAX_AGE_SEC)
        return;

    snprintf(rotated, sizeof rotated, "%s.1", path);
    unlink(rotated);
    rename(path, rotated);
}

static int append_line(const char *path, const char *line)
{
    FILE *f;
    if (!path_allowed(path))
        return -1;
    f = fopen(path, "a");
    if (!f)
        return -1;
    fputs(line, f);
    fclose(f);
    return 0;
}

static uint32_t file_checksum(const char *path, size_t *bytes_out)
{
    FILE *f = fopen(path, "rb");
    unsigned char buf[READ_CHUNK];
    uint32_t adler = 1;
    size_t n, total = 0;

    if (!f) {
        if (bytes_out)
            *bytes_out = 0;
        return 0;
    }
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        adler = adler32_update(adler, buf, n);
        total += n;
    }
    fclose(f);
    if (bytes_out)
        *bytes_out = total;
    return adler;
}

static void compute_stats(const double *v, size_t n, double *mean, double *var)
{
    double s = 0.0, sq = 0.0;
    size_t i;

    for (i = 0; i < n; i++)
        s += v[i];
    *mean = s / (double)n;

    for (i = 0; i < n; i++) {
        double d = v[i] - *mean;
        sq += d * d;
    }
    *var = sq / (double)n;
}

static void set_sock_timeouts(int fd, int ms)
{
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_with_timeout(int fd, const struct sockaddr *sa, socklen_t len, int ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc, err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    if (flags < 0)
        return -1;
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc != 0) {
        if (errno != EINPROGRESS) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err != 0) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return 0;
}

static int tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    int fd, rc;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_sock_timeouts(fd, NET_TIMEOUT_MS);
    rc = connect_with_timeout(fd, (struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_MS);
    close(fd);
    return rc;
}

static int udp_telemetry(const char *ip, unsigned short port, const char *payload)
{
    struct sockaddr_in sa;
    ssize_t n;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    set_sock_timeouts(fd, NET_TIMEOUT_MS);
    n = sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return n < 0 ? -1 : 0;
}

static int http_get(const char *host, int *status_out)
{
    struct addrinfo hints, *res = NULL, *ai;
    char req[256];
    char resp[HTTP_RESP_MAX];
    int fd = -1, ok = 0, status = -1, tries;
    ssize_t n;
    size_t total = 0;

    if (status_out)
        *status_out = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;

    for (ai = res; ai && !ok; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        set_sock_timeouts(fd, NET_TIMEOUT_MS);
        if (connect_with_timeout(fd, ai->ai_addr, ai->ai_addrlen, NET_TIMEOUT_MS) == 0) {
            ok = 1;
        } else {
            close(fd);
            fd = -1;
        }
    }
    freeaddrinfo(res);
    if (!ok)
        return -1;

    snprintf(req, sizeof req,
             "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
             host);
    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    for (tries = 0; tries < 4 && total < sizeof resp - 1; tries++) {
        n = recv(fd, resp + total, sizeof resp - 1 - total, 0);
        if (n <= 0)
            break;
        total += (size_t)n;
    }
    close(fd);

    resp[total] = '\0';
    if (total > 0)
        (void)sscanf(resp, "HTTP/%*d.%*d %d", &status);
    if (status_out)
        *status_out = status;
    return (int)total;
}

int main(void)
{
    uint32_t rng = seed_from_string(DEVICE_SEED);
    double samples[SAMPLES_PER_LOOP];
    double start = mono_now();
    unsigned long loop_no = 0;
    size_t i;

    while (mono_now() - start < RUN_SECONDS) {
        double elapsed, remaining, mean, var;
        char line[256];
        size_t ck_bytes = 0;
        uint32_t ck;
        FILE *st;
        int status = -1;

        loop_no++;

        rotate_if_needed(LOG_PATH);
        rotate_if_needed(READINGS_PATH);

        /* simulated sensor readings, stored as CSV */
        for (i = 0; i < SAMPLES_PER_LOOP; i++) {
            samples[i] = 20.0 + (double)lcg_next(&rng) / 128.0;
            snprintf(line, sizeof line, "%lu,%lu,%.3f\n", loop_no, (unsigned long)i, samples[i]);
            append_line(READINGS_PATH, line);
        }

        compute_stats(samples, SAMPLES_PER_LOOP, &mean, &var);
        snprintf(line, sizeof line, "loop=%lu mean=%.4f var=%.4f\n", loop_no, mean, var);
        append_line(LOG_PATH, line);

        /* read the log back and checksum it */
        ck = file_checksum(LOG_PATH, &ck_bytes);

        /* persist a small state file */
        st = fopen(STATE_PATH, "w");
        if (st) {
            fprintf(st, "loop %lu\nchecksum %08lx\nbytes %lu\n",
                    loop_no, (unsigned long)ck, (unsigned long)ck_bytes);
            fclose(st);
        }

        /* internal endpoints: UDP telemetry, TCP probe, HTTP GET */
        for (i = 0; i < sizeof INTERNAL_IPS / sizeof INTERNAL_IPS[0]; i++) {
            snprintf(line, sizeof line,
                     "{\"dev\":\"node-%s\",\"loop\":%lu,\"mean\":%.3f}",
                     DEVICE_SEED, loop_no, mean);
            udp_telemetry(INTERNAL_IPS[i], 9999, line);

            tcp_probe(INTERNAL_IPS[i], 8080);

            http_get(INTERNAL_IPS[i], &status);
            snprintf(line, sizeof line, "http %s status=%d\n", INTERNAL_IPS[i], status);
            append_line(LOG_PATH, line);
        }

        /* external endpoints: DNS lookup followed by HTTP GET */
        for (i = 0; i < sizeof EXTERNAL_HOSTS / sizeof EXTERNAL_HOSTS[0]; i++) {
            http_get(EXTERNAL_HOSTS[i], &status);
            snprintf(line, sizeof line, "http %s status=%d\n", EXTERNAL_HOSTS[i], status);
            append_line(LOG_PATH, line);
        }

        elapsed = mono_now() - start;
        remaining = RUN_SECONDS - elapsed;
        if (remaining > 0)
            sleep_seconds(remaining < LOOP_PERIOD_SEC ? remaining : LOOP_PERIOD_SEC);
    }

    return 0;
}
