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
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    5
#define IO_TIMEOUT_SEC    2
#define TELEMETRY_PORT    9001
#define HTTP_BUF_SIZE     2048
#define READINGS_N        64
#define LOG_ROTATE_BYTES  4096
#define MANIFEST_EVERY    6

#define LOG_PATH      "/tmp/iot_telemetry.log"
#define LOG_PATH_OLD  "/tmp/iot_telemetry.log.1"
#define STATE_PATH    "/tmp/iot_state.txt"

static const char *internal_ips[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
static const char *manifest_host = "example.com";
static const char *manifest_path = "/manifest.json";

/* Non-blocking connect with a bounded wait. Returns a blocking socket or -1. */
static int connect_with_timeout(int family, const struct sockaddr *sa,
                                socklen_t salen, int timeout_sec)
{
    int fd = socket(family, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, sa, salen);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t errlen = sizeof(err);

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;

        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &errlen);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);

    {
        struct timeval tv;
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    }
    return fd;
}

/* Resolves host (name or IPv4 literal) and connects to the first usable address. */
static int connect_host(const char *host, const char *port, int timeout_sec)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *ai;
    int fd = -1;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0) {
        return -1;
    }
    for (ai = res; ai != NULL && fd < 0; ai = ai->ai_next) {
        fd = connect_with_timeout(ai->ai_family, ai->ai_addr, ai->ai_addrlen,
                                  timeout_sec);
    }
    freeaddrinfo(res);
    return fd;
}

/* Resolves a name only. Returns 1 on success, 0 on failure. */
static int resolve_host(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0) {
        return 0;
    }
    freeaddrinfo(res);
    return 1;
}

/* Performs a small HTTP/1.1 GET and stores the response. Returns bytes read or -1. */
static long http_get(const char *host, const char *path, char *out, size_t outlen)
{
    char req[512];
    size_t total = 0;
    ssize_t r;
    int n;
    int fd = connect_host(host, "80", IO_TIMEOUT_SEC);

    if (fd < 0) {
        return -1;
    }

    n = snprintf(req, sizeof(req),
                 "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: telemetry-agent/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n < 0 || (size_t)n >= sizeof(req) || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    while (total + 1 < outlen) {
        r = recv(fd, out + total, outlen - total - 1, 0);
        if (r <= 0) {
            break;
        }
        total += (size_t)r;
    }
    out[total] = '\0';
    close(fd);
    return (long)total;
}

/* Fire-and-forget UDP telemetry datagram. Errors are ignored by design. */
static void send_udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in dst;
    int fd;

    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &dst.sin_addr) != 1) {
        return;
    }

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return;
    }
    (void)sendto(fd, payload, strlen(payload), 0,
                 (struct sockaddr *)&dst, sizeof(dst));
    close(fd);
}

/* Fletcher-16 checksum, used as a cheap integrity tag for readings. */
static uint16_t fletcher16(const unsigned char *data, size_t len)
{
    uint32_t s1 = 0;
    uint32_t s2 = 0;
    size_t i;

    for (i = 0; i < len; i++) {
        s1 = (s1 + data[i]) % 255;
        s2 = (s2 + s1) % 255;
    }
    return (uint16_t)((s2 << 8) | s1);
}

/* Extracts the value of "version" from a JSON-like manifest body. */
static int parse_manifest_version(const char *body, char *ver, size_t vlen)
{
    const char *key = strstr(body, "\"version\"");
    const char *open;
    const char *close;

    if (key == NULL) {
        return 0;
    }
    open = strchr(key + strlen("\"version\""), '"');
    if (open == NULL) {
        return 0;
    }
    close = strchr(open + 1, '"');
    if (close == NULL || (size_t)(close - open - 1) >= vlen) {
        return 0;
    }
    memcpy(ver, open + 1, (size_t)(close - open - 1));
    ver[close - open - 1] = '\0';
    return 1;
}

static void load_state(char *version, size_t vlen)
{
    FILE *fp = fopen(STATE_PATH, "r");
    char line[128];

    if (fp == NULL) {
        return;
    }
    while (fgets(line, sizeof(line), fp) != NULL) {
        line[strcspn(line, "\r\n")] = '\0';
        if (strncmp(line, "version=", 8) == 0) {
            strncpy(version, line + 8, vlen - 1);
            version[vlen - 1] = '\0';
        }
    }
    fclose(fp);
}

static void save_state(const char *version, unsigned iter)
{
    FILE *fp = fopen(STATE_PATH, "w");

    if (fp == NULL) {
        return;
    }
    fprintf(fp, "version=%s\niter=%u\n", version, iter);
    fclose(fp);
}

/* Rotates the telemetry log to a single backup file inside /tmp when it grows too large. */
static void rotate_log_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) != 0) {
        return;
    }
    if (st.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_PATH_OLD);
        rename(LOG_PATH, LOG_PATH_OLD);
    }
}

