#define _POSIX_C_SOURCE 200809L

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

#define RUN_SECONDS     120
#define IO_TIMEOUT_SEC  3
#define LOG_PATH        "/tmp/iot_telemetry.log"
#define LOG_ROTATED     "/tmp/iot_telemetry.log.1"
#define READINGS_PATH   "/tmp/iot_readings.csv"
#define STATE_PATH      "/tmp/iot_state.dat"
#define LOG_MAX_BYTES   65536L
#define READINGS_MAX    500
#define RESP_MAX        4096
#define DEVICE_SEED     0x7f91ba2acb37ULL

static const char *internal_hosts[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};
static const char *manifest_host = "example.com";
static const char *manifest_path = "/firmware/manifest.json";

static uint64_t rng_state;
static char g_resp[RESP_MAX];

static uint32_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state >> 16);
}

static uint32_t crc32_byte(uint32_t crc, uint8_t b)
{
    int k;
    crc ^= b;
    for (k = 0; k < 8; k++)
        crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    return crc;
}

static uint32_t fnv1a(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= (uint8_t)*s++;
        h *= 16777619u;
    }
    return h;
}

static void log_event(const char *tag, const char *msg)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%ld %s %s\n", (long)time(NULL), tag, msg);
    fclose(f);
}

static void rotate_logs_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) != 0)
        return;
    if ((long)st.st_size < LOG_MAX_BYTES)
        return;
    remove(LOG_ROTATED);
    rename(LOG_PATH, LOG_ROTATED);
}

static long load_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    long iter = 0;
    if (!f)
        return 0;
    if (fscanf(f, "%ld", &iter) != 1)
        iter = 0;
    fclose(f);
    return iter;
}

static void save_state(long iter)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "%ld\n", iter);
    fclose(f);
}

static int resolve(const char *host, int port, int socktype, struct addrinfo **res)
{
    struct addrinfo hints;
    char portstr[16];

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = socktype;
    snprintf(portstr, sizeof portstr, "%d", port);
    return getaddrinfo(host, portstr, &hints, res);
}

static void set_io_timeout(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_timeout(const char *host, int port, int socktype)
{
    struct addrinfo *res = NULL, *ai;
    int fd = -1;

    if (resolve(host, port, socktype, &res) != 0)
        return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        int s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        int flags, rc;

        if (s < 0)
            continue;

        flags = fcntl(s, F_GETFL, 0);
        fcntl(s, F_SETFL, flags | O_NONBLOCK);

        rc = connect(s, ai->ai_addr, ai->ai_addrlen);
        if (rc != 0 && errno == EINPROGRESS) {
            fd_set wfds;
            struct timeval tv;
            tv.tv_sec = IO_TIMEOUT_SEC;
            tv.tv_usec = 0;
            FD_ZERO(&wfds);
            FD_SET(s, &wfds);
            if (select(s + 1, NULL, &wfds, NULL, &tv) > 0) {
                int err = 0;
                socklen_t len = sizeof err;
                getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &len);
                rc = err ? -1 : 0;
            } else {
                rc = -1;
            }
        }

        if (rc == 0) {
            fcntl(s, F_SETFL, flags);
            set_io_timeout(s);
            fd = s;
            break;
        }
        close(s);
    }

    freeaddrinfo(res);
    return fd;
}

static void udp_send(const char *ip, int port, const char *payload)
{
    struct addrinfo *res = NULL;
    int fd;

    if (resolve(ip, port, SOCK_DGRAM, &res) != 0)
        return;

    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0) {
        set_io_timeout(fd);
        sendto(fd, payload, strlen(payload), 0, res->ai_addr, res->ai_addrlen);
        close(fd);
    }
    freeaddrinfo(res);
}

static int http_get(const char *host, const char *path, char *buf, size_t cap)
{
    char req[512];
    size_t total = 0;
    ssize_t n;
    int fd;

    fd = connect_timeout(host, 80, SOCK_STREAM);
    if (fd < 0)
        return -1;

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);

    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    while (total + 1 < cap &&
           (n = recv(fd, buf + total, cap - 1 - total, 0)) > 0)
        total += (size_t)n;

    buf[total] = '\0';
    close(fd);
    return (int)total;
}

static void sensor_cycle(long iter)
{
    int32_t samples[64];
    long sum = 0, sumsq = 0, mean, var;
    uint32_t crc = 0xFFFFFFFFu;
    FILE *f;
    int i;

    for (i = 0; i < 64; i++) {
        samples[i] = 200 + (int32_t)(rng_next() % 100) - 50;
        sum += samples[i];
        sumsq += (long)samples[i] * samples[i];
        crc = crc32_byte(crc, (uint8_t)(samples[i] & 0xff));
        crc = crc32_byte(crc, (uint8_t)((samples[i] >> 8) & 0xff));
    }
    crc ^= 0xFFFFFFFFu;

    mean = sum / 64;
    var = sumsq / 64 - mean * mean;

    f = fopen(READINGS_PATH, "a");
    if (f) {
        fprintf(f, "%ld,%ld,%ld,%08lx,%ld\n",
                (long)time(NULL), mean, var, (unsigned long)crc, iter);
        fclose(f);
    }
}

