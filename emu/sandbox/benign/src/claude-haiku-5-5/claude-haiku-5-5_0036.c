/* iot_telemetry.c - sensor logging, log rotation and status reporting
 * for an OpenWrt-based IoT gateway (musl libc, C99). */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define LOG_DIR         "/tmp/iot_telemetry"
#define LOG_FILE        LOG_DIR "/readings.log"
#define STATE_FILE      LOG_DIR "/state.txt"
#define ROTATE_BYTES    4096L
#define ROTATE_AGE_SEC  60
#define PRUNE_AGE_SEC   (3 * ROTATE_AGE_SEC)
#define RUN_SECONDS     120
#define SLEEP_SECONDS   5
#define SAMPLES         32
#define IO_TIMEOUT_MS  1500
#define HTTP_PORT       80
#define TELEMETRY_PORT  9000

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static uint64_t rng_state = 0xeecea3fcc1b3ULL;

static double next_rand(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (double)(rng_state >> 11) / 9007199254740992.0; /* 2^53 */
}

static void gen_readings(double *v, int n)
{
    for (int i = 0; i < n; i++) {
        v[i] = 20.0 + 5.0 * next_rand() + 0.5 * (next_rand() - 0.5);
    }
}

static void stats(const double *v, int n, double *mean, double *sd)
{
    double sum = 0.0, var = 0.0;
    for (int i = 0; i < n; i++) sum += v[i];
    *mean = sum / n;
    for (int i = 0; i < n; i++) {
        double d = v[i] - *mean;
        var += d * d;
    }
    *sd = (n > 1) ? __builtin_sqrt(var / (n - 1)) : 0.0;
}

static uint32_t file_crc(const char *path)
{
    FILE *f = fopen(path, "rb");
    uint32_t crc = 0xFFFFFFFFu;
    unsigned char buf[256];
    size_t n;

    if (!f) return 0;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        for (size_t i = 0; i < n; i++) {
            crc ^= buf[i];
            for (int k = 0; k < 8; k++)
                crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
        }
    }
    fclose(f);
    return ~crc;
}

static void ensure_dir(void)
{
    mkdir(LOG_DIR, 0755); /* EEXIST is fine */
}

static int append_line(const char *path, const char *line)
{
    FILE *f = fopen(path, "a");
    if (!f) return -1;
    fputs(line, f);
    fclose(f);
    return 0;
}

static unsigned load_state_iter(void)
{
    unsigned v = 0, val = 0;
    char key[16];
    FILE *f = fopen(STATE_FILE, "r");
    if (!f) return 0;
    while (fscanf(f, "%15s %u", key, &val) == 2) {
        if (strcmp(key, "iter") == 0) v = val;
    }
    fclose(f);
    return v;
}

static void save_state(unsigned iter, uint32_t crc, double mean)
{
    FILE *f = fopen(STATE_FILE, "w");
    if (!f) return;
    fprintf(f, "iter %u\ncrc %08lx\nmean %.3f\n",
            iter, (unsigned long)crc, mean);
    fclose(f);
}

static void rotate_logs(time_t now)
{
    struct stat st;
    int too_big = 0, too_old = 0;
    FILE *f;

    if (stat(LOG_FILE, &st) != 0 || st.st_size == 0) return;
    too_big = st.st_size > ROTATE_BYTES;

    f = fopen(LOG_FILE, "r");
    if (f) {
        char line[128];
        long first = 0;
        if (fgets(line, sizeof line, f) && sscanf(line, "%ld", &first) == 1)
            too_old = (now - (time_t)first) > ROTATE_AGE_SEC;
        fclose(f);
    }

    if (!too_big && !too_old) return;

    {
        char dst[256];
        snprintf(dst, sizeof dst, "%s/readings.%ld.log", LOG_DIR, (long)now);
        rename(LOG_FILE, dst);
    }
}

static void prune_rotated(time_t now)
{
    DIR *d = opendir(LOG_DIR);
    struct dirent *e;

    if (!d) return;
    while ((e = readdir(d)) != NULL) {
        char path[300];
        struct stat st;

        if (strncmp(e->d_name, "readings.", 9) != 0) continue;
        if (strcmp(e->d_name, "readings.log") == 0) continue;
        if (strstr(e->d_name, ".log") == NULL) continue;

        snprintf(path, sizeof path, "%s/%s", LOG_DIR, e->d_name);
        if (stat(path, &st) == 0 && (now - st.st_mtime) > PRUNE_AGE_SEC)
            unlink(path);
    }
    closedir(d);
}

