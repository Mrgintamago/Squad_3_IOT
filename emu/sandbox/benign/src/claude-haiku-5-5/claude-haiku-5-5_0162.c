/* iot_telemetry.c - benign IoT device task simulation for OpenWrt (musl, C99). */
#define _POSIX_C_SOURCE 200112L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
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

#define RUN_SECONDS         120
#define LOOP_PAUSE_SEC      5
#define CONNECT_TIMEOUT_S   2
#define IO_TIMEOUT_S        2
#define HTTP_BUF_SIZE       2048
#define READINGS_PER_LOOP   256
#define LOG_PATH            "/tmp/iot_telemetry.log"
#define LOG_ROTATED_PATH    "/tmp/iot_telemetry.log.1"
#define STATE_PATH          "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES    (64L * 1024L)
#define UDP_TELEMETRY_PORT  9999
#define TCP_PROBE_PORT      8080
#define HTTP_PORT           80
#define FW_VERSION          "1.4.2"
#define VARIATION_SEED      0x69956e0c7d08ULL

static const char *const INTERNAL_HOSTS[] = {
    "172.50.0.1", "172.50.0.2", "192.168.1.1"
};

static const char *const EXTERNAL_HOSTS[] = {
    "www.google.com", "www.bing.com", "example.com"
};

static uint64_t rng_state = VARIATION_SEED;

static uint32_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static uint32_t crc32_update(uint32_t crc, const unsigned char *data, size_t len)
{
    size_t i;
    int k;

    crc = ~crc;
    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

/* ---------- Networking helpers ---------- */

static int resolve_ipv4(const char *host, unsigned short port, struct sockaddr_in *out)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    char portstr[8];
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(portstr, sizeof portstr, "%u", (unsigned)port);

    rc = getaddrinfo(host, portstr, &hints, &res);
    if (rc != 0 || res == NULL) {
        if (res)
            freeaddrinfo(res);
        return -1;
    }
    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

static int open_tcp(const struct sockaddr_in *dst)
{
    struct timeval tv;
    struct timeval to;
    fd_set wfds;
    socklen_t elen = sizeof(int);
    int fd, flags, rc, err = 0;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)dst, sizeof *dst);
    if (rc < 0 && errno != EINPROGRESS)
        goto fail;

    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        to.tv_sec = CONNECT_TIMEOUT_S;
        to.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &to) <= 0)
            goto fail;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0)
            goto fail;
    }

    fcntl(fd, F_SETFL, flags);

    tv.tv_sec = IO_TIMEOUT_S;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;

fail:
    close(fd);
    return -1;
}

static long http_get(const struct sockaddr_in *dst, const char *host,
                     const char *path, char *out, size_t outlen)
{
    char req[512];
    size_t total = 0;
    ssize_t n;
    int fd, len;

    if (outlen == 0)
        return -1;

    fd = open_tcp(dst);
    if (fd < 0)
        return -1;

    len = snprintf(req, sizeof req,
                   "GET %s HTTP/1.0\r\nHost: %s\r\n"
                   "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                   path, host);
    if (len < 0 || (size_t)len >= sizeof req) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)len, 0) != len) {
        close(fd);
        return -1;
    }

    while (total < outlen - 1) {
        n = recv(fd, out + total, outlen - 1 - total, 0);
        if (n <= 0)
            break;
        total += (size_t)n;
    }
    out[total] = '\0';
    close(fd);
    return (long)total;
}

/* ---------- Firmware manifest check (read-only) ---------- */

static int parse_manifest_version(const char *body, char *out, size_t outlen)
{
    const char *p = strstr(body, "\"version\"");
    size_t i = 0;

    if (!p)
        return -1;
    p = strchr(p + 9, '"');
    if (!p)
        return -1;
    p++;
    while (*p && *p != '"' && i + 1 < outlen)
        out[i++] = *p++;
    out[i] = '\0';
    return i > 0 ? 0 : -1;
}

static void check_firmware_manifest(void)
{
    struct sockaddr_in dst;
    char body[HTTP_BUF_SIZE];
    char remote[32];
    FILE *f;

    if (resolve_ipv4(INTERNAL_HOSTS[1], HTTP_PORT, &dst) != 0)
        return;
    if (http_get(&dst, INTERNAL_HOSTS[1], "/firmware/manifest.json",
                 body, sizeof body) <= 0)
        return;
    if (parse_manifest_version(body, remote, sizeof remote) != 0)
        return;

    f = fopen(LOG_PATH, "a");
    if (f) {
        fprintf(f, "# manifest remote=%s local=%s status=%s\n", remote, FW_VERSION,
                strcmp(remote, FW_VERSION) == 0 ? "current" : "update-available");
        fclose(f);
    }
}

