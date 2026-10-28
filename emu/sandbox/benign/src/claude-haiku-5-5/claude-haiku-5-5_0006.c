#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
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

#define VARIATION_SEED     0x6a4a43786081ULL
#define RUN_SECONDS        120
#define ITER_SLEEP_SEC     5
#define NET_TIMEOUT_SEC    2
#define HTTP_PORT          80
#define TELEMETRY_PORT     9999
#define LOG_PATH           "/tmp/device_events.log"
#define READINGS_PATH      "/tmp/device_readings.csv"
#define STATE_PATH         "/tmp/device_state.dat"
#define LOG_MAX_BYTES      65536L
#define LOG_MAX_AGE_SEC    30
#define LOG_KEEP           3
#define READINGS_MAX_BYTES 8192L
#define READINGS_PER_ITER  64
#define RECV_BUF_SIZE      512

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])

static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

static time_t g_last_rotation = 0;

/* ---------- small helpers ---------- */

static uint32_t crc32_update(uint32_t crc, const unsigned char *p, size_t n) {
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return crc;
}

static uint32_t lcg_next(uint32_t *s) {
    *s = *s * 1103515245u + 12345u;
    return (*s >> 16) & 0x7FFFu;
}

static void set_socket_timeouts(int fd) {
    struct timeval tv;
    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int fill_sockaddr(struct sockaddr_in *sa, const char *ip, unsigned short port) {
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static int send_all(int fd, const char *buf, size_t len) {
    while (len > 0) {
        ssize_t n = send(fd, buf, len, 0);
        if (n <= 0)
            return -1;
        buf += n;
        len -= (size_t)n;
    }
    return 0;
}

/* ---------- logging and rotation ---------- */

static void rotated_name(char *buf, size_t len, int idx) {
    snprintf(buf, len, "%s.%d", LOG_PATH, idx);
}

static void rotate_logs(void) {
    char from[256], to[256];
    struct stat st;
    time_t now = time(NULL);
    int too_big = 0;
    int too_old = (now - g_last_rotation) >= LOG_MAX_AGE_SEC;

    if (stat(LOG_PATH, &st) == 0 && st.st_size >= LOG_MAX_BYTES)
        too_big = 1;
    if (!too_big && !too_old)
        return;

    g_last_rotation = now;
    if (stat(LOG_PATH, &st) != 0)
        return;

    rotated_name(to, sizeof to, LOG_KEEP);
    unlink(to);                         /* drop the oldest generation */
    for (int i = LOG_KEEP - 1; i >= 1; i--) {
        rotated_name(from, sizeof from, i);
        rotated_name(to, sizeof to, i + 1);
        rename(from, to);
    }
    rotated_name(to, sizeof to, 1);
    rename(LOG_PATH, to);
}

static void log_event(const char *msg) {
    FILE *f;
    rotate_logs();
    f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%ld %s\n", (long)time(NULL), msg);
    fclose(f);
}

/* ---------- disk activity: readings and state ---------- */

static void append_readings(uint32_t seed) {
    FILE *f;
    struct stat st;
    if (stat(READINGS_PATH, &st) == 0 && st.st_size >= READINGS_MAX_BYTES)
        unlink(READINGS_PATH);          /* occasional deletion of old data */

    f = fopen(READINGS_PATH, "a");
    if (!f)
        return;
    for (int i = 0; i < READINGS_PER_ITER; i++) {
        uint32_t v = lcg_next(&seed);
        fprintf(f, "%d,%u.%02u\n", i, (unsigned int)(v / 100u), (unsigned int)(v % 100u));
    }
    fclose(f);
}

/* Reads the readings file back, computes simple statistics and a checksum. */
static void analyze_readings(void) {
    FILE *f = fopen(READINGS_PATH, "r");
    char line[64];
    char msg[160];
    uint32_t crc = 0xFFFFFFFFu;
    long n = 0;
    double sum = 0.0, sumsq = 0.0, mn = 0.0, mx = 0.0;

    if (!f)
        return;
    while (fgets(line, sizeof line, f)) {
        unsigned int idx = 0, whole = 0, frac = 0;
        crc = crc32_update(crc, (const unsigned char *)line, strlen(line));
        if (sscanf(line, "%u,%u.%u", &idx, &whole, &frac) == 3) {
            double v = whole + frac / 100.0;
            if (n == 0 || v < mn) mn = v;
            if (n == 0 || v > mx) mx = v;
            sum += v;
            sumsq += v * v;
            n++;
        }
    }
    fclose(f);
    if (n == 0)
        return;

    {
        double mean = sum / (double)n;
        double var = sumsq / (double)n - mean * mean;
        if (var < 0.0)
            var = 0.0;
        snprintf(msg, sizeof msg,
                 "readings n=%ld mean=%.2f var=%.2f min=%.2f max=%.2f crc=%08lx",
                 n, mean, var, mn, mx, (unsigned long)(~crc));
    }
    log_event(msg);
}

static uint32_t load_state(void) {
    FILE *f = fopen(STATE_PATH, "r");
    unsigned long v = 0;
    if (f) {
        if (fscanf(f, "%lu", &v) != 1)
            v = 0;
        fclose(f);
    }
    return (uint32_t)v;
}

static void save_state(uint32_t v) {
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "%lu\n", (unsigned long)v);
    fclose(f);
}

/* ---------- network activity ---------- */

static void udp_telemetry(const char *ip, uint32_t seq) {
    struct sockaddr_in sa;
    char payload[96];
    int fd;

    if (fill_sockaddr(&sa, ip, TELEMETRY_PORT) != 0)
        return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    set_socket_timeouts(fd);
    snprintf(payload, sizeof payload, "{\"dev\":\"gw\",\"seq\":%lu,\"t\":%ld}",
             (unsigned long)seq, (long)time(NULL));
    sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static int tcp_probe(const char *ip, unsigned short port) {
    struct sockaddr_in sa;
    int fd, rc;

    if (fill_sockaddr(&sa, ip, port) != 0)
        return -1;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_socket_timeouts(fd);
    rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return rc;
}

/* Sends a simple HTTP/1.1 GET on an already connected socket.
   Returns the HTTP status code, or -1 on failure. */
static int http_get(int fd, const char *host, const char *path) {
    char req[320], resp[RECV_BUF_SIZE];
    int status = -1;
    ssize_t n;

    snprintf(req, sizeof req,
             "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: device-agent/1.0\r\n"
             "Connection: close\r\n\r\n", path, host);
    if (send_all(fd, req, strlen(req)) != 0)
        return -1;
    n = recv(fd, resp, sizeof resp - 1, 0);
    if (n <= 0)
        return -1;
    resp[n] = '\0';
    sscanf(resp, "HTTP/%*s %d", &status);
    return status;
}

static void internal_http(const char *ip) {
    struct sockaddr_in sa;
    char msg[128];
    int fd, st = -1;

    if (fill_sockaddr(&sa, ip, HTTP_PORT) != 0)
        return;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return;
    set_socket_timeouts(fd);
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) == 0)
        st = http_get(fd, ip, "/status");
    close(fd);

    snprintf(msg, sizeof msg, "http internal %s status=%d", ip, st);
    log_event(msg);
}

