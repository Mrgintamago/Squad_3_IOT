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
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS          120
#define IO_TIMEOUT_SEC       3
#define CONNECT_TIMEOUT_SEC  2
#define ROTATE_BYTES         4096
#define SEED                 0xb5e3376a346aULL

#define LOG_FILE             "/tmp/sensor_node.log"
#define LOG_BACKUP           "/tmp/sensor_node.log.1"
#define READINGS_FILE        "/tmp/sensor_readings.csv"
#define READINGS_BACKUP      "/tmp/sensor_readings.csv.1"
#define STATE_FILE           "/tmp/sensor_node.state"

static const char *internal_hosts[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};

static uint64_t rng_state;

static uint32_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static double rng_unit(void)
{
    return (rng_next() % 10000) / 10000.0;
}

static uint32_t crc32_update(uint32_t crc, const unsigned char *buf, size_t len)
{
    crc = ~crc;
    for (size_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static uint32_t burn_cpu(unsigned int rounds)
{
    unsigned char block[1024];
    uint32_t acc = 0;

    for (size_t i = 0; i < sizeof(block); i++)
        block[i] = (unsigned char)(rng_next() & 0xFF);

    for (unsigned int r = 0; r < (rounds % 64) + 16; r++)
        acc = crc32_update(acc, block, sizeof(block)) ^ r;

    return acc;
}

static void log_line(const char *msg)
{
    FILE *f = fopen(LOG_FILE, "a");
    if (!f)
        return;
    fprintf(f, "%ld %s\n", (long)time(NULL), msg);
    fclose(f);
}

static void rotate_if_needed(const char *path, const char *backup)
{
    struct stat st;

    if (stat(path, &st) == 0 && st.st_size > ROTATE_BYTES) {
        rename(path, backup);
    }
}

static void append_reading(double temp, double hum)
{
    FILE *f = fopen(READINGS_FILE, "a");
    if (!f)
        return;
    fprintf(f, "%ld,%.2f,%.2f\n", (long)time(NULL), temp, hum);
    fclose(f);
}

typedef struct {
    long n;
    double mean;
    double min;
    double max;
    double variance;
} stats_t;

static int compute_stats(const char *path, stats_t *s)
{
    char line[128];
    double sum = 0.0, sumsq = 0.0, var;
    FILE *f = fopen(path, "r");

    memset(s, 0, sizeof(*s));
    s->min = 1e9;
    s->max = -1e9;

    if (!f)
        return -1;

    while (fgets(line, sizeof(line), f)) {
        long ts;
        double t, h;
        if (sscanf(line, "%ld,%lf,%lf", &ts, &t, &h) != 3)
            continue;
        sum += t;
        sumsq += t * t;
        s->n++;
        if (t < s->min)
            s->min = t;
        if (t > s->max)
            s->max = t;
    }
    fclose(f);

    if (s->n == 0)
        return -1;

    s->mean = sum / (double)s->n;
    var = sumsq / (double)s->n - s->mean * s->mean;
    s->variance = var < 0.0 ? 0.0 : var;
    return 0;
}

static uint32_t file_crc(const char *path, long *size_out)
{
    unsigned char buf[256];
    uint32_t crc = 0;
    long total = 0;
    size_t n;
    FILE *f = fopen(path, "rb");

    if (!f) {
        *size_out = -1;
        return 0;
    }
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        crc = crc32_update(crc, buf, n);
        total += (long)n;
    }
    fclose(f);
    *size_out = total;
    return crc;
}

static void write_state(unsigned int seq, double temp, double hum, uint32_t c)
{
    FILE *f = fopen(STATE_FILE, "w");
    if (!f)
        return;
    fprintf(f, "seq=%u\ntemp=%.2f\nhum=%.2f\ncrc=%08x\n", seq, temp, hum, c);
    fclose(f);
}

static int make_addr(const char *ip, int port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof(*sa));
    sa->sin_family = AF_INET;
    sa->sin_port = htons((unsigned short)port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static void udp_send(const char *ip, int port, const char *msg)
{
    struct sockaddr_in sa;
    int fd;

    if (make_addr(ip, port, &sa) != 0)
        return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof(sa));
    close(fd);
}

static int connect_timeout(const struct sockaddr_in *sa, int secs)
{
    struct timeval tv, io;
    fd_set wfds;
    int err = 0, flags, rc, fd;
    socklen_t len = sizeof(err);

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)sa, sizeof(*sa));
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    io.tv_sec = IO_TIMEOUT_SEC;
    io.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof(io));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof(io));
    return fd;
}

