#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdarg.h>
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

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    2
#define NET_TIMEOUT_SEC   2
#define TELEMETRY_PORT    9999
#define HTTP_PORT         80
#define SYNC_EVERY        4
#define MAINT_EVERY       10
#define LOG_ROTATE_BYTES  (16 * 1024)
#define READINGS_MAX      200
#define WINDOW_SIZE       16
#define SYNC_TAIL_BYTES   2048
#define DEVICE_SEED       0x23b1aea4af19ULL

#define LOG_PATH       "/tmp/iot_device.log"
#define LOG_OLD_PATH   "/tmp/iot_device.log.1"
#define STATE_PATH     "/tmp/iot_state.dat"
#define READINGS_PATH  "/tmp/iot_readings.csv"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

static uint64_t rng_state = DEVICE_SEED;

static uint32_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state >> 16);
}

static double rng_range(double lo, double hi)
{
    return lo + (hi - lo) * ((double)(rng_next() % 10000) / 10000.0);
}

static uint32_t crc32_buf(const void *data, size_t len)
{
    const uint8_t *p = data;
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    return ~crc;
}

static void log_line(const char *fmt, ...)
{
    char ts[32];
    struct tm tmv;
    time_t now = time(NULL);
    va_list ap;
    FILE *f;

    localtime_r(&now, &tmv);
    strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", &tmv);

    f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "[%s] ", ts);
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static void window_stats(const double *w, int n, double *mean, double *var)
{
    double sum = 0.0, sq = 0.0;
    int i;

    for (i = 0; i < n; i++)
        sum += w[i];
    *mean = n ? sum / n : 0.0;

    for (i = 0; i < n; i++)
        sq += (w[i] - *mean) * (w[i] - *mean);
    *var = n > 1 ? sq / (n - 1) : 0.0;
}

static uint32_t load_state(void)
{
    unsigned int it = 0;
    FILE *f = fopen(STATE_PATH, "r");

    if (!f)
        return 0;
    if (fscanf(f, "%u", &it) != 1)
        it = 0;
    fclose(f);
    return (uint32_t)it;
}

static void save_state(uint32_t it, uint32_t crc, time_t start)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "%u %08x %ld\n", it, crc, (long)start);
    fclose(f);
}

static void append_reading(const char *rec)
{
    FILE *f = fopen(READINGS_PATH, "a+");

    if (!f)
        return;
    fseek(f, 0, SEEK_END);
    if (ftell(f) == 0)
        fprintf(f, "seq,temp,hum,batt\n");
    fprintf(f, "%s\n", rec);
    fclose(f);
}

static void read_back_readings(void)
{
    FILE *f = fopen(READINGS_PATH, "r");
    char line[128], last[128] = "";
    int lines = 0;

    if (!f)
        return;
    while (fgets(line, sizeof line, f)) {
        lines++;
        snprintf(last, sizeof last, "%s", line);
    }
    fclose(f);

    last[strcspn(last, "\r\n")] = '\0';
    log_line("readback lines=%d last=%s", lines, last);

    if (lines > READINGS_MAX) {
        remove(READINGS_PATH);
        log_line("readings file reset after %d lines", lines);
    }
}

static void rotate_log_if_large(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_OLD_PATH);
        rename(LOG_PATH, LOG_OLD_PATH);
        log_line("log rotated");
    }
}

