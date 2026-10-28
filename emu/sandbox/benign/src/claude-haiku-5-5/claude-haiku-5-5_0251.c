/*
 * iot_telemetry.c - sensor logging and telemetry agent for an OpenWrt device.
 * Writes a local device log, samples readings, reports telemetry to the
 * local collector, and periodically syncs the log to the server.
 */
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

#define BASE_DIR        "/tmp/iotdev"
#define LOG_PATH        BASE_DIR "/device.log"
#define STATE_PATH      BASE_DIR "/state.dat"
#define READINGS_PATH   BASE_DIR "/readings.csv"
#define RUN_SECONDS     120
#define ITER_SLEEP_SEC  5
#define IO_TIMEOUT_SEC  2
#define MAX_LOG_BYTES   65536L
#define MAX_READ_BYTES  32768L
#define SAMPLE_COUNT    16
#define TELEMETRY_PORT  9999
#define SERVER_PORT     8080
#define VARIATION_SEED  "07cb6e247a0e"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
static const char *server_ip = "172.50.0.1";

static uint32_t rng_state = 2463534242u;

/* ---------- small utilities ---------- */

static uint32_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}

static uint16_t fletcher16(const unsigned char *data, size_t len)
{
    uint32_t s1 = 0, s2 = 0;
    size_t i;

    for (i = 0; i < len; i++) {
        s1 = (s1 + data[i]) % 255;
        s2 = (s2 + s1) % 255;
    }
    return (uint16_t)((s2 << 8) | s1);
}

static int ensure_dir(const char *path)
{
    if (mkdir(path, 0755) != 0 && errno != EEXIST)
        return -1;
    return 0;
}

static void log_line(const char *msg)
{
    char stamp[32];
    time_t now = time(NULL);
    struct tm *tm_now = localtime(&now);
    FILE *fp;

    if (tm_now)
        strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M:%S", tm_now);
    else
        snprintf(stamp, sizeof stamp, "unknown");

    fp = fopen(LOG_PATH, "a");
    if (!fp)
        return;
    fprintf(fp, "[%s] %s\n", stamp, msg);
    fclose(fp);
}

/* Rotate a file inside BASE_DIR once it grows past max_bytes. */
static void rotate_if_needed(const char *path, long max_bytes)
{
    struct stat st;
    char rotated[256];

    if (stat(path, &st) != 0 || st.st_size < max_bytes)
        return;
    snprintf(rotated, sizeof rotated, "%s.1", path);
    remove(rotated);
    rename(path, rotated);
}

static void cleanup_old_files(void)
{
    remove(BASE_DIR "/readings.csv.1");
    remove(BASE_DIR "/device.log.1");
}

/* ---------- local state and sensor data ---------- */

static int load_state(void)
{
    FILE *fp = fopen(STATE_PATH, "r");
    int iter = 0;

    if (!fp)
        return 0;
    if (fscanf(fp, "iter=%d", &iter) != 1)
        iter = 0;
    fclose(fp);
    return iter;
}

static void save_state(int iter, int last_status)
{
    FILE *fp = fopen(STATE_PATH, "w");

    if (!fp)
        return;
    fprintf(fp, "iter=%d\nlast_sync_status=%d\n", iter, last_status);
    fclose(fp);
}

static void sample_readings(void)
{
    FILE *fp = fopen(READINGS_PATH, "a");
    time_t now = time(NULL);
    int i;

    if (!fp)
        return;
    for (i = 0; i < SAMPLE_COUNT; i++) {
        double value = 20.0 + (rng_next() % 1000) / 100.0;   /* 20.00 - 29.99 */
        fprintf(fp, "%ld,temp%d,%.2f\n", (long)now, i % 4, value);
    }
    fclose(fp);
}

/* Read the readings file back, compute simple statistics and a checksum. */
static void analyze_readings(void)
{
    FILE *fp = fopen(READINGS_PATH, "r");
    char line[128];
    char msg[192];
    double sum = 0.0, sumsq = 0.0;
    long count = 0;
    uint16_t chk = 0;

    if (!fp)
        return;
    while (fgets(line, sizeof line, fp)) {
        long ts;
        double v;
        char sensor[16];

        if (sscanf(line, "%ld,%15[^,],%lf", &ts, sensor, &v) == 3) {
            sum += v;
            sumsq += v * v;
            count++;
        }
        chk ^= fletcher16((const unsigned char *)line, strlen(line));
    }
    fclose(fp);

    if (count > 0) {
        double mean = sum / (double)count;
        double var = sumsq / (double)count - mean * mean;
        snprintf(msg, sizeof msg,
                 "readings n=%ld mean=%.3f var=%.4f chk=%04x",
                 count, mean, var, (unsigned)chk);
        log_line(msg);
    }
}

/* ---------- networking ---------- */

static void set_socket_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Connect with a bounded timeout; returns a blocking socket or -1. */
static int tcp_connect(const char *ip, int port)
{
    struct sockaddr_in sa;
    fd_set wfds;
    struct timeval tv;
    socklen_t elen = sizeof(int);
    int fd, flags, rc, err = 0;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = IO_TIMEOUT_SEC;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    set_socket_timeouts(fd);
    return fd;
}

