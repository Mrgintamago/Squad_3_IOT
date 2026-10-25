/* iot_heartbeat.c - benign IoT device heartbeat and telemetry task for OpenWrt (musl). */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#define RUN_SECONDS        120
#define LOOP_SLEEP_SEC     5
#define NET_TIMEOUT_SEC    2
#define READINGS_PER_LOOP  64
#define LOG_ROTATE_BYTES   4096L
#define BUF_SIZE           512
#define DEVICE_SEED        0xb844e3508d86ULL

#define CONTROLLER_IP      "172.50.0.1"
#define CONTROLLER_PORT    5683
#define TELEMETRY_PORT     9999
#define PROBE_PORT         8080
#define HTTP_PORT          80

#define LOG_PATH           "/tmp/iot_telemetry.log"
#define LOG_OLD            "/tmp/iot_telemetry.log.1"
#define STATE_PATH         "/tmp/iot_state.txt"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

static uint64_t rng_state = DEVICE_SEED;

static uint32_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static void set_sock_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static int make_addr(const char *ip, int port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof(*sa));
    sa->sin_family = AF_INET;
    sa->sin_port = htons((uint16_t)port);
    return (inet_pton(AF_INET, ip, &sa->sin_addr) == 1) ? 0 : -1;
}

/* Resolve an IPv4 address for a host name. Returns 0 on success. */
static int resolve_ipv4(const char *name, char *out, size_t outlen)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;
    int rc;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(name, NULL, &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;

    sin = (struct sockaddr_in *)res->ai_addr;
    if (inet_ntop(AF_INET, &sin->sin_addr, out, (socklen_t)outlen) == NULL) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

/* UDP heartbeat to the controller. Returns 1 if a reply arrived in time. */
static int send_heartbeat(unsigned seq, long uptime)
{
    char msg[BUF_SIZE];
    char reply[BUF_SIZE];
    struct sockaddr_in sa;
    int fd, n, ok = 0;
    ssize_t r;

    if (make_addr(CONTROLLER_IP, CONTROLLER_PORT, &sa) != 0)
        return 0;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return 0;
    set_sock_timeouts(fd);

    n = snprintf(msg, sizeof(msg), "HB seq=%u uptime=%ld\n", seq, uptime);
    if (n > 0 &&
        sendto(fd, msg, (size_t)n, MSG_NOSIGNAL,
               (struct sockaddr *)&sa, sizeof(sa)) == (ssize_t)n) {
        r = recvfrom(fd, reply, sizeof(reply), 0, NULL, NULL);
        if (r > 0)
            ok = 1;
    }

    close(fd);
    return ok;
}

/* Fire-and-forget UDP telemetry to an internal address. */
static void send_telemetry(const char *ip, unsigned seq, uint16_t csum)
{
    char msg[128];
    struct sockaddr_in sa;
    int fd, n;

    if (make_addr(ip, TELEMETRY_PORT, &sa) != 0)
        return;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    set_sock_timeouts(fd);

    n = snprintf(msg, sizeof(msg), "TLM seq=%u csum=%04x\n", seq, (unsigned)csum);
    if (n > 0)
        sendto(fd, msg, (size_t)n, MSG_NOSIGNAL,
               (struct sockaddr *)&sa, sizeof(sa));

    close(fd);
}

/* Short TCP connection attempt; the result is intentionally ignored. */
static void tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd;

    if (make_addr(ip, port, &sa) != 0)
        return;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return;
    set_sock_timeouts(fd);

    (void)connect(fd, (struct sockaddr *)&sa, sizeof(sa));
    close(fd);
}

/* Simple HTTP/1.1 GET. Returns the number of response bytes read, or -1. */
static long http_get(const char *host, const char *ip, int port)
{
    char req[BUF_SIZE];
    char resp[BUF_SIZE];
    struct sockaddr_in sa;
    int fd, n;
    ssize_t r;
    long total = -1;

    if (make_addr(ip, port, &sa) != 0)
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_sock_timeouts(fd);

    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
        close(fd);
        return -1;
    }

    n = snprintf(req, sizeof(req),
                 "GET / HTTP/1.1\r\nHost: %s\r\nUser-Agent: iot-device/1.0\r\n"
                 "Connection: close\r\n\r\n", host);
    if (n > 0 && send(fd, req, (size_t)n, MSG_NOSIGNAL) == (ssize_t)n) {
        r = recv(fd, resp, sizeof(resp) - 1, 0);
        if (r >= 0)
            total = (long)r;
    }

    close(fd);
    return total;
}

/* Heartbeat counters persisted across runs. */
static void save_state(unsigned seq, unsigned missed)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (f == NULL)
        return;
    fprintf(f, "seq=%u missed=%u\n", seq, missed);
    fclose(f);
}

static void load_state(unsigned *seq, unsigned *missed)
{
    FILE *f = fopen(STATE_PATH, "r");
    if (f == NULL)
        return;
    if (fscanf(f, "seq=%u missed=%u", seq, missed) != 2) {
        *seq = 0;
        *missed = 0;
    }
    fclose(f);
}

/* Rotate the telemetry log once it grows past the size limit. */
static void rotate_log_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_OLD);
}

