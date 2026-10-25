/* iot_agent.c - benign IoT device agent simulation for OpenWrt (musl libc). */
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

#define RUN_SECONDS              120
#define LOOP_SLEEP_SECONDS       3
#define IO_TIMEOUT_MS           800
#define CONNECT_TIMEOUT_MS      800
#define CONTROLLER_PORT        8883
#define TELEMETRY_PORT         5140
#define TCP_PROBE_PORT         8080
#define HTTP_PORT                80
#define MISSED_ALERT_THRESHOLD    3
#define READINGS_PER_CYCLE       64
#define LOG_PATH        "/tmp/iot_telemetry.log"
#define LOG_ROTATED     "/tmp/iot_telemetry.log.1"
#define LOG_ROTATE_BYTES      4096L
#define STATE_PATH      "/tmp/iot_state.dat"
#define DEVICE_SEED      0x35920179cacbULL

static const char *const controller_ip = "172.50.0.1";
static const char *const telemetry_ip  = "172.50.0.2";
static const char *const gateway_ip    = "192.168.1.1";
static const char *const external_names[] = {
    "www.google.com", "www.bing.com", "example.com"
};
#define N_EXTERNAL (sizeof external_names / sizeof external_names[0])

typedef struct {
    uint32_t rng;
    unsigned long seq;
    unsigned long hb_acked;
    unsigned long hb_missed;
    unsigned consecutive_missed;
} agent_t;

static void set_timeouts(int fd, int ms)
{
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static uint32_t rng_next(uint32_t *s)
{
    *s = *s * 1664525u + 1013904223u;
    return *s;
}

static uint32_t crc32_buf(const unsigned char *d, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;
    for (i = 0; i < n; i++) {
        crc ^= d[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static int ipv4_addr(const char *ip, uint16_t port, struct sockaddr_in *sin)
{
    memset(sin, 0, sizeof *sin);
    sin->sin_family = AF_INET;
    sin->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sin->sin_addr) == 1 ? 0 : -1;
}

/* Non-blocking connect bounded by CONNECT_TIMEOUT_MS. Returns fd or -1. */
static int tcp_connect(const struct sockaddr_in *sin)
{
    int fd, flags, rc, err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)sin, sizeof *sin);
    if (rc < 0 && errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = CONNECT_TIMEOUT_MS / 1000;
        tv.tv_usec = (CONNECT_TIMEOUT_MS % 1000) * 1000;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc > 0) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }

    if (rc != 0) {
        close(fd);
        return -1;
    }

    fcntl(fd, F_SETFL, flags);
    set_timeouts(fd, IO_TIMEOUT_MS);
    return fd;
}

/* Heartbeat over UDP; a missing reply counts as a missed heartbeat. */
static void send_heartbeat(agent_t *a)
{
    struct sockaddr_in sin;
    char msg[96], reply[64];
    int n, fd, sent = 0;
    ssize_t r = -1;

    a->seq++;

    if (ipv4_addr(controller_ip, CONTROLLER_PORT, &sin) == 0) {
        fd = socket(AF_INET, SOCK_DGRAM, 0);
        if (fd >= 0) {
            set_timeouts(fd, IO_TIMEOUT_MS);
            if (connect(fd, (struct sockaddr *)&sin, sizeof sin) == 0) {
                n = snprintf(msg, sizeof msg,
                             "HB dev=35920179cacb seq=%lu missed=%lu\n",
                             a->seq, a->hb_missed);
                if (n > 0 && send(fd, msg, (size_t)n, 0) == n) {
                    sent = 1;
                    r = recv(fd, reply, sizeof reply, 0);
                }
            }
            close(fd);
        }
    }

    if (sent && r > 0) {
        a->hb_acked++;
        a->consecutive_missed = 0;
    } else {
        a->hb_missed++;
        a->consecutive_missed++;
    }
}

static int tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sin;
    int fd;

    if (ipv4_addr(ip, port, &sin) != 0)
        return -1;
    fd = tcp_connect(&sin);
    if (fd < 0)
        return -1;
    close(fd);
    return 0;
}

/* Simple HTTP/1.0 GET. Returns the status code, or -1 on failure. */
static int http_get(const char *host_hdr, const struct sockaddr_in *sin,
                    const char *path)
{
    char req[256], buf[256];
    int n, fd, code = -1;
    ssize_t r;
    char *sp;

    fd = tcp_connect(sin);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\n"
                 "User-Agent: iot-agent/1.0\r\nConnection: close\r\n\r\n",
                 path, host_hdr);
    if (n > 0 && n < (int)sizeof req &&
        send(fd, req, (size_t)n, MSG_NOSIGNAL) == n) {
        r = recv(fd, buf, sizeof buf - 1, 0);
        if (r > 5) {
            buf[r] = '\0';
            if (strncmp(buf, "HTTP/", 5) == 0) {
                sp = strchr(buf, ' ');
                if (sp)
                    code = atoi(sp + 1);
            }
        }
    }
    close(fd);
    return code;
}

/* getaddrinfo is bounded by the resolver timeouts in the system config. */
static int resolve_host(const char *name, uint16_t port, struct sockaddr_in *sin)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(name, NULL, &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;

    memset(sin, 0, sizeof *sin);
    sin->sin_family = AF_INET;
    sin->sin_port = htons(port);
    sin->sin_addr = ((struct sockaddr_in *)res->ai_addr)->sin_addr;
    freeaddrinfo(res);
    return 0;
}

static void append_log(const char *line)
{
    FILE *f;
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size >= LOG_ROTATE_BYTES) {
        unlink(LOG_ROTATED);
        rename(LOG_PATH, LOG_ROTATED);
    }

    f = fopen(LOG_PATH, "a");
    if (f) {
        fputs(line, f);
        fclose(f);
    }
}

