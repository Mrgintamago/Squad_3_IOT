#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS         120
#define SLEEP_STEP          5
#define IO_TIMEOUT_SEC      3
#define CONNECT_TIMEOUT_SEC 2
#define DEVICE_SEED         0xf880e2334bd3ULL

#define LOG_PATH            "/tmp/iotdev_telemetry.log"
#define LOG_ROTATED_PATH    "/tmp/iotdev_telemetry.log.1"
#define READINGS_PATH       "/tmp/iotdev_readings.csv"
#define STATE_PATH          "/tmp/iotdev_state.cfg"
#define LOG_ROTATE_BYTES    8192
#define READINGS_MAX_BYTES  16384

static void log_event(const char *fmt, ...)
{
    FILE *f = fopen(LOG_PATH, "a");
    char ts[32] = "unknown";
    time_t now = time(NULL);
    struct tm *tmp = localtime(&now);
    va_list ap;

    if (!f)
        return;
    if (tmp)
        strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", tmp);

    fprintf(f, "[%s] ", ts);
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static void rotate_log_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) != 0 || st.st_size < LOG_ROTATE_BYTES)
        return;

    remove(LOG_ROTATED_PATH);
    rename(LOG_PATH, LOG_ROTATED_PATH);
    log_event("log rotated, previous size %ld bytes", (long)st.st_size);
}

static void set_io_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Connect with a bounded wait. Returns a blocking socket fd, or -1. */
static int connect_timeout(const struct sockaddr *sa, socklen_t len)
{
    int fd, flags, rc, err;
    fd_set wfds;
    struct timeval tv;
    socklen_t elen = sizeof err;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = CONNECT_TIMEOUT_SEC;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }

        err = 0;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

static int make_ipv4_addr(const char *ip, unsigned short port, struct sockaddr_in *sin)
{
    memset(sin, 0, sizeof *sin);
    sin->sin_family = AF_INET;
    sin->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sin->sin_addr) == 1 ? 0 : -1;
}

static void udp_telemetry(const char *ip, unsigned short port, const char *msg)
{
    struct sockaddr_in sin;
    int fd;

    if (make_ipv4_addr(ip, port, &sin) != 0)
        return;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sin, sizeof sin);
    close(fd);
}

static void tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sin;
    int fd;

    if (make_ipv4_addr(ip, port, &sin) != 0)
        return;

    fd = connect_timeout((struct sockaddr *)&sin, sizeof sin);
    if (fd < 0) {
        log_event("tcp probe %s:%u unreachable", ip, (unsigned)port);
        return;
    }

    log_event("tcp probe %s:%u connected", ip, (unsigned)port);
    close(fd);
}

static int send_all(int fd, const char *buf, size_t n)
{
    size_t sent = 0;

    while (sent < n) {
        ssize_t r = send(fd, buf + sent, n - sent, 0);
        if (r <= 0)
            return -1;
        sent += (size_t)r;
    }
    return 0;
}

/* Sends one HTTP/1.0 request and returns the status code, or -1 on failure. */
static int http_exchange(const struct sockaddr_in *sin, const char *host,
                         const char *method, const char *path,
                         const char *body, size_t body_len,
                         char *reply, size_t reply_cap)
{
    char header[512];
    size_t total = 0;
    int code = -1;
    int fd, hn;

    fd = connect_timeout((const struct sockaddr *)sin, sizeof *sin);
    if (fd < 0)
        return -1;

    set_io_timeouts(fd);

    hn = snprintf(header, sizeof header,
                  "%s %s HTTP/1.0\r\n"
                  "Host: %s\r\n"
                  "User-Agent: iotdev/1.0\r\n"
                  "Connection: close\r\n"
                  "Content-Length: %lu\r\n\r\n",
                  method, path, host, (unsigned long)body_len);

    if (hn < 0 || (size_t)hn >= sizeof header)
        goto out;
    if (send_all(fd, header, (size_t)hn) != 0)
        goto out;
    if (body_len > 0 && send_all(fd, body, body_len) != 0)
        goto out;

    while (total + 1 < reply_cap) {
        ssize_t r = recv(fd, reply + total, reply_cap - 1 - total, 0);
        if (r <= 0)
            break;
        total += (size_t)r;
    }
    reply[total] = '\0';

    if (sscanf(reply, "HTTP/%*d.%*d %d", &code) != 1)
        code = -1;

out:
    close(fd);
    return code;
}

static void internal_http(const char *ip, const char *path)
{
    struct sockaddr_in sin;
    char reply[256];
    int code;

    if (make_ipv4_addr(ip, 80, &sin) != 0)
        return;

    code = http_exchange(&sin, ip, "GET", path, NULL, 0, reply, sizeof reply);
    log_event("GET http://%s%s -> %d", ip, path, code);
}

