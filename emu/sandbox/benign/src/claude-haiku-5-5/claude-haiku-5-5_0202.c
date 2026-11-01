#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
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

#define RUN_SECONDS       120
#define SLEEP_SECONDS     5
#define IO_TIMEOUT_SEC    3
#define READINGS_PER_RUN  256
#define HTTP_BUF_SIZE     1024
#define LOG_ROTATE_BYTES  4096
#define STATE_FILE        "/tmp/iot_state.dat"
#define LOG_FILE          "/tmp/iot_readings.log"
#define LOG_ROTATED_FILE  "/tmp/iot_readings.log.1"
#define TELEMETRY_PORT    9999
#define MANIFEST_HOST     "example.com"
#define MANIFEST_PATH     "/manifest.json"
#define DEVICE_SEED       "2139f523b54e"
#define LOCAL_VERSION     "1.4.2"

static const char *internal_hosts[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};

static void set_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

/* Connect a TCP socket to an IPv4 address; returns fd or -1 */
static int tcp_connect_ip(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0)
        return -1;
    set_timeouts(fd);

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return -1;
    }
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void udp_telemetry(const char *ip, unsigned short port, const char *msg)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;
    set_timeouts(fd);

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof(sa));

    close(fd);
}

/* DNS lookup only; returns 0 if the name resolved */
static int resolve_host(const char *host)
{
    struct addrinfo hints, *res = NULL;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0)
        return -1;
    freeaddrinfo(res);
    return 0;
}

/* Simple HTTP/1.0 GET on port 80; body is stored in out. Returns bytes read or -1 */
static long http_get(const char *host, const char *path, char *out, size_t outsz)
{
    struct addrinfo hints, *res = NULL, *ai;
    char req[512];
    long total = 0;
    ssize_t n;
    int fd = -1;

    if (outsz == 0)
        return -1;
    out[0] = '\0';

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        set_timeouts(fd);
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0)
        return -1;

    snprintf(req, sizeof(req),
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/1.0\r\nConnection: close\r\n\r\n",
             path, host);
    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    while (total < (long)outsz - 1 &&
           (n = recv(fd, out + total, outsz - 1 - (size_t)total, 0)) > 0)
        total += (long)n;

    out[total] = '\0';
    close(fd);
    return total;
}

/* Extract the "version" value from a JSON-like manifest body */
static int parse_manifest_version(const char *body, char *ver, size_t vsz)
{
    const char *p = strstr(body, "\"version\"");
    size_t i = 0;

    if (p == NULL)
        return -1;
    p = strchr(p + 9, ':');
    if (p == NULL)
        return -1;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '"')
        p++;
    while (*p && *p != '"' && *p != ',' && *p != '}' && *p != '\r' && *p != '\n' && i < vsz - 1)
        ver[i++] = *p++;
    ver[i] = '\0';
    return i > 0 ? 0 : -1;
}

/* Download only the manifest and report whether a newer version is listed. Nothing is written. */
static void check_manifest(const char *local_version, char *out_version, size_t vsz)
{
    static char buf[HTTP_BUF_SIZE];
    char *body;
    long n;

    out_version[0] = '\0';
    n = http_get(MANIFEST_HOST, MANIFEST_PATH, buf, sizeof(buf));
    if (n <= 0)
        return;

    body = strstr(buf, "\r\n\r\n");
    body = body ? body + 4 : buf;

    if (parse_manifest_version(body, out_version, vsz) == 0) {
        if (strcmp(out_version, local_version) != 0) {
            FILE *fp = fopen(LOG_FILE, "a");
            if (fp) {
                fprintf(fp, "manifest: remote version %s differs from local %s (not downloaded)\n",
                        out_version, local_version);
                fclose(fp);
            }
        }
    }
}

/* Bitwise CRC-32 over a buffer */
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

