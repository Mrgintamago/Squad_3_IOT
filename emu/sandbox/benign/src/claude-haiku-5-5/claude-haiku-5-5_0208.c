#define _POSIX_C_SOURCE 200112L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS      120
#define HB_PORT          9000
#define TCP_PORT         8080
#define HTTP_PORT        80
#define IO_TIMEOUT_SEC   2
#define CONN_TIMEOUT_SEC 2
#define LOG_PATH         "/tmp/iot_telemetry.log"
#define LOG_ROT_PATH     "/tmp/iot_telemetry.log.1"
#define STATE_PATH       "/tmp/iot_state.dat"
#define LOG_MAX_BYTES    4096
#define READINGS         64
#define SEED             0x4b22838745d2ULL

static const char *internal_hb_ip   = "172.50.0.1";
static const char *internal_tcp_ip  = "172.50.0.2";
static const char *internal_http_ip = "192.168.1.1";

static const char *external_hosts[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define EXTERNAL_COUNT (sizeof external_hosts / sizeof external_hosts[0])

static unsigned long long rng_state = SEED;

static unsigned rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (unsigned)(rng_state >> 33);
}

static int make_sockaddr(const char *ip, uint16_t port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static void set_io_timeout(int fd, int secs)
{
    struct timeval tv;
    tv.tv_sec = secs;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_timeout(const struct sockaddr_in *sa, int secs)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, (const struct sockaddr *)sa, sizeof *sa);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv;
        tv.tv_sec = secs;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }

        int err = 0;
        socklen_t elen = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

static int heartbeat(unsigned seq, unsigned *missed, unsigned long checksum)
{
    struct sockaddr_in sa;
    if (make_sockaddr(internal_hb_ip, HB_PORT, &sa) != 0)
        return 0;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        (*missed)++;
        return 0;
    }
    set_io_timeout(fd, IO_TIMEOUT_SEC);

    char msg[160];
    int n = snprintf(msg, sizeof msg,
                     "{\"type\":\"hb\",\"seq\":%u,\"time\":%ld,\"cksum\":%lu}",
                     seq, (long)time(NULL), checksum);

    int ok = 0;
    if (n > 0 && sendto(fd, msg, (size_t)n, 0,
                        (struct sockaddr *)&sa, sizeof sa) == n) {
        char rbuf[256];
        struct sockaddr_in from;
        socklen_t flen = sizeof from;
        ssize_t r = recvfrom(fd, rbuf, sizeof rbuf - 1, 0,
                             (struct sockaddr *)&from, &flen);
        if (r > 0) {
            rbuf[r] = '\0';
            ok = strstr(rbuf, "ack") != NULL;
        }
    }

    if (!ok)
        (*missed)++;

    close(fd);
    return ok;
}

static void tcp_probe(unsigned seq)
{
    struct sockaddr_in sa;
    if (make_sockaddr(internal_tcp_ip, TCP_PORT, &sa) != 0)
        return;

    int fd = connect_timeout(&sa, CONN_TIMEOUT_SEC);
    if (fd < 0)
        return;

    set_io_timeout(fd, IO_TIMEOUT_SEC);
    char msg[64];
    int n = snprintf(msg, sizeof msg, "PING seq=%u\n", seq);
    if (n > 0)
        send(fd, msg, (size_t)n, 0);
    close(fd);
}

static ssize_t http_get(const char *host_hdr, const struct sockaddr_in *sa,
                        char *buf, size_t cap)
{
    int fd = connect_timeout(sa, CONN_TIMEOUT_SEC);
    if (fd < 0)
        return -1;

    set_io_timeout(fd, IO_TIMEOUT_SEC);

    char req[256];
    int n = snprintf(req, sizeof req,
                     "GET / HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: telemetry-agent/1.0\r\n"
                     "Connection: close\r\n\r\n", host_hdr);
    if (n <= 0 || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    size_t total = 0;
    ssize_t r;
    while (total < cap - 1 &&
           (r = recv(fd, buf + total, cap - 1 - total, 0)) > 0)
        total += (size_t)r;

    buf[total] = '\0';
    close(fd);
    return (ssize_t)total;
}

static int resolve_ipv4(const char *host, struct sockaddr_in *sa)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, NULL, &hints, &res) != 0 || res == NULL)
        return -1;

    *sa = *(struct sockaddr_in *)res->ai_addr;
    sa->sin_port = htons(HTTP_PORT);
    freeaddrinfo(res);
    return 0;
}