static int udp_send(const char *ip, int port, const char *data)
{
    struct sockaddr_in sa;
    ssize_t n;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    set_socket_timeouts(fd);

    n = sendto(fd, data, strlen(data), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return n < 0 ? -1 : 0;
}

/* Send a prepared HTTP request and return the status code, or -1. */
static int http_exchange(const char *ip, int port, const char *request,
                         size_t reqlen, char *resp, size_t resp_len)
{
    size_t sent = 0, total = 0;
    ssize_t n;
    int fd, status = -1;

    fd = tcp_connect(ip, port);
    if (fd < 0)
        return -1;

    while (sent < reqlen) {
        n = send(fd, request + sent, reqlen - sent, 0);
        if (n <= 0) {
            close(fd);
            return -1;
        }
        sent += (size_t)n;
    }

    while (total + 1 < resp_len) {
        n = recv(fd, resp + total, resp_len - 1 - total, 0);
        if (n <= 0)
            break;
        total += (size_t)n;
    }
    resp[total] = '\0';
    close(fd);

    if (total >= 12 && strncmp(resp, "HTTP/", 5) == 0)
        status = atoi(resp + 9);
    return status;
}

static int http_get(const char *ip, const char *host, const char *path,
                    char *resp, size_t resp_len)
{
    char req[512];
    int n;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\n"
                 "Host: %s\r\n"
                 "User-Agent: iot-telemetry/1.2\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n < 0 || (size_t)n >= sizeof req)
        return -1;
    return http_exchange(ip, 80, req, (size_t)n, resp, resp_len);
}

/* Resolve an IPv4 address for host; returns 0 on success. */
static int resolve_ipv4(const char *host, char *out, size_t outlen)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sa;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;

    sa = (struct sockaddr_in *)res->ai_addr;
    if (!inet_ntop(AF_INET, &sa->sin_addr, out, (socklen_t)outlen)) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

/* Upload the tail of the device log to the collection server. */
static int sync_log_to_server(void)
{
    static char body[1024];
    static char req[2048];
    static char resp[512];
    FILE *fp = fopen(LOG_PATH, "rb");
    long size;
    size_t n;
    int hdr, status;

    if (!fp)
        return -1;

    fseek(fp, 0, SEEK_END);
    size = ftell(fp);
    fseek(fp, size > (long)sizeof body ? size - (long)sizeof body : 0L, SEEK_SET);
    n = fread(body, 1, sizeof body, fp);
    fclose(fp);

    hdr = snprintf(req, sizeof req,
                   "POST /sync HTTP/1.0\r\n"
                   "Host: %s\r\n"
                   "Content-Type: text/plain\r\n"
                   "Content-Length: %lu\r\n"
                   "Connection: close\r\n\r\n",
                   server_ip, (unsigned long)n);
    if (hdr < 0 || (size_t)hdr + n > sizeof req)
        return -1;

    memcpy(req + hdr, body, n);
    status = http_exchange(server_ip, SERVER_PORT, req, (size_t)hdr + n,
                           resp, sizeof resp);
    return status;
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    uint32_t seed = 5381;
    const char *p;
    int iter, last_status = -1, i;
    char msg[256];
    char resp[1024];

    for (p = VARIATION_SEED; *p; p++)
        seed = seed * 33u + (unsigned char)*p;
    rng_state = seed ^ (uint32_t)start;
    if (rng_state == 0)
        rng_state = 1;

    if (ensure_dir(BASE_DIR) != 0)
        return 0;

    iter = load_state();
    log_line("agent started");

    for (;;) {
        double elapsed = difftime(time(NULL), start);
        int remaining;

        if (elapsed >= RUN_SECONDS)
            break;

        iter++;
        snprintf(msg, sizeof msg, "iteration %d begin", iter);
        log_line(msg);

        rotate_if_needed(LOG_PATH, MAX_LOG_BYTES);
        rotate_if_needed(READINGS_PATH, MAX_READ_BYTES);
        if (iter % 5 == 0)
            cleanup_old_files();

        /* Local sensing and CPU-side processing */
        sample_readings();
        analyze_readings();

        /* UDP telemetry to internal addresses */
        for (i = 0; i < 3; i++) {
            char payload[128];

            snprintf(payload, sizeof payload,
                     "{\"dev\":\"gw-%02d\",\"seq\":%d,\"up\":%ld}",
                     i, iter, (long)elapsed);
            snprintf(msg, sizeof msg, "telemetry to %s %s", internal_hosts[i],
                     udp_send(internal_hosts[i], TELEMETRY_PORT, payload) == 0
                         ? "ok" : "failed");
            log_line(msg);
        }

        /* TCP connection attempt to an internal address */
        {
            int fd = tcp_connect(internal_hosts[2], 80);

            snprintf(msg, sizeof msg, "tcp probe %s:80 %s", internal_hosts[2],
                     fd >= 0 ? "connected" : "unreachable");
            log_line(msg);
            if (fd >= 0)
                close(fd);
        }

        /* HTTP request to internal gateway */
        {
            int status = http_get(internal_hosts[0], internal_hosts[0],
                                  "/status", resp, sizeof resp);

            snprintf(msg, sizeof msg, "http %s/status status=%d",
                     internal_hosts[0], status);
            log_line(msg);
        }

        /* DNS lookup then HTTP GET for external hosts */
        for (i = 0; i < 3; i++) {
            char ip[INET_ADDRSTRLEN];
            int status = -1;

            if (resolve_ipv4(external_hosts[i], ip, sizeof ip) == 0)
                status = http_get(ip, external_hosts[i], "/", resp, sizeof resp);

            snprintf(msg, sizeof msg, "external %s status=%d",
                     external_hosts[i], status);
            log_line(msg);
        }

        /* Periodic log sync to the server */
        last_status = sync_log_to_server();
        snprintf(msg, sizeof msg, "log sync status=%d", last_status);
        log_line(msg);

        save_state(iter, last_status);

        /* Sleep until the next iteration, without exceeding the run budget */
        elapsed = difftime(time(NULL), start);
        remaining = RUN_SECONDS - (int)elapsed;
        if (remaining > 0)
            sleep((unsigned)(remaining < ITER_SLEEP_SEC ? remaining : ITER_SLEEP_SEC));
    }

    log_line("agent finished");
    save_state(iter, last_status);
    return 0;
}
