/* telemetry_agent.c - periodic device telemetry and firmware manifest check for OpenWrt (musl) */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS      120
#define CONNECT_TIMEOUT  3
#define IO_TIMEOUT       3
#define DEVICE_SEED      0x199e83f8458cULL
#define LOG_PATH         "/tmp/iot_telemetry.log"
#define LOG_ROTATE_PATH  "/tmp/iot_telemetry.log.1"
#define STATE_PATH       "/tmp/iot_state.dat"
#define MANIFEST_PATH    "/tmp/fw_manifest.json"
#define LOG_ROTATE_BYTES (48 * 1024)
#define READINGS         256
#define RESP_MAX         8192
#define TELEMETRY_PORT   9999

static const char *int_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *ext_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static unsigned long long rng_state = DEVICE_SEED;

static unsigned int rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (unsigned int)(rng_state >> 33);
}

static void set_io_timeout(int fd, int seconds)
{
    struct timeval tv;
    tv.tv_sec = seconds;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Non-blocking connect bounded by CONNECT_TIMEOUT. Returns fd or -1. */
static int connect_timeout(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    fd_set wfds;
    struct timeval tv;
    socklen_t len = sizeof(int);
    int fd, flags, err = 0;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) < 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = CONNECT_TIMEOUT;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    set_io_timeout(fd, IO_TIMEOUT);
    return fd;
}

static int resolve_host(const char *host, char *out, size_t outlen)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, NULL, &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;

    sin = (struct sockaddr_in *)res->ai_addr;
    if (inet_ntop(AF_INET, &sin->sin_addr, out, outlen) == NULL) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

/* Plain HTTP/1.0 GET on port 80. Returns HTTP status or -1.
   If save_path is non-NULL, the response body is written there. */
static int http_get(const char *ip, const char *host, const char *path, const char *save_path)
{
    char req[512];
    static char buf[RESP_MAX];
    int fd, n, total = 0, status = -1;
    char *body;

    fd = connect_timeout(ip, 80);
    if (fd < 0)
        return -1;

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/1.2\r\nConnection: close\r\n\r\n",
             path, host);
    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    while (total < (int)sizeof buf - 1) {
        n = recv(fd, buf + total, sizeof buf - 1 - total, 0);
        if (n <= 0)
            break;
        total += n;
    }
    close(fd);
    buf[total] = '\0';

    sscanf(buf, "HTTP/%*d.%*d %d", &status);

    if (save_path != NULL && total > 0) {
        body = strstr(buf, "\r\n\r\n");
        if (body != NULL) {
            FILE *out;
            body += 4;
            out = fopen(save_path, "w");
            if (out != NULL) {
                fwrite(body, 1, (size_t)(total - (body - buf)), out);
                fclose(out);
            }
        }
    }
    return status;
}

static void send_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static void tcp_probe(const char *ip)
{
    int fd = connect_timeout(ip, 80);
    if (fd >= 0)
        close(fd);
}

static void compute_stats(const double *v, int n, double *mean, double *stddev)
{
    double sum = 0.0, sq = 0.0, d;
    int i;

    for (i = 0; i < n; i++)
        sum += v[i];
    *mean = sum / n;

    for (i = 0; i < n; i++) {
        d = v[i] - *mean;
        sq += d * d;
    }
    *stddev = sqrt(sq / n);
}

static unsigned int crc32_buf(const unsigned char *p, size_t len)
{
    unsigned int crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    return ~crc;
}

static void append_log(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (f != NULL) {
        fputs(line, f);
        fclose(f);
    }
}

static void rotate_logs(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_ROTATE_PATH);

    if (rng_next() % 4 == 0)
        remove(LOG_ROTATE_PATH);
}

/* Writes the state file, reads it back, and returns the stored iteration. */
static int save_and_load_state(int iteration, int last_status)
{
    FILE *f;
    int it = -1, st = -1;

    f = fopen(STATE_PATH, "w");
    if (f != NULL) {
        fprintf(f, "iteration=%d\nlast_status=%d\n", iteration, last_status);
        fclose(f);
    }

    f = fopen(STATE_PATH, "r");
    if (f != NULL) {
        if (fscanf(f, "iteration=%d last_status=%d", &it, &st) != 2)
            it = -1;
        fclose(f);
    }
    return it;
}

/* Downloads only the manifest into /tmp. Firmware is never touched. */
static int check_manifest(void)
{
    return http_get("172.50.0.1", "172.50.0.1", "/firmware/manifest.json", MANIFEST_PATH);
}

static void read_manifest_version(char *out, size_t outlen)
{
    FILE *f;
    char line[256];

    out[0] = '\0';
    f = fopen(MANIFEST_PATH, "r");
    if (f == NULL)
        return;
    while (fgets(line, sizeof line, f) != NULL) {
        char *p = strstr(line, "\"version\"");
        if (p != NULL) {
            strncpy(out, p, outlen - 1);
            out[outlen - 1] = '\0';
            break;
        }
    }
    fclose(f);
}

int main(void)
{
    time_t start = time(NULL);
    int iteration = 0;
    int last_status = -1;
    double readings[READINGS];
    char payload[128], line[256], version[64];
    char ip[INET_ADDRSTRLEN];
    double mean, stddev;
    unsigned int crc;
    int i, loaded;

    while ((long)(time(NULL) - start) < RUN_SECONDS) {

        /* CPU work: synthetic sensor readings, statistics, checksum */
        for (i = 0; i < READINGS; i++)
            readings[i] = 20.0 + (rng_next() % 1000) / 100.0;
        compute_stats(readings, READINGS, &mean, &stddev);
        crc = crc32_buf((const unsigned char *)readings, sizeof readings);

        /* Disk work: log append, rotation, state file round trip */
        snprintf(line, sizeof line,
                 "t=%ld it=%d mean=%.3f sd=%.3f crc=%08x\n",
                 (long)time(NULL), iteration, mean, stddev, crc);
        append_log(line);
        rotate_logs();
        loaded = save_and_load_state(iteration, last_status);

        /* UDP telemetry to internal endpoints */
        snprintf(payload, sizeof payload, "dev=iot-node it=%d mean=%.2f\n", iteration, mean);
        for (i = 0; i < 3; i++)
            send_telemetry(int_hosts[i], payload);

        /* TCP connection attempts and a simple HTTP request to internal endpoints */
        for (i = 0; i < 3; i++)
            tcp_probe(int_hosts[i]);
        last_status = http_get("192.168.1.1", "192.168.1.1", "/", NULL);

        /* Firmware manifest check, every 10 iterations */
        if (iteration % 10 == 0) {
            int ms = check_manifest();
            if (ms == 200) {
                read_manifest_version(version, sizeof version);
                snprintf(line, sizeof line, "manifest status=%d %s\n", ms, version);
                append_log(line);
            }
        }

        /* External hosts: DNS lookup, then HTTP GET on port 80 */
        for (i = 0; i < 3; i++) {
            if (resolve_host(ext_hosts[i], ip, sizeof ip) == 0)
                http_get(ip, ext_hosts[i], "/", NULL);
        }

        (void)loaded;
        iteration++;

        /* Jittered sleep, bounded to a few seconds */
        sleep(2 + rng_next() % 3);
    }

    return 0;
}