static int send_all(int fd, const void *buf, size_t len)
{
    const char *p = buf;

    while (len > 0) {
        ssize_t n = send(fd, p, len, 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return -1;
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

static int tcp_connect_timeout(const char *ip, uint16_t port, int timeout_sec)
{
    struct sockaddr_in sa;
    struct timeval tv;
    fd_set wfds;
    int fd, flags, rc;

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

    rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    if (rc < 0 && errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1) {
            int err = 0;
            socklen_t el = sizeof err;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = (err == 0) ? 0 : -1;
        } else {
            rc = -1;
        }
    }

    if (rc < 0) {
        close(fd);
        return -1;
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

static void send_udp(const char *ip, uint16_t port, const char *data, size_t len)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, data, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static int http_exchange(const char *ip, const char *host, const char *method,
                         const char *path, const char *body, size_t body_len)
{
    char req[1024], resp[256];
    struct timeval tv;
    int fd, n_req, status = -1;
    ssize_t n;

    fd = tcp_connect_timeout(ip, HTTP_PORT, NET_TIMEOUT_SEC);
    if (fd < 0)
        return -1;

    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    n_req = snprintf(req, sizeof req,
                     "%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: iot-gateway/1.0\r\n"
                     "Connection: close\r\nContent-Type: text/plain\r\n"
                     "Content-Length: %zu\r\n\r\n",
                     method, path, host, body_len);
    if (n_req < 0 || (size_t)n_req >= sizeof req) {
        close(fd);
        return -1;
    }

    if (send_all(fd, req, (size_t)n_req) == 0 &&
        (body_len == 0 || send_all(fd, body, body_len) == 0)) {
        n = recv(fd, resp, sizeof resp - 1, 0);
        if (n > 0) {
            resp[n] = '\0';
            if (sscanf(resp, "HTTP/%*d.%*d %d", &status) != 1)
                status = -1;
        }
    }

    close(fd);
    return status;
}

static int resolve_ipv4(const char *host, char *out, size_t outlen)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, NULL, &hints, &res) != 0 || res == NULL)
        return -1;

    sin = (struct sockaddr_in *)res->ai_addr;
    if (inet_ntop(AF_INET, &sin->sin_addr, out, (socklen_t)outlen) == NULL) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

static void sync_log_tail(void)
{
    static char tail[SYNC_TAIL_BYTES];
    FILE *f = fopen(LOG_PATH, "r");
    long size, from;
    size_t n = 0;
    int status;

    if (!f)
        return;

    fseek(f, 0, SEEK_END);
    size = ftell(f);
    from = size > SYNC_TAIL_BYTES ? size - SYNC_TAIL_BYTES : 0;
    fseek(f, from, SEEK_SET);
    n = fread(tail, 1, sizeof tail, f);
    fclose(f);

    status = http_exchange(internal_hosts[0], internal_hosts[0], "POST",
                           "/api/sync", tail, n);
    log_line("sync to %s bytes=%zu status=%d", internal_hosts[0], n, status);
}

int main(void)
{
    time_t start = time(NULL);
    uint32_t iter, crc = 0;
    double window[WINDOW_SIZE];
    int wcount = 0, whead = 0;
    double mean = 0.0, var = 0.0;

    signal(SIGPIPE, SIG_IGN);

    iter = load_state();
    rng_state ^= (uint64_t)iter * 0x9E3779B97F4A7C15ULL;
    if (rng_state == 0)
        rng_state = DEVICE_SEED;

    log_line("device task started, resume iteration=%u", iter);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        char rec[128], payload[192], ip[INET_ADDRSTRLEN];
        const char *peer;
        double temp, hum, batt;
        int i;

        iter++;

        /* Simulated sensor sampling */
        temp = rng_range(18.0, 26.0);
        hum = rng_range(35.0, 65.0);
        batt = 4.2 - 0.002 * iter;
        if (batt < 3.0)
            batt = 3.0;

        /* Rolling statistics */
        window[whead] = temp;
        whead = (whead + 1) % WINDOW_SIZE;
        if (wcount < WINDOW_SIZE)
            wcount++;
        window_stats(window, wcount, &mean, &var);

        /* Record, checksum and local persistence */
        snprintf(rec, sizeof rec, "%u,%.2f,%.2f,%.3f", iter, temp, hum, batt);
        crc = crc32_buf(rec, strlen(rec));
        append_reading(rec);
        log_line("seq=%u temp=%.2f hum=%.2f batt=%.3f mean=%.3f var=%.4f crc=%08x",
                 iter, temp, hum, batt, mean, var, crc);

        /* UDP telemetry to one internal peer per round */
        snprintf(payload, sizeof payload,
                 "{\"seq\":%u,\"t\":%.2f,\"crc\":\"%08x\"}", iter, temp, crc);
        peer = internal_hosts[iter % N_INTERNAL];
        send_udp(peer, TELEMETRY_PORT, payload, strlen(payload));

        /* TCP connection attempt */
        if (iter % 5 == 0) {
            int fd;

            peer = internal_hosts[(iter / 5) % N_INTERNAL];
            fd = tcp_connect_timeout(peer, TELEMETRY_PORT, NET_TIMEOUT_SEC);
            log_line("tcp probe %s:%d -> %s", peer, TELEMETRY_PORT,
                     fd >= 0 ? "open" : "unreachable");
            if (fd >= 0)
                close(fd);
        }

        /* Simple HTTP request to the gateway */
        if (iter % 6 == 0) {
            int status = http_exchange("192.168.1.1", "192.168.1.1", "GET",
                                       "/status", NULL, 0);
            log_line("http GET 192.168.1.1/status status=%d", status);
        }

        /* External DNS lookup followed by HTTP GET on port 80 */
        if (iter % 7 == 0) {
            const char *host = external_hosts[(iter / 7) % N_EXTERNAL];

            if (resolve_ipv4(host, ip, sizeof ip) == 0) {
                int status = http_exchange(ip, host, "GET", "/", NULL, 0);
                log_line("external %s (%s) status=%d", host, ip, status);
            } else {
                log_line("external %s unresolved", host);
            }
        }

        /* Periodic sync of the device log to the server */
        if (iter % SYNC_EVERY == 0)
            sync_log_tail();

        /* Maintenance: rotate, read back and trim local files */
        if (iter % MAINT_EVERY == 0) {
            rotate_log_if_large();
            read_back_readings();
        }

        save_state(iter, crc, start);

        for (i = 0; i < LOOP_SLEEP_SEC; i++)
            sleep(1);
    }

    log_line("device task finished after %u iterations", iter);
    return 0;
}