static void readback_readings(void)
{
    FILE *f = fopen(READINGS_PATH, "r");
    char line[128], last[128] = "";
    char msg[192];
    long lines = 0;

    if (!f)
        return;

    while (fgets(line, sizeof line, f)) {
        lines++;
        memcpy(last, line, sizeof last);
    }
    fclose(f);

    last[strcspn(last, "\r\n")] = '\0';
    snprintf(msg, sizeof msg, "readback lines=%ld last=[%s]", lines, last);
    log_event("DISK", msg);

    if (lines > READINGS_MAX) {
        remove(READINGS_PATH);
        log_event("DISK", "readings file rotated");
    }
}

static void internal_cycle(long iter)
{
    char payload[96], msg[160];
    int i;

    for (i = 0; i < 3; i++) {
        int fd;

        snprintf(payload, sizeof payload,
                 "dev=edge-node id=%ld seq=%ld", (long)i, iter);
        udp_send(internal_hosts[i], 9999, payload);

        fd = connect_timeout(internal_hosts[i], 8080, SOCK_STREAM);
        if (fd >= 0) {
            close(fd);
            snprintf(msg, sizeof msg, "tcp ok host=%s", internal_hosts[i]);
        } else {
            snprintf(msg, sizeof msg, "tcp fail host=%s", internal_hosts[i]);
        }
        log_event("NET", msg);

        if (http_get(internal_hosts[i], "/status", g_resp, sizeof g_resp) > 0)
            log_event("NET", "http status ok");
        else
            log_event("NET", "http status unavailable");
    }
}

static void external_cycle(void)
{
    char msg[160];
    int i;

    for (i = 0; i < 3; i++) {
        struct addrinfo *res = NULL;
        char ip[INET_ADDRSTRLEN] = "?";
        int n;

        if (resolve(external_hosts[i], 80, SOCK_STREAM, &res) != 0) {
            snprintf(msg, sizeof msg, "dns fail host=%s", external_hosts[i]);
            log_event("NET", msg);
            continue;
        }

        inet_ntop(AF_INET, &((struct sockaddr_in *)res->ai_addr)->sin_addr,
                  ip, sizeof ip);
        freeaddrinfo(res);

        n = http_get(external_hosts[i], "/", g_resp, sizeof g_resp);
        if (n > 12 && strncmp(g_resp, "HTTP/", 5) == 0)
            snprintf(msg, sizeof msg, "get host=%s ip=%s status=%.3s",
                     external_hosts[i], ip, g_resp + 9);
        else
            snprintf(msg, sizeof msg, "get host=%s ip=%s no-response",
                     external_hosts[i], ip);
        log_event("NET", msg);
    }
}

static void firmware_check(long iter)
{
    char version[32] = "unknown";
    char path[96], prev[96], msg[160];
    char *body, *v, *q, *e;
    int n, fd;

    n = http_get(manifest_host, manifest_path, g_resp, sizeof g_resp);
    if (n <= 0) {
        log_event("FW", "manifest unavailable");
        return;
    }

    body = strstr(g_resp, "\r\n\r\n");
    body = body ? body + 4 : g_resp;

    v = strstr(body, "\"version\"");
    if (v) {
        q = strchr(v + 9, '"');
        if (q) {
            q++;
            e = strchr(q, '"');
            if (e && (size_t)(e - q) < sizeof version) {
                memcpy(version, q, (size_t)(e - q));
                version[e - q] = '\0';
            }
        }
    }

    /* Keep only the most recent manifest snapshot; never overwrite an existing file. */
    if (iter > 3) {
        snprintf(prev, sizeof prev, "/tmp/iot_fw_manifest_%ld.json", iter - 3);
        remove(prev);
    }
    snprintf(path, sizeof path, "/tmp/iot_fw_manifest_%ld.json", iter);
    fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd >= 0) {
        size_t len = strlen(body);
        if (write(fd, body, len) < 0)
            log_event("FW", "manifest save failed");
        close(fd);
    }

    snprintf(msg, sizeof msg, "version=%s fnv=%08lx",
             version, (unsigned long)fnv1a(body));
    log_event("FW", msg);
}

int main(void)
{
    time_t start = time(NULL), now;
    long iteration, remaining;
    unsigned delay;

    signal(SIGPIPE, SIG_IGN);

    rng_state = DEVICE_SEED ^ ((uint64_t)start << 16);
    if (rng_state == 0)
        rng_state = 1;

    iteration = load_state();
    log_event("BOOT", "agent started");

    while ((now = time(NULL)) - start < RUN_SECONDS) {
        iteration++;

        rotate_logs_if_needed();
        sensor_cycle(iteration);
        readback_readings();
        internal_cycle(iteration);
        external_cycle();
        if (iteration % 3 == 0)
            firmware_check(iteration);
        save_state(iteration);

        remaining = RUN_SECONDS - (long)(time(NULL) - start);
        if (remaining <= 0)
            break;

        delay = 2 + rng_next() % 4;
        if ((long)delay > remaining)
            delay = (unsigned)remaining;
        sleep(delay);
    }

    log_event("EXIT", "done");
    return 0;
}
