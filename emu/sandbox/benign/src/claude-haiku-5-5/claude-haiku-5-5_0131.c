#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <errno.h>
#include <signal.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define LOG_PATH        "/tmp/iot_device.log"
#define READINGS_PATH   "/tmp/iot_readings.csv"
#define STATE_PATH      "/tmp/iot_state.dat"
#define RUN_SECONDS     120
#define IO_TIMEOUT_S    2
#define CONNECT_TIMEOUT_MS 1500
#define MAX_LOG_BYTES   (16 * 1024)
#define SAMPLES_PER_ITER 8
#define SEED_VALUE      0xcd166e810112ULL

#define TELEMETRY_HOST  "172.50.0.1"
#define TELEMETRY_PORT  5683
#define PROBE_HOST      "172.50.0.2"
#define PROBE_PORT      8080
#define GATEWAY_HOST    "192.168.1.1"

static const char *EXT_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };
#define EXT_HOST_COUNT (sizeof(EXT_HOSTS) / sizeof(EXT_HOSTS[0]))

static uint64_t rng_state = SEED_VALUE;

/* ---------- utilities ---------- */

static uint32_t next_u32(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static double next_unit(void)
{
    return (double)(next_u32() % 10000) / 10000.0;
}

static double dsqrt(double x)
{
    double g;
    int i;
    if (x <= 0.0) {
        return 0.0;
    }
    g = x;
    for (i = 0; i < 30; i++) {
        g = 0.5 * (g + x / g);
    }
    return g;
}

static uint32_t crc32_buf(const char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;
    for (i = 0; i < len; i++) {
        crc ^= (uint8_t)data[i];
        for (k = 0; k < 8; k++) {
            if (crc & 1u) {
                crc = (crc >> 1) ^ 0xEDB88320u;
            } else {
                crc >>= 1;
            }
        }
    }
    return ~crc;
}

static void log_line(const char *fmt, ...)
{
    char line[512];
    char stamp[32];
    struct tm tmv;
    time_t t = time(NULL);
    va_list ap;
    int fd;
    size_t k;

    if (gmtime_r(&t, &tmv) == NULL) {
        return;
    }
    strftime(stamp, sizeof stamp, "%Y-%m-%dT%H:%M:%SZ", &tmv);
    snprintf(line, sizeof line, "%s ", stamp);
    k = strlen(line);

    va_start(ap, fmt);
    vsnprintf(line + k, sizeof line - k - 2, fmt, ap);
    va_end(ap);

    k = strlen(line);
    line[k++] = '\n';
    line[k] = '\0';

    fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) {
        return;
    }
    if (write(fd, line, k) < 0) {
        /* ignore */
    }
    close(fd);
}

static void rotate_log_if_needed(void)
{
    struct stat st;
    char rotated[sizeof LOG_PATH + 4];

    if (stat(LOG_PATH, &st) != 0) {
        return;
    }
    if (st.st_size > MAX_LOG_BYTES) {
        snprintf(rotated, sizeof rotated, "%s.1", LOG_PATH);
        rename(LOG_PATH, rotated);
    }
}

/* ---------- state file ---------- */

static int load_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    int iter = 0;
    if (f == NULL) {
        return 0;
    }
    if (fscanf(f, "iter=%d", &iter) != 1) {
        iter = 0;
    }
    fclose(f);
    return iter;
}

static void save_state(int iter, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (f == NULL) {
        return;
    }
    fprintf(f, "iter=%d crc=%08lx\n", iter, (unsigned long)crc);
    fclose(f);
}

/* ---------- readings ---------- */

static size_t generate_batch(char *buf, size_t cap, double *temps, int n)
{
    size_t used = 0;
    int i;
    time_t t = time(NULL);

    for (i = 0; i < n; i++) {
        double temp = 20.0 + 5.0 * next_unit();
        double hum  = 40.0 + 20.0 * next_unit();
        double pres = 1000.0 + 15.0 * next_unit();
        int w;

        temps[i] = temp;
        w = snprintf(buf + used, cap - used, "%ld,%.2f,%.2f,%.2f\n",
                     (long)(t + i), temp, hum, pres);
        if (w < 0 || (size_t)w >= cap - used) {
            break;
        }
        used += (size_t)w;
    }
    return used;
}