static int resolve_ipv4(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;

    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

static void external_check(const char *host)
{
    struct sockaddr_in sin;
    char addr[INET_ADDRSTRLEN] = "?";
    char reply[512];
    int code;

    if (resolve_ipv4(host, &sin) != 0) {
        log_event("dns lookup failed for %s", host);
        return;
    }

    inet_ntop(AF_INET, &sin.sin_addr, addr, sizeof addr);
    code = http_exchange(&sin, host, "GET", "/", NULL, 0, reply, sizeof reply);
    log_event("GET http://%s/ via %s -> %d", host, addr, code);
}

static void sync_log_to_server(void)
{
    static char buf[2049];
    struct sockaddr_in sin;
    char reply[256];
    FILE *f;
    long size, start;
    size_t n;
    int code;

    f = fopen(LOG_PATH, "rb");
    if (!f)
        return;

    fseek(f, 0, SEEK_END);
    size = ftell(f);
    start = size > 2048 ? size - 2048 : 0;
    fseek(f, start, SEEK_SET);
    n = fread(buf, 1, 2048, f);
    fclose(f);
    buf[n] = '\0';

    if (make_ipv4_addr("172.50.0.2", 80, &sin) != 0)
        return;

    code = http_exchange(&sin, "172.50.0.2", "POST", "/upload",
                         buf, n, reply, sizeof reply);
    log_event("log sync to 172.50.0.2 -> %d (%lu bytes)", code, (unsigned long)n);
}

static unsigned int adler32(const unsigned char *d, size_t n)
{
    unsigned int a = 1, b = 0;
    size_t i;

    for (i = 0; i < n; i++) {
        a = (a + d[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

static void sample_readings(unsigned long iter)
{
    FILE *f;
    int i;

    f = fopen(READINGS_PATH, "a");
    if (!f)
        return;

    for (i = 0; i < 8; i++) {
        double temp = 20.0 + (rand() % 1500) / 100.0;
        double hum = 30.0 + (rand() % 5000) / 100.0;
        fprintf(f, "%lu,%d,%.2f,%.2f\n", iter, i, temp, hum);
    }
    fclose(f);
}

/* Reads back the readings file, returns its checksum and temperature stats. */
static unsigned int summarize_readings(double *mean_out, double *min_out,
                                       double *max_out, size_t *count_out)
{
    static char buf[READINGS_MAX_BYTES + 1];
    double sum = 0.0, mn = 0.0, mx = 0.0;
    size_t count = 0, n;
    unsigned int chk = 0;
    char *line;
    FILE *f;

    *mean_out = *min_out = *max_out = 0.0;
    *count_out = 0;

    f = fopen(READINGS_PATH, "rb");
    if (!f)
        return 0;

    n = fread(buf, 1, READINGS_MAX_BYTES, f);
    fclose(f);
    buf[n] = '\0';

    chk = adler32((const unsigned char *)buf, n);

    line = buf;
    while (line && *line) {
        char *nl = strchr(line, '\n');
        unsigned long it;
        int idx;
        double t, h;

        if (nl)
            *nl = '\0';

        if (sscanf(line, "%lu,%d,%lf,%lf", &it, &idx, &t, &h) == 4) {
            if (count == 0 || t < mn)
                mn = t;
            if (count == 0 || t > mx)
                mx = t;
            sum += t;
            count++;
        }
        line = nl ? nl + 1 : NULL;
    }

    if (count > 0) {
        *mean_out = sum / (double)count;
        *min_out = mn;
        *max_out = mx;
    }
    *count_out = count;
    return chk;
}

static void save_state(unsigned long iter, unsigned int chk, double mean)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;

    fprintf(f, "iteration=%lu\nchecksum=%08x\nmean_temp=%.3f\nseed=%llx\n",
            iter, chk, mean, (unsigned long long)DEVICE_SEED);
    fclose(f);
}

static unsigned long load_iteration(void)
{
    unsigned long it = 0;
    char line[64];
    FILE *f = fopen(STATE_PATH, "r");

    if (!f)
        return 0;

    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "iteration=%lu", &it) == 1)
            break;
    }
    fclose(f);
    return it;
}

int main(void)
{
    static const char *ext_hosts[] = {
        "www.google.com", "www.bing.com", "example.com"
    };
    time_t start = time(NULL);
    unsigned long iter = load_iteration();

    srand((unsigned int)(DEVICE_SEED ^ (unsigned long long)start));
    log_event("device agent started at iteration %lu", iter);

    while (time(NULL) - start < RUN_SECONDS) {
        double mean, mn, mx;
        size_t count;
        unsigned int chk;
        char msg[192];
        time_t remain;

        iter++;

        rotate_log_if_needed();

        {
            struct stat st;
            if (stat(READINGS_PATH, &st) == 0 && st.st_size >= READINGS_MAX_BYTES)
                remove(READINGS_PATH);
        }

        sample_readings(iter);
        chk = summarize_readings(&mean, &mn, &mx, &count);

        log_event("iteration %lu: %lu readings, temp mean %.2f min %.2f max %.2f, checksum %08x",
                  iter, (unsigned long)count, mean, mn, mx, chk);
        save_state(iter, chk, mean);

        snprintf(msg, sizeof msg,
                 "{\"it\":%lu,\"n\":%lu,\"t\":%.2f,\"ck\":\"%08x\"}",
                 iter, (unsigned long)count, mean, chk);
        udp_telemetry("172.50.0.1", 8125, msg);
        udp_telemetry("192.168.1.1", 8125, msg);

        tcp_probe("172.50.0.2", 8080);
        internal_http("192.168.1.1", "/status");

        if (iter % 3 == 0)
            external_check(ext_hosts[(iter / 3) % 3]);

        if (iter % 4 == 0)
            sync_log_to_server();

        remain = RUN_SECONDS - (time(NULL) - start);
        if (remain <= 0)
            break;
        sleep(remain < SLEEP_STEP ? (unsigned int)remain : SLEEP_STEP);
    }

    log_event("device agent finished after %ld s",
              (long)(time(NULL) - start));
    return 0;
}