/* Generate simulated sensor readings and compute simple statistics */
static void cpu_work(double *mean, double *stddev, unsigned long *crc)
{
    static double readings[READINGS_PER_RUN];
    double sum = 0.0, sq = 0.0;
    int i;

    for (i = 0; i < READINGS_PER_RUN; i++) {
        readings[i] = 20.0 + ((double)rand() / RAND_MAX) * 10.0;
        sum += readings[i];
    }
    *mean = sum / READINGS_PER_RUN;

    for (i = 0; i < READINGS_PER_RUN; i++) {
        double d = readings[i] - *mean;
        sq += d * d;
    }
    *stddev = sq / READINGS_PER_RUN;
    *stddev = *stddev > 0.0 ? *stddev * 0.5 : 0.0; /* cheap approximation */

    *crc = crc32_buf((const unsigned char *)readings, sizeof(readings));
}

/* Append a line to the log, rotating it to a single backup when it grows too large */
static long append_log(const char *line)
{
    FILE *fp;
    struct stat st;
    long size = 0;
    char last[256] = "";
    long lines = 0;

    if (stat(LOG_FILE, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_FILE, LOG_ROTATED_FILE);

    fp = fopen(LOG_FILE, "a");
    if (fp == NULL)
        return -1;
    fprintf(fp, "%s\n", line);
    fclose(fp);

    /* Read back to verify and count lines */
    fp = fopen(LOG_FILE, "r");
    if (fp == NULL)
        return -1;
    while (fgets(last, sizeof(last), fp) != NULL)
        lines++;
    if (fseek(fp, 0, SEEK_END) == 0)
        size = ftell(fp);
    fclose(fp);

    return lines * 1000L + (size % 1000L);
}

static void load_state(unsigned long *iter, char *version, size_t vsz)
{
    FILE *fp = fopen(STATE_FILE, "r");

    if (fp == NULL)
        return;
    if (fscanf(fp, "%lu", iter) != 1)
        *iter = 0;
    fclose(fp);
    (void)version;
    (void)vsz;
}

static void save_state(unsigned long iter, const char *version)
{
    FILE *fp = fopen(STATE_FILE, "w");

    if (fp == NULL)
        return;
    fprintf(fp, "%lu %s\n", iter, version);
    fclose(fp);
}

int main(void)
{
    time_t start = time(NULL);
    unsigned long iter = 0;
    char remote_version[64] = "";
    char line[384];
    char telemetry[128];
    static char http_buf[HTTP_BUF_SIZE];
    int i;

    signal(SIGPIPE, SIG_IGN);
    srand((unsigned)strtoul(DEVICE_SEED, NULL, 16));
    load_state(&iter, remote_version, sizeof(remote_version));

    while (time(NULL) - start < RUN_SECONDS) {
        double mean, stddev;
        unsigned long crc;
        int fd;
        long log_state;

        iter++;

        /* CPU work */
        cpu_work(&mean, &stddev, &crc);

        /* Disk activity */
        snprintf(line, sizeof(line), "iter=%lu mean=%.3f stddev=%.3f crc=%08lx",
                 iter, mean, stddev, crc);
        log_state = append_log(line);
        (void)log_state;

        /* Internal UDP telemetry and TCP connection attempts */
        snprintf(telemetry, sizeof(telemetry), "{\"dev\":\"iot-01\",\"iter\":%lu,\"mean\":%.2f}",
                 iter, mean);
        for (i = 0; i < 3; i++) {
            udp_telemetry(internal_hosts[i], TELEMETRY_PORT, telemetry);

            fd = tcp_connect_ip(internal_hosts[i], 80);
            if (fd >= 0)
                close(fd);
        }

        /* Simple HTTP request to an internal address */
        http_get("192.168.1.1", "/", http_buf, sizeof(http_buf));

        /* External DNS lookup followed by HTTP GET */
        for (i = 0; i < 3; i++) {
            if (resolve_host(external_hosts[i]) == 0)
                http_get(external_hosts[i], "/", http_buf, sizeof(http_buf));
        }

        /* Manifest check every few iterations */
        if (iter % 6 == 1)
            check_manifest(LOCAL_VERSION, remote_version, sizeof(remote_version));

        save_state(iter, LOCAL_VERSION);

        sleep(SLEEP_SECONDS);
    }

    save_state(iter, LOCAL_VERSION);
    return 0;
}