static void log_line(const char *line)
{
    FILE *f;

    rotate_log_if_needed();
    f = fopen(LOG_PATH, "a");
    if (f == NULL)
        return;
    fputs(line, f);
    fclose(f);
}

/* Read the log back and count its lines. */
static long read_back_log(void)
{
    char line[256];
    long count = 0;
    FILE *f = fopen(LOG_PATH, "r");

    if (f == NULL)
        return 0;
    while (fgets(line, sizeof(line), f) != NULL)
        count++;
    fclose(f);
    return count;
}

static uint16_t fletcher16(const unsigned char *d, size_t n)
{
    uint16_t s1 = 0, s2 = 0;
    size_t i;

    for (i = 0; i < n; i++) {
        s1 = (uint16_t)((s1 + d[i]) % 255);
        s2 = (uint16_t)((s2 + s1) % 255);
    }
    return (uint16_t)((s2 << 8) | s1);
}

static void compute_stats(const int *v, size_t n, long *mean, long *var)
{
    long sum = 0, sq = 0;
    size_t i;

    for (i = 0; i < n; i++)
        sum += v[i];
    *mean = sum / (long)n;

    for (i = 0; i < n; i++) {
        long d = (long)v[i] - *mean;
        sq += d * d;
    }
    *var = sq / (long)n;
}

/* Generate readings, compute statistics and a checksum, parse them back, and log. */
static uint16_t process_readings(unsigned seq, unsigned missed)
{
    int values[READINGS_PER_LOOP];
    char buf[1024];
    char line[192];
    size_t off = 0, i;
    long mean = 0, var = 0, parsed_sum = 0;
    uint16_t csum;
    char *p;

    for (i = 0; i < READINGS_PER_LOOP; i++)
        values[i] = (int)(rng_next() % 1000) - 500;

    compute_stats(values, READINGS_PER_LOOP, &mean, &var);

    buf[0] = '\0';
    for (i = 0; i < READINGS_PER_LOOP; i++) {
        int n = snprintf(buf + off, sizeof(buf) - off, "%d,", values[i]);
        if (n < 0 || (size_t)n >= sizeof(buf) - off)
            break;
        off += (size_t)n;
    }

    csum = fletcher16((const unsigned char *)buf, off);

    /* Parse the serialized readings back and sum them. */
    p = buf;
    while (*p != '\0') {
        char *end;
        long v = strtol(p, &end, 10);
        if (end == p)
            break;
        parsed_sum += v;
        p = end;
        if (*p == ',')
            p++;
    }

    snprintf(line, sizeof(line),
             "seq=%u mean=%ld var=%ld csum=%04x parsed_sum=%ld missed=%u\n",
             seq, mean, var, (unsigned)csum, parsed_sum, missed);
    log_line(line);

    return csum;
}

int main(void)
{
    time_t start = time(NULL);
    unsigned seq = 0, missed = 0, iter = 0;
    size_t i;

    signal(SIGPIPE, SIG_IGN);

    load_state(&seq, &missed);
    remove(LOG_OLD);

    for (;;) {
        long elapsed = (long)difftime(time(NULL), start);
        long remaining;
        unsigned sleep_for;
        uint16_t csum;
        char host_ip[INET_ADDRSTRLEN];
        long status;

        if (elapsed >= RUN_SECONDS)
            break;

        seq++;
        iter++;

        /* Controller heartbeat; count missed replies. */
        if (!send_heartbeat(seq, elapsed))
            missed++;

        /* CPU work and local disk activity. */
        csum = process_readings(seq, missed);

        /* Telemetry, TCP probes and HTTP requests to internal addresses. */
        for (i = 0; i < N_INTERNAL; i++) {
            send_telemetry(internal_hosts[i], seq, csum);
            tcp_probe(internal_hosts[i], PROBE_PORT);
            (void)http_get(internal_hosts[i], internal_hosts[i], HTTP_PORT);
        }

        /* DNS lookup followed by a plain HTTP GET for external hosts. */
        for (i = 0; i < N_EXTERNAL; i++) {
            if (resolve_ipv4(external_hosts[i], host_ip, sizeof(host_ip)) == 0) {
                status = http_get(external_hosts[i], host_ip, HTTP_PORT);
            } else {
                status = -1;
            }
            {
                char line[128];
                snprintf(line, sizeof(line), "ext host=%s status=%ld\n",
                         external_hosts[i], status);
                log_line(line);
            }
        }

        /* Read the log back and rotate or delete old files occasionally. */
        {
            char line[96];
            snprintf(line, sizeof(line), "readback lines=%ld\n", read_back_log());
            log_line(line);
        }
        if (iter % 10 == 0)
            remove(LOG_OLD);

        save_state(seq, missed);

        /* Sleep between iterations without exceeding the total run time. */
        remaining = RUN_SECONDS - (long)difftime(time(NULL), start);
        if (remaining <= 0)
            break;
        sleep_for = (remaining < LOOP_SLEEP_SEC) ? (unsigned)remaining : LOOP_SLEEP_SEC;
        sleep(sleep_for);
    }

    save_state(seq, missed);
    return 0;
}