/* ---------- Network traffic round ---------- */

static void network_round(void)
{
    struct sockaddr_in dst;
    char body[HTTP_BUF_SIZE];
    const char telemetry[] =
        "{\"dev\":\"router-01\",\"fw\":\"" FW_VERSION "\",\"status\":\"ok\"}";
    size_t i;
    int fd;

    /* UDP telemetry to internal collector */
    if (resolve_ipv4(INTERNAL_HOSTS[0], UDP_TELEMETRY_PORT, &dst) == 0) {
        fd = socket(AF_INET, SOCK_DGRAM, 0);
        if (fd >= 0) {
            (void)sendto(fd, telemetry, sizeof telemetry - 1, 0,
                         (const struct sockaddr *)&dst, sizeof dst);
            close(fd);
        }
    }

    /* TCP connection attempt to internal service */
    if (resolve_ipv4(INTERNAL_HOSTS[1], TCP_PROBE_PORT, &dst) == 0) {
        fd = open_tcp(&dst);
        if (fd >= 0)
            close(fd);
    }

    /* HTTP request to internal gateway */
    if (resolve_ipv4(INTERNAL_HOSTS[2], HTTP_PORT, &dst) == 0)
        (void)http_get(&dst, INTERNAL_HOSTS[2], "/status", body, sizeof body);

    /* DNS lookup followed by HTTP GET to external hosts */
    for (i = 0; i < sizeof EXTERNAL_HOSTS / sizeof EXTERNAL_HOSTS[0]; i++) {
        if (resolve_ipv4(EXTERNAL_HOSTS[i], HTTP_PORT, &dst) == 0)
            (void)http_get(&dst, EXTERNAL_HOSTS[i], "/", body, sizeof body);
    }
}

/* ---------- Sensor processing (CPU work) ---------- */

static void sensor_work(long seq)
{
    static double readings[READINGS_PER_LOOP];
    double sum = 0.0, sq = 0.0, mean, var;
    uint32_t crc;
    FILE *f;
    size_t i;

    for (i = 0; i < READINGS_PER_LOOP; i++)
        readings[i] = 20.0 + (double)(rng_next() % 10000u) / 100.0;

    for (i = 0; i < READINGS_PER_LOOP; i++)
        sum += readings[i];
    mean = sum / READINGS_PER_LOOP;

    for (i = 0; i < READINGS_PER_LOOP; i++) {
        double d = readings[i] - mean;
        sq += d * d;
    }
    var = sq / READINGS_PER_LOOP;

    crc = crc32_update(0, (const unsigned char *)readings, sizeof readings);

    f = fopen(LOG_PATH, "a");
    if (f) {
        fprintf(f, "%ld,%.3f,%.3f,%08lx\n", seq, mean, var, (unsigned long)crc);
        fclose(f);
    }
}

/* ---------- Disk activity under /tmp ---------- */

static void rotate_log_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_ROTATED_PATH);
}

static long count_log_lines(void)
{
    char line[128];
    long lines = 0;
    FILE *f = fopen(LOG_PATH, "r");

    if (!f)
        return -1;
    while (fgets(line, sizeof line, f))
        lines++;
    fclose(f);
    return lines;
}

static long load_state_iteration(void)
{
    long it = 0;
    FILE *f = fopen(STATE_PATH, "r");

    if (!f)
        return 0;
    if (fscanf(f, "iteration=%ld", &it) != 1)
        it = 0;
    fclose(f);
    return it;
}

static void save_state(long iteration, long lines)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "iteration=%ld\nlog_lines=%ld\n", iteration, lines);
    fclose(f);
}

/* ---------- Main ---------- */

int main(void)
{
    time_t start = time(NULL);
    long iteration = load_state_iteration();

    signal(SIGPIPE, SIG_IGN);

    for (;;) {
        long remaining;
        unsigned sleep_for;

        if (difftime(time(NULL), start) >= RUN_SECONDS)
            break;

        iteration++;

        rotate_log_if_needed();
        sensor_work(iteration);
        save_state(iteration, count_log_lines());
        check_firmware_manifest();
        network_round();

        if (iteration % 10 == 0)
            unlink(LOG_ROTATED_PATH);

        remaining = RUN_SECONDS - (long)difftime(time(NULL), start);
        if (remaining <= 0)
            break;

        sleep_for = remaining < LOOP_PAUSE_SEC ? (unsigned)remaining : LOOP_PAUSE_SEC;
        sleep(sleep_for);
    }

    return 0;
}
