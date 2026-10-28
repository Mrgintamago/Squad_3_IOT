#define _POSIX_C_SOURCE 200809L
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>

#define LOG_PATH       "/tmp/telemetry.log"
#define ROTATED_PATH   "/tmp/telemetry.log.1"
#define STATE_PATH     "/tmp/telemetry.state"
#define READINGS_PATH  "/tmp/readings.dat"
#define RUN_SECONDS    120
#define LOOP_SLEEP     3
#define ROTATE_BYTES   4096
#define ROTATE_AGE     40
#define NET_TIMEOUT    2
#define UDP_PORT       9000
#define TCP_PORT       8080
#define HTTP_PORT      80
#define READINGS_N     64
#define BUF_SZ         512

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL ((int)(sizeof internal_hosts / sizeof internal_hosts[0]))
#define N_EXTERNAL ((int)(sizeof external_hosts / sizeof external_hosts[0]))

static time_t g_start;
static uint64_t g_rng = 0x3ea5f17ab2c4ULL;
static long g_last_rotate;
static unsigned g_iter;

static uint32_t rng_next(void) {
    g_rng = g_rng * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(g_rng >> 33);
}

static long time_left(void) {
    return RUN_SECONDS - (long)(time(NULL) - g_start);
}

static void log_event(const char *fmt, ...) {
    char ts[32];
    time_t t = time(NULL);
    struct tm *tm = localtime(&t);
    FILE *f = fopen(LOG_PATH, "a");
    if (!f) return;
    if (tm) strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%S", tm);
    else strcpy(ts, "unknown");
    fprintf(f, "[%s] ", ts);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static uint32_t crc32_update(uint32_t crc, const unsigned char *p, size_t n) {
    crc = ~crc;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void load_state(void) {
    FILE *f = fopen(STATE_PATH, "r");
    g_last_rotate = (long)g_start;
    if (!f) return;
    char line[BUF_SZ];
    while (fgets(line, sizeof line, f)) {
        long v;
        unsigned u;
        if (sscanf(line, "last_rotate=%ld", &v) == 1) g_last_rotate = v;
        else if (sscanf(line, "iterations=%u", &u) == 1) g_iter = u;
    }
    fclose(f);
}

static void save_state(void) {
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) return;
    fprintf(f, "last_rotate=%ld\niterations=%u\n", g_last_rotate, g_iter);
    fclose(f);
}

static void rotate_logs(void) {
    struct stat st;
    long now = (long)time(NULL);
    if (stat(LOG_PATH, &st) != 0) return;
    int by_size = (long)st.st_size >= ROTATE_BYTES;
    int by_age = (now - g_last_rotate) >= ROTATE_AGE;
    if (!by_size && !by_age) return;
    if (st.st_size == 0) {
        g_last_rotate = now;
        return;
    }
    if (rename(LOG_PATH, ROTATED_PATH) == 0) {
        log_event("rotated size=%ld by_size=%d by_age=%d", (long)st.st_size, by_size, by_age);
        if (rng_next() % 4 == 0) {
            remove(ROTATED_PATH);
        }
    }
    g_last_rotate = now;
}

static void readings_cycle(void) {
    FILE *f = fopen(READINGS_PATH, "a");
    if (!f) return;
    long base = (long)time(NULL);
    for (int i = 0; i < READINGS_N; i++)
        fprintf(f, "%ld %.3f\n", base + i, 20.0 + (double)(rng_next() % 1000) / 100.0);
    fclose(f);

    f = fopen(READINGS_PATH, "r");
    if (!f) return;
    char line[BUF_SZ];
    double sum = 0.0, sumsq = 0.0;
    long n = 0;
    uint32_t crc = 0;
    while (fgets(line, sizeof line, f)) {
        long ts;
        double v;
        crc = crc32_update(crc, (const unsigned char *)line, strlen(line));
        if (sscanf(line, "%ld %lf", &ts, &v) == 2) {
            sum += v;
            sumsq += v * v;
            n++;
        }
    }
    fclose(f);

    if (n > 0) {
        double mean = sum / (double)n;
        double var = sumsq / (double)n - mean * mean;
        log_event("readings n=%ld mean=%.3f var=%.3f crc=%08lx",
                  n, mean, var, (unsigned long)crc);
    }
    if (rng_next() % 6 == 0) {
        remove(READINGS_PATH);
        log_event("readings file removed");
    }
}

static void cpu_work(void) {
    unsigned char buf[2048];
    uint32_t acc = 0;
    for (size_t i = 0; i < sizeof buf; i++)
        buf[i] = (unsigned char)rng_next();
    for (int round = 0; round < 16; round++)
        acc = crc32_update(acc, buf, sizeof buf);

    int v[256];
    for (int i = 0; i < 256; i++)
        v[i] = (int)(rng_next() % 10000);
    for (int i = 1; i < 256; i++) {
        int key = v[i], j = i - 1;
        while (j >= 0 && v[j] > key) {
            v[j + 1] = v[j];
            j--;
        }
        v[j + 1] = key;
    }
    g_rng ^= ((uint64_t)acc << 16) ^ (uint64_t)v[128];
}

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) return -1;
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    int r = connect(fd, sa, len);
    if (r != 0 && errno == EINPROGRESS) {
        fd_set wf;
        FD_ZERO(&wf);
        FD_SET(fd, &wf);
        struct timeval tv = { secs, 0 };
        if (select(fd + 1, NULL, &wf, NULL, &tv) > 0) {
            int err = 0;
            socklen_t el = sizeof err;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            r = (err == 0) ? 0 : -1;
        } else {
            r = -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return r;
}

static int open_tcp(const struct sockaddr *sa, socklen_t len) {
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct timeval tv = { NET_TIMEOUT, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    if (connect_timeout(fd, sa, len, NET_TIMEOUT) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void udp_telemetry(const char *ip, unsigned seq) {
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(UDP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) return;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;
    char msg[BUF_SZ];
    int n = snprintf(msg, sizeof msg,
                     "{\"node\":\"dev-01\",\"seq\":%u,\"uptime\":%ld}",
                     seq, (long)(time(NULL) - g_start));
    if (n > 0)
        sendto(fd, msg, (size_t)n, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static int http_fetch(const struct sockaddr *sa, socklen_t len, const char *host) {
    int fd = open_tcp(sa, len);
    if (fd < 0) return -1;

    char req[BUF_SZ];
    int n = snprintf(req, sizeof req,
                     "GET / HTTP/1.1\r\nHost: %s\r\nUser-Agent: node-agent/1.0\r\n"
                     "Connection: close\r\n\r\n", host);
    if (n <= 0 || send(fd, req, (size_t)n, 0) != (ssize_t)n) {
        close(fd);
        return -1;
    }

    char resp[BUF_SZ];
    ssize_t got = recv(fd, resp, sizeof resp - 1, 0);
    close(fd);
    if (got <= 0) return -1;
    resp[got] = '\0';

    int status = 0;
    if (sscanf(resp, "HTTP/%*d.%*d %d", &status) == 1)
        return status;
    return 0;
}

static void probe_internal(const char *ip) {
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) return;

    sa.sin_port = htons(TCP_PORT);
    int fd = open_tcp((struct sockaddr *)&sa, sizeof sa);
    log_event("tcp host=%s port=%d up=%d", ip, TCP_PORT, fd >= 0 ? 1 : 0);
    if (fd >= 0) close(fd);

    sa.sin_port = htons(HTTP_PORT);
    int status = http_fetch((struct sockaddr *)&sa, sizeof sa, ip);
    log_event("http host=%s status=%d", ip, status);
}

static void probe_external(const char *host) {
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res) {
        log_event("dns host=%s result=fail", host);
        return;
    }
    int status = http_fetch(res->ai_addr, res->ai_addrlen, host);
    log_event("dns host=%s http_status=%d", host, status);
    freeaddrinfo(res);
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    g_start = time(NULL);
    load_state();
    log_event("start");

    while (time_left() > 0) {
        g_iter++;
        rotate_logs();
        readings_cycle();
        cpu_work();

        for (int i = 0; i < N_INTERNAL && time_left() > 0; i++) {
            udp_telemetry(internal_hosts[i], g_iter);
            probe_internal(internal_hosts[i]);
        }
        for (int i = 0; i < N_EXTERNAL && time_left() > 0; i++)
            probe_external(external_hosts[i]);

        save_state();

        long wait = time_left();
        if (wait <= 0) break;
        sleep((unsigned)(wait < LOOP_SLEEP ? wait : LOOP_SLEEP));
    }

    log_event("end iterations=%u", g_iter);
    save_state();
    return 0;
}