static void tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd;

    if (make_addr(ip, port, &sa) != 0)
        return;
    fd = connect_timeout(&sa, CONNECT_TIMEOUT_SEC);
    if (fd >= 0)
        close(fd);
}

static int http_get(const struct sockaddr_in *sa, const char *host, const char *path)
{
    char req[512];
    char resp[128];
    int n, code = -1, fd;
    ssize_t got;
    char *sp;

    fd = connect_timeout(sa, CONNECT_TIMEOUT_SEC);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof(req),
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: sensor-node/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n <= 0 || n >= (int)sizeof(req) || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    got = recv(fd, resp, sizeof(resp) - 1, 0);
    close(fd);
    if (got <= 0)
        return -1;

    resp[got] = '\0';
    if (strncmp(resp, "HTTP/", 5) == 0) {
        sp = strchr(resp, ' ');
        if (sp)
            code = atoi(sp + 1);
    }
    return code;
}

static int resolve_ipv4(const char *name, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(name, "80", &hints, &res) != 0 || res == NULL)
        return -1;

    memcpy(out, res->ai_addr, sizeof(*out));
    freeaddrinfo(res);
    return 0;
}

int main(void)
{
    time_t start = time(NULL);
    unsigned int seq = 0;
    double temp = 21.0, hum = 45.0;
    char msg[192], payload[192];
    char path[128];
    stats_t st;
    uint32_t c;
    long remaining, size = 0;
    unsigned int slp;
    struct sockaddr_in sa;

    rng_state = SEED;
    log_line("node start");

    while (1) {
        time_t now = time(NULL);
        if (now - start >= RUN_SECONDS)
            break;

        seq++;

        /* simulated sensor reading, appended and read back */
        temp += (rng_unit() - 0.5) * 0.8;
        hum += (rng_unit() - 0.5) * 1.5;
        if (temp < -10.0) temp = -10.0;
        if (temp > 60.0) temp = 60.0;
        if (hum < 0.0) hum = 0.0;
        if (hum > 100.0) hum = 100.0;
        append_reading(temp, hum);

        if (compute_stats(READINGS_FILE, &st) == 0) {
            snprintf(msg, sizeof(msg), "stats n=%ld mean=%.2f min=%.2f max=%.2f var=%.3f",
                     st.n, st.mean, st.min, st.max, st.variance);
            log_line(msg);
        }

        /* CPU work */
        c = burn_cpu(seq);

        /* UDP telemetry and TCP/HTTP to internal addresses */
        snprintf(payload, sizeof(payload), "node=b5e3376a seq=%u temp=%.2f crc=%08x",
                 seq, temp, c);
        for (size_t i = 0; i < sizeof(internal_hosts) / sizeof(internal_hosts[0]); i++) {
            udp_send(internal_hosts[i], 5140, payload);
            tcp_probe(internal_hosts[i], 8080);

            if (make_addr(internal_hosts[i], 80, &sa) == 0) {
                snprintf(path, sizeof(path), "/status?seq=%u", seq);
                if (http_get(&sa, internal_hosts[i], path) < 0)
                    log_line("internal http unavailable");
            }
        }

        /* DNS lookup and HTTP GET to external hosts */
        for (size_t i = 0; i < sizeof(external_hosts) / sizeof(external_hosts[0]); i++) {
            if (resolve_ipv4(external_hosts[i], &sa) == 0) {
                if (http_get(&sa, external_hosts[i], "/") < 0)
                    log_line("external http unavailable");
            } else {
                log_line("dns lookup failed");
            }
        }

        /* periodic sync of the log to the server */
        if (seq % 4 == 0) {
            uint32_t fc = file_crc(LOG_FILE, &size);
            if (make_addr(internal_hosts[0], 80, &sa) == 0) {
                snprintf(path, sizeof(path), "/sync?crc=%08x&size=%ld", fc, size);
                if (http_get(&sa, internal_hosts[0], path) >= 0)
                    log_line("sync ok");
            }
        }

        /* rotation and occasional cleanup, limited to fixed /tmp files */
        rotate_if_needed(LOG_FILE, LOG_BACKUP);
        rotate_if_needed(READINGS_FILE, READINGS_BACKUP);
        if (rng_next() % 4 == 0)
            remove(LOG_BACKUP);

        write_state(seq, temp, hum, c);

        /* sleep 2-4 seconds, never past the run window */
        slp = 2 + rng_next() % 3;
        remaining = RUN_SECONDS - (long)(time(NULL) - start);
        if (remaining <= 0)
            break;
        if ((long)slp > remaining)
            slp = (unsigned int)remaining;
        sleep(slp);
    }

    log_line("node stop");
    return 0;
}