static int make_addr(const char *ip, int port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons((uint16_t)port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static int set_nonblock(int fd, int on)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) return -1;
    return fcntl(fd, F_SETFL, on ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK));
}

static int tcp_connect(const struct sockaddr *sa, socklen_t salen, int timeout_ms)
{
    struct timeval tv, io;
    fd_set wfds;
    int err = 0;
    socklen_t el = sizeof err;
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);

    if (fd < 0) return -1;
    if (set_nonblock(fd, 1) < 0) { close(fd); return -1; }

    if (connect(fd, sa, salen) < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    FD_ZERO(&wfds);
    FD_SET(fd, &wfds);
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
        close(fd);
        return -1;
    }
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) < 0 || err != 0) {
        close(fd);
        return -1;
    }

    set_nonblock(fd, 0);
    io.tv_sec = timeout_ms / 1000;
    io.tv_usec = (timeout_ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
    return fd;
}

/* Sends a simple HTTP/1.0 GET and returns the status code, or -1. */
static int http_get(int fd, const char *host)
{
    char req[256];
    char buf[513];
    ssize_t r;
    int n = snprintf(req, sizeof req,
                     "GET / HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: iot-telemetry/1.0\r\n"
                     "Connection: close\r\n\r\n", host);

    if (n <= 0 || n >= (int)sizeof req) return -1;
    if (send(fd, req, (size_t)n, 0) < 0) return -1;

    r = recv(fd, buf, 512, 0);
    if (r <= 0) return -1;
    buf[r] = '\0';
    if (r >= 12 && strncmp(buf, "HTTP/", 5) == 0)
        return atoi(buf + 9);
    return -1;
}

static void udp_send(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    int fd;

    if (make_addr(ip, TELEMETRY_PORT, &sa) < 0) return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;
    sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static void network_round(unsigned seq, double temp)
{
    char payload[96];
    size_t i;

    snprintf(payload, sizeof payload, "dev=gw01 seq=%u temp=%.2f\n", seq, temp);

    for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
        struct sockaddr_in sa;
        int fd;

        udp_send(internal_hosts[i], payload);
        if (make_addr(internal_hosts[i], HTTP_PORT, &sa) < 0) continue;
        fd = tcp_connect((struct sockaddr *)&sa, sizeof sa, IO_TIMEOUT_MS);
        if (fd >= 0) {
            http_get(fd, internal_hosts[i]);
            close(fd);
        }
    }

    for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
        struct addrinfo hints, *res = NULL;
        int fd;

        memset(&hints, 0, sizeof hints);
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        if (getaddrinfo(external_hosts[i], "80", &hints, &res) != 0 || !res)
            continue;

        fd = tcp_connect(res->ai_addr, res->ai_addrlen, IO_TIMEOUT_MS);
        freeaddrinfo(res);
        if (fd >= 0) {
            http_get(fd, external_hosts[i]);
            close(fd);
        }
    }
}

int main(void)
{
    time_t start = time(NULL);
    unsigned iter;

    ensure_dir();
    iter = load_state_iter();

    for (;;) {
        time_t now = time(NULL);
        double vals[SAMPLES], mean, sd;
        char line[128];
        uint32_t crc;
        time_t left;

        if (now - start >= RUN_SECONDS) break;

        iter++;

        gen_readings(vals, SAMPLES);
        stats(vals, SAMPLES, &mean, &sd);

        snprintf(line, sizeof line, "%ld,%.3f,%.3f\n", (long)now, mean, sd);
        append_line(LOG_FILE, line);

        rotate_logs(now);
        prune_rotated(now);

        crc = file_crc(LOG_FILE);
        save_state(iter, crc, mean);

        network_round(iter, mean);

        left = RUN_SECONDS - (time(NULL) - start);
        if (left <= 0) break;
        sleep((unsigned int)(left < SLEEP_SECONDS ? left : SLEEP_SECONDS));
    }

    return 0;
}