static void append_log(const char *line)
{
    FILE *fp = fopen(LOG_PATH, "a");

    if (fp == NULL) {
        return;
    }
    fputs(line, fp);
    fclose(fp);
}

/* Reads the log back and returns the number of lines it contains. */
static unsigned count_log_lines(void)
{
    FILE *fp = fopen(LOG_PATH, "r");
    char line[256];
    unsigned count = 0;

    if (fp == NULL) {
        return 0;
    }
    while (fgets(line, sizeof(line), fp) != NULL) {
        count++;
    }
    fclose(fp);
    return count;
}

/* Downloads only the manifest and records any version change. Nothing is written to firmware paths. */
static void check_manifest(char *last_version, size_t vlen)
{
    static char body[HTTP_BUF_SIZE];
    char version[64];
    const char *content;
    long got;

    got = http_get(manifest_host, manifest_path, body, sizeof(body));
    if (got <= 0) {
        return;
    }
    content = strstr(body, "\r\n\r\n");
    if (content == NULL) {
        return;
    }
    content += 4;

    if (parse_manifest_version(content, version, sizeof(version))) {
        if (strcmp(version, last_version) != 0) {
            char line[160];
            snprintf(line, sizeof(line), "manifest version changed: %s -> %s\n",
                     last_version, version);
            append_log(line);
            strncpy(last_version, version, vlen - 1);
            last_version[vlen - 1] = '\0';
        }
    }
}

/* One pass of the device task: CPU work, local file I/O, network activity. */
static void run_iteration(unsigned iter, char *last_version, size_t vlen)
{
    static unsigned char readings_raw[READINGS_N * sizeof(double)];
    double readings[READINGS_N];
    double mean = 0.0;
    double variance = 0.0;
    double diff;
    uint16_t checksum;
    char line[256];
    char stamp[32];
    char payload[128];
    static char body[HTTP_BUF_SIZE];
    time_t now = time(NULL);
    size_t i;
    unsigned lines;

    /* CPU work: synthetic sensor readings, statistics and a checksum. */
    for (i = 0; i < READINGS_N; i++) {
        readings[i] = (double)(rand() % 1000) / 10.0;
        mean += readings[i];
    }
    mean /= READINGS_N;
    for (i = 0; i < READINGS_N; i++) {
        diff = readings[i] - mean;
        variance += diff * diff;
    }
    variance /= READINGS_N;
    memcpy(readings_raw, readings, sizeof(readings));
    checksum = fletcher16(readings_raw, sizeof(readings_raw));

    /* Disk: rotate if needed, append a record, read the log back. */
    rotate_log_if_needed();
    strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", localtime(&now));
    snprintf(line, sizeof(line), "%s iter=%u mean=%.2f var=%.2f crc=%04x\n",
             stamp, iter, mean, variance, (unsigned)checksum);
    append_log(line);
    lines = count_log_lines();

    /* Telemetry to internal devices. */
    snprintf(payload, sizeof(payload), "telemetry iter=%u mean=%.2f lines=%u\n",
             iter, mean, lines);
    for (i = 0; i < sizeof(internal_ips) / sizeof(internal_ips[0]); i++) {
        int fd;

        send_udp_telemetry(internal_ips[i], payload);

        fd = connect_host(internal_ips[i], "80", IO_TIMEOUT_SEC);
        if (fd >= 0) {
            close(fd);
        }
    }
    http_get("192.168.1.1", "/status", body, sizeof(body));

    /* External hosts: DNS lookup, then HTTP GET on port 80. */
    for (i = 0; i < sizeof(external_hosts) / sizeof(external_hosts[0]); i++) {
        if (resolve_host(external_hosts[i])) {
            http_get(external_hosts[i], "/", body, sizeof(body));
        }
    }

    /* Periodic manifest check, download only. */
    if (iter % MANIFEST_EVERY == 0) {
        check_manifest(last_version, vlen);
    }

    /* Occasional cleanup of the rotated backup inside /tmp. */
    if (iter % 10 == 0) {
        remove(LOG_PATH_OLD);
    }

    save_state(last_version, iter);
}

int main(void)
{
    time_t start = time(NULL);
    char last_version[64] = "none";
    unsigned iter = 0;

    srand((unsigned)start);
    load_state(last_version, sizeof(last_version));

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        double left;
        unsigned wait;

        iter++;
        run_iteration(iter, last_version, sizeof(last_version));

        left = RUN_SECONDS - difftime(time(NULL), start);
        if (left <= 0) {
            break;
        }
        wait = (left < LOOP_SLEEP_SEC) ? (unsigned)left + 1 : LOOP_SLEEP_SEC;
        sleep(wait);
    }
    return 0;
}