static long log_line_count(void)
{
    FILE *f = fopen(LOG_PATH, "r");
    char buf[256];
    long lines = 0;

    if (!f)
        return 0;
    while (fgets(buf, sizeof buf, f))
        lines++;
    fclose(f);
    return lines;
}

static void send_telemetry(const char *line)
{
    struct sockaddr_in sin;
    int fd;

    if (ipv4_addr(telemetry_ip, TELEMETRY_PORT, &sin) != 0)
        return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    sendto(fd, line, strlen(line), 0, (struct sockaddr *)&sin, sizeof sin);
    close(fd);
}

/* Synthetic sensor readings, statistics and checksum, then log and send. */
static void telemetry_cycle(agent_t *a)
{
    double samples[READINGS_PER_CYCLE];
    unsigned char raw[READINGS_PER_CYCLE];
    double sum = 0.0, sq = 0.0, mn = 0.0, mx = 0.0, mean, var;
    char line[256];
    int i, n;
    time_t now = time(NULL);

    for (i = 0; i < READINGS_PER_CYCLE; i++) {
        uint32_t v = rng_next(&a->rng);
        samples[i] = 18.0 + (double)(v % 1500) / 100.0; /* 18.00 .. 33.00 C */
        raw[i] = (unsigned char)(v >> 24);
        sum += samples[i];
        sq += samples[i] * samples[i];
        if (i == 0 || samples[i] < mn)
            mn = samples[i];
        if (i == 0 || samples[i] > mx)
            mx = samples[i];
    }

    mean = sum / READINGS_PER_CYCLE;
    var = sq / READINGS_PER_CYCLE - mean * mean;
    if (var < 0.0)
        var = 0.0;

    n = snprintf(line, sizeof line,
                 "%ld seq=%lu mean=%.2f min=%.2f max=%.2f var=%.3f crc=%08lx missed=%lu\n",
                 (long)now, a->seq, mean, mn, mx, var,
                 (unsigned long)crc32_buf(raw, sizeof raw), a->hb_missed);
    if (n > 0 && n < (int)sizeof line) {
        append_log(line);
        send_telemetry(line);
    }
}

static void save_state(const agent_t *a)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "seq %lu\nacked %lu\nmissed %lu\nrng %lu\n",
            a->seq, a->hb_acked, a->hb_missed, (unsigned long)a->rng);
    fclose(f);
}

static void load_state(agent_t *a)
{
    FILE *f = fopen(STATE_PATH, "r");
    char key[16];
    unsigned long v;

    if (!f)
        return;
    while (fscanf(f, "%15s %lu", key, &v) == 2) {
        if (strcmp(key, "seq") == 0)
            a->seq = v;
        else if (strcmp(key, "acked") == 0)
            a->hb_acked = v;
        else if (strcmp(key, "missed") == 0)
            a->hb_missed = v;
        else if (strcmp(key, "rng") == 0)
            a->rng = (uint32_t)v;
    }
    fclose(f);
}

int main(void)
{
    agent_t a;
    struct sockaddr_in sin;
    time_t start = time(NULL);
    long elapsed;
    unsigned left;
    size_t i;
    char line[256];
    int n, ext_ok = 0, gw_code = -1, tcp8080 = -1, tcp80 = -1;

    memset(&a, 0, sizeof a);
    a.rng = (uint32_t)(DEVICE_SEED & 0xFFFFFFFFu) ^ (uint32_t)(DEVICE_SEED >> 32);
    load_state(&a);

    while ((elapsed = (long)(time(NULL) - start)) < RUN_SECONDS) {
        send_heartbeat(&a);

        if (a.consecutive_missed >= MISSED_ALERT_THRESHOLD) {
            n = snprintf(line, sizeof line,
                         "%ld ALERT controller silent for %u heartbeats\n",
                         (long)time(NULL), a.consecutive_missed);
            if (n > 0 && n < (int)sizeof line)
                append_log(line);
        }

        telemetry_cycle(&a);

        /* Internal TCP connect attempts and HTTP request. */
        tcp8080 = tcp_probe(telemetry_ip, TCP_PROBE_PORT);
        tcp80 = tcp_probe(gateway_ip, HTTP_PORT);
        if (ipv4_addr(gateway_ip, HTTP_PORT, &sin) == 0)
            gw_code = http_get(gateway_ip, &sin, "/status");

        /* External DNS lookup followed by HTTP GET on port 80. */
        ext_ok = 0;
        for (i = 0; i < N_EXTERNAL; i++) {
            if (resolve_host(external_names[i], HTTP_PORT, &sin) == 0 &&
                http_get(external_names[i], &sin, "/") > 0)
                ext_ok++;
        }

        n = snprintf(line, sizeof line,
                     "%ld NET seq=%lu tcp8080=%d tcp80=%d gw_http=%d ext_ok=%d/%d\n",
                     (long)time(NULL), a.seq, tcp8080, tcp80, gw_code,
                     ext_ok, (int)N_EXTERNAL);
        if (n > 0 && n < (int)sizeof line)
            append_log(line);

        /* Read back the log to verify the write and report its size. */
        (void)log_line_count();

        save_state(&a);

        elapsed = (long)(time(NULL) - start);
        if (elapsed >= RUN_SECONDS)
            break;
        left = (unsigned)(RUN_SECONDS - elapsed);
        sleep(left < LOOP_SLEEP_SECONDS ? left : LOOP_SLEEP_SECONDS);
    }

    save_state(&a);
    return 0;
}