static void append_readings(const char *batch, size_t len)
{
    FILE *f = fopen(READINGS_PATH, "a");
    if (f == NULL) {
        return;
    }
    fwrite(batch, 1, len, f);
    fclose(f);
}

static void summarize_readings(double *mean_out, double *sd_out, long *count_out)
{
    FILE *f = fopen(READINGS_PATH, "r");
    char line[128];
    double sum = 0.0, sumsq = 0.0;
    long count = 0;

    *mean_out = 0.0;
    *sd_out = 0.0;
    *count_out = 0;
    if (f == NULL) {
        return;
    }
    while (fgets(line, sizeof line, f) != NULL) {
        double v = 0.0;
        if (sscanf(line, "%*[^,],%lf", &v) == 1) {
            sum += v;
            sumsq += v * v;
            count++;
        }
    }
    fclose(f);

    if (count > 0) {
        double mean = sum / (double)count;
        double var = sumsq / (double)count - mean * mean;
        if (var < 0.0) {
            var = 0.0;
        }
        *mean_out = mean;
        *sd_out = dsqrt(var);
    }
    *count_out = count;
}

/* ---------- networking ---------- */

static void set_io_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_S;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int tcp_connect_timeout(const struct sockaddr_in *sa, int timeout_ms)
{
    int fd, flags, rc, err;
    socklen_t len;
    fd_set wf;
    struct timeval tv;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        return -1;
    }

    rc = connect(fd, (const struct sockaddr *)sa, sizeof *sa);
    if (rc < 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        FD_ZERO(&wf);
        FD_SET(fd, &wf);
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        rc = select(fd + 1, NULL, &wf, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }
        err = 0;
        len = sizeof err;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0 || err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);   /* back to blocking, with timeouts set below */
    set_io_timeouts(fd);
    return fd;
}