static unsigned long fletcher_checksum(const unsigned char *d, size_t n)
{
    unsigned long s1 = 0, s2 = 0;
    for (size_t i = 0; i < n; i++) {
        s1 = (s1 + d[i]) % 65535UL;
        s2 = (s2 + s1) % 65535UL;
    }
    return (s2 << 16) | s1;
}

static void compute_stats(const double *v, size_t n, double *mean, double *var)
{
    double sum = 0.0, sq = 0.0;
    for (size_t i = 0; i < n; i++)
        sum += v[i];
    *mean = sum / (double)n;
    for (size_t i = 0; i < n; i++)
        sq += (v[i] - *mean) * (v[i] - *mean);
    *var = sq / (double)n;
}

static void log_append(unsigned seq, double mean, double var, unsigned long ck)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%u %.3f %.3f %lu\n", seq, mean, var, ck);
    fclose(f);
}

static void rotate_logs(unsigned seq)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_MAX_BYTES)
        rename(LOG_PATH, LOG_ROT_PATH);

    if (seq % 5 == 0)
        remove(LOG_ROT_PATH);
}

static int log_read_last(char *out, size_t cap)
{
    FILE *f = fopen(LOG_PATH, "r");
    if (!f)
        return -1;

    int found = 0;
    while (fgets(out, (int)cap, f) != NULL)
        found = 1;

    fclose(f);
    return found ? 0 : -1;
}

static void state_save(unsigned seq, unsigned missed)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "seq=%u\nmissed=%u\n", seq, missed);
    fclose(f);
}

static void state_load(unsigned *seq, unsigned *missed)
{
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return;
    unsigned s = 0, m = 0;
    if (fscanf(f, "seq=%u\nmissed=%u", &s, &m) == 2) {
        *seq = s;
        *missed = m;
    }
    fclose(f);
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);

    time_t start = time(NULL);
    unsigned seq = 0, missed = 0;
    state_load(&seq, &missed);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        seq++;

        double readings[READINGS];
        unsigned char raw[READINGS * 8];
        size_t rawlen = 0;
        for (int i = 0; i < READINGS; i++) {
            readings[i] = (rng_next() % 10000) / 100.0;
            rawlen += (size_t)snprintf((char *)raw + rawlen,
                                       sizeof raw - rawlen,
                                       "%.2f;", readings[i]);
        }

        double mean, var;
        compute_stats(readings, READINGS, &mean, &var);
        unsigned long ck = fletcher_checksum(raw, rawlen);

        heartbeat(seq, &missed, ck);
        tcp_probe(seq);

        char body[2048];
        struct sockaddr_in sa;
        if (make_sockaddr(internal_http_ip, HTTP_PORT, &sa) == 0) {
            if (http_get(internal_http_ip, &sa, body, sizeof body) > 0) {
                int code = 0;
                sscanf(body, "HTTP/%*d.%*d %d", &code);
            }
        }

        for (size_t i = 0; i < EXTERNAL_COUNT; i++) {
            struct sockaddr_in ext;
            if (resolve_ipv4(external_hosts[i], &ext) == 0)
                http_get(external_hosts[i], &ext, body, sizeof body);
        }

        log_append(seq, mean, var, ck);
        rotate_logs(seq);

        char last[128];
        if (log_read_last(last, sizeof last) == 0) {
            unsigned lseq;
            double lmean, lvar;
            unsigned long lck;
            sscanf(last, "%u %lf %lf %lu", &lseq, &lmean, &lvar, &lck);
        }

        state_save(seq, missed);

        int rem = (int)(RUN_SECONDS - difftime(time(NULL), start));
        if (rem > 0)
            sleep(rem < 2 ? (unsigned)rem : 2u);
    }

    state_save(seq, missed);
    return 0;
}