static void external_http(const char *host) {
    struct addrinfo hints, *res = NULL, *ai;
    char msg[160];
    int rc, fd = -1, st = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    /* The system resolver applies its own timeout, so the lookup stays bounded. */
    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0) {
        snprintf(msg, sizeof msg, "dns %s failed: %s", host, gai_strerror(rc));
        log_event(msg);
        return;
    }
    for (ai = res; ai && fd < 0; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        set_socket_timeouts(fd);
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) != 0) {
            close(fd);
            fd = -1;
        }
    }
    freeaddrinfo(res);

    if (fd < 0) {
        snprintf(msg, sizeof msg, "http external %s unreachable", host);
        log_event(msg);
        return;
    }
    st = http_get(fd, host, "/");
    close(fd);

    snprintf(msg, sizeof msg, "http external %s status=%d", host, st);
    log_event(msg);
}

/* ---------- main loop ---------- */

int main(void) {
    time_t start = time(NULL);
    time_t elapsed;
    uint32_t counter = load_state();
    uint32_t seed = (uint32_t)(VARIATION_SEED ^ (VARIATION_SEED >> 32)) ^ counter;
    size_t i;

    g_last_rotation = start;
    log_event("device agent started");

    for (;;) {
        counter++;

        /* disk and CPU work */
        append_readings(seed + counter);
        analyze_readings();

        /* network work, all bounded by short timeouts */
        for (i = 0; i < N_INTERNAL; i++) {
            udp_telemetry(internal_hosts[i], counter);
            tcp_probe(internal_hosts[i], HTTP_PORT);
        }
        internal_http(internal_hosts[counter % N_INTERNAL]);
        external_http(external_hosts[counter % N_EXTERNAL]);

        save_state(counter);

        elapsed = time(NULL) - start;
        if (elapsed >= RUN_SECONDS)
            break;
        {
            unsigned int left = (unsigned int)(RUN_SECONDS - elapsed);
            sleep(left < ITER_SLEEP_SEC ? left : ITER_SLEEP_SEC);
        }
    }

    log_event("device agent finished");
    return 0;
}