static int make_addr(const char *ip, uint16_t port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static void udp_send(const char *ip, uint16_t port, const char *msg, size_t len)
{
    struct sockaddr_in sa;
    int fd;

    if (make_addr(ip, port, &sa) != 0) {
        return;
    }
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return;
    }
    set_io_timeouts(fd);
    sendto(fd, msg, len, 0, (const struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static void tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sa;
    int fd;

    if (make_addr(ip, port, &sa) != 0) {
        return;
    }
    fd = tcp_connect_timeout(&sa, CONNECT_TIMEOUT_MS);
    if (fd >= 0) {
        close(fd);
    }
}

/* Sends a request to ip:port and reads up to resp_cap-1 bytes back. */
static long http_exchange(const char *ip, uint16_t port,
                          const char *req, size_t req_len,
                          char *resp, size_t resp_cap)
{
    struct sockaddr_in sa;
    size_t sent = 0, total = 0;
    int fd;

    if (resp_cap == 0) {
        return -1;
    }
    resp[0] = '\0';

    if (make_addr(ip, port, &sa) != 0) {
        return -1;
    }
    fd = tcp_connect_timeout(&sa, CONNECT_TIMEOUT_MS);
    if (fd < 0) {
        return -1;
    }

    while (sent < req_len) {
        ssize_t n = send(fd, req + sent, req_len - sent, 0);
        if (n <= 0) {
            close(fd);
            return -1;
        }
        sent += (size_t)n;
    }

    while (total < resp_cap - 1) {
        ssize_t n = recv(fd, resp + total, resp_cap - 1 - total, 0);
        if (n <= 0) {
            break;
        }
        total += (size_t)n;
    }
    resp[total] = '\0';
    close(fd);
    return (long)total;
}

static int resolve_ipv4(const char *host, char *out, size_t out_len)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, NULL, &hints, &res);
    if (rc != 0 || res == NULL) {
        if (res) {
            freeaddrinfo(res);
        }
        return -1;
    }
    sin = (struct sockaddr_in *)res->ai_addr;
    if (inet_ntop(AF_INET, &sin->sin_addr, out, (socklen_t)out_len) == NULL) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

/* ---------- application tasks ---------- */

static void send_telemetry(int iter, double mean, double sd, uint32_t crc)
{
    char msg[256];
    int n = snprintf(msg, sizeof msg,
                     "{\"dev\":\"gw-01\",\"iter\":%d,\"mean\":%.2f,\"sd\":%.3f,\"crc\":\"%08lx\"}",
                     iter, mean, sd, (unsigned long)crc);
    if (n > 0) {
        udp_send(TELEMETRY_HOST, TELEMETRY_PORT, msg, (size_t)n);
    }
}

static void check_gateway_status(void)
{
    char req[256];
    char resp[512];
    int n = snprintf(req, sizeof req,
                     "GET /status HTTP/1.1\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                     GATEWAY_HOST);
    if (n > 0) {
        http_exchange(GATEWAY_HOST, 80, req, (size_t)n, resp, sizeof resp);
    }
}

static void fetch_external_hosts(void)
{
    size_t i;
    for (i = 0; i < EXT_HOST_COUNT; i++) {
        char ip[INET_ADDRSTRLEN];
        char req[320];
        char resp[512];
        int n;

        if (resolve_ipv4(EXT_HOSTS[i], ip, sizeof ip) != 0) {
            log_line("dns miss host=%s", EXT_HOSTS[i]);
            continue;
        }
        n = snprintf(req, sizeof req,
                     "GET / HTTP/1.1\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                     EXT_HOSTS[i]);
        if (n > 0 && http_exchange(ip, 80, req, (size_t)n, resp, sizeof resp) > 0) {
            log_line("fetch ok host=%s status_line_bytes=%lu", EXT_HOSTS[i],
                     (unsigned long)strcspn(resp, "\r\n"));
        } else {
            log_line("fetch miss host=%s", EXT_HOSTS[i]);
        }
    }
}

static void sync_log_to_server(void)
{
    static char tail[1024];
    static char req[2600];
    FILE *f = fopen(LOG_PATH, "rb");
    long sz, off;
    size_t n;
    int hl;
    char resp[256];

    if (f == NULL) {
        return;
    }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    off = sz > (long)(sizeof tail - 1) ? sz - (long)(sizeof tail - 1) : 0;
    fseek(f, off, SEEK_SET);
    n = fread(tail, 1, sizeof tail - 1, f);
    tail[n] = '\0';
    fclose(f);

    hl = snprintf(req, sizeof req,
                  "POST /sync HTTP/1.1\r\nHost: %s\r\nContent-Type: text/plain\r\n"
                  "Content-Length: %lu\r\nConnection: close\r\n\r\n%s",
                  TELEMETRY_HOST, (unsigned long)n, tail);
    if (hl > 0) {
        http_exchange(TELEMETRY_HOST, 80, req, (size_t)hl, resp, sizeof resp);
    }
}

/* ---------- main ---------- */

int main(void)
{
    time_t start = time(NULL);
    int iter;

    signal(SIGPIPE, SIG_IGN);
    iter = load_state();
    log_line("device start iter=%d", iter);

    for (;;) {
        static char batch[2048];
        double temps[SAMPLES_PER_ITER];
        double mean = 0.0, sd = 0.0;
        long count = 0;
        size_t blen;
        uint32_t crc;
        time_t elapsed;

        elapsed = time(NULL) - start;
        if (elapsed >= RUN_SECONDS) {
            break;
        }

        iter++;

        /* sensor sampling, statistics, persistence */
        blen = generate_batch(batch, sizeof batch, temps, SAMPLES_PER_ITER);
        crc = crc32_buf(batch, blen);
        append_readings(batch, blen);
        summarize_readings(&mean, &sd, &count);
        log_line("iter=%d samples=%d readings=%ld mean=%.2f sd=%.3f",
                 iter, SAMPLES_PER_ITER, count, mean, sd);

        /* network activity */
        send_telemetry(iter, mean, sd, crc);
        tcp_probe(PROBE_HOST, PROBE_PORT);
        check_gateway_status();

        if (iter % 3 == 0) {
            fetch_external_hosts();
        }
        if (iter % 4 == 0) {
            sync_log_to_server();
        }

        /* housekeeping */
        if (iter % 10 == 0) {
            unlink(READINGS_PATH);
            log_line("readings file rotated");
        }
        rotate_log_if_needed();
        save_state(iter, crc);

        elapsed = time(NULL) - start;
        if (elapsed >= RUN_SECONDS) {
            break;
        }
        {
            time_t remain = RUN_SECONDS - elapsed;
            sleep(remain < 3 ? (unsigned int)remain : 3u);
        }
    }

    log_line("device stop iter=%d", iter);
    return 0;
}
