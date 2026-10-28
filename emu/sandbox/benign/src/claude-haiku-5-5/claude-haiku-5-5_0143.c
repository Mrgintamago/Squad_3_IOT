#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdarg.h>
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

#define RUN_SECONDS        120
#define LOOP_SLEEP_MS      2000
#define SOCK_TIMEOUT_SEC   2
#define BATCH_MAX          16
#define MSG_MAX            160
#define ROTATE_BYTES       4096
#define WINDOW             32
#define VARIATION_SEED     0x73e7a7efd613ULL
#define TELEMETRY_PORT     9100

static const char *INTERNAL_HOSTS[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };

static const char *PATH_STATE    = "/tmp/iot_state.dat";
static const char *PATH_READINGS = "/tmp/iot_readings.csv";
static const char *PATH_ROTATED  = "/tmp/iot_readings.csv.1";
static const char *PATH_BATCH    = "/tmp/iot_batch.log";

typedef struct {
    char msgs[BATCH_MAX][MSG_MAX];
    int  count;
} batch_t;

/* ---------- timing ---------- */

static double elapsed_seconds(const struct timespec *start) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)(now.tv_sec - start->tv_sec) +
           (double)(now.tv_nsec - start->tv_nsec) / 1e9;
}

static void sleep_ms(long ms) {
    struct timespec ts;
    ts.tv_sec  = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

/* ---------- batching ---------- */

static void batch_flush(batch_t *b) {
    FILE *f;
    int i;

    if (b->count == 0)
        return;
    f = fopen(PATH_BATCH, "a");
    if (f) {
        for (i = 0; i < b->count; i++)
            fprintf(f, "%s\n", b->msgs[i]);
        fclose(f);
    }
    b->count = 0;
}

static void batch_add(batch_t *b, const char *fmt, ...) {
    va_list ap;

    if (b->count >= BATCH_MAX)
        batch_flush(b);
    va_start(ap, fmt);
    vsnprintf(b->msgs[b->count], MSG_MAX, fmt, ap);
    va_end(ap);
    b->count++;
}

/* ---------- sockets ---------- */

static void set_timeouts(int fd) {
    struct timeval tv;

    tv.tv_sec  = SOCK_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static void udp_send(const char *ip, unsigned short port, const char *payload) {
    struct sockaddr_in sa;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port   = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    set_timeouts(fd);
    sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static int tcp_connect_ip(const char *ip, unsigned short port) {
    struct sockaddr_in sa;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port   = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_timeouts(fd);
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/* Sends a simple HTTP/1.0 GET on an already-connected socket.
 * Returns the HTTP status code, or -1 on failure. Caller closes fd. */
static int http_get(int fd, const char *host, const char *path) {
    char req[256];
    char resp[512];
    char drain[256];
    int n, status = -1, total = 0;
    ssize_t r;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\n"
                 "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                 path, host);
    if (n <= 0 || (size_t)n >= sizeof req)
        return -1;
    if (send(fd, req, (size_t)n, 0) < 0)
        return -1;

    r = recv(fd, resp, sizeof resp - 1, 0);
    if (r > 0) {
        resp[r] = '\0';
        sscanf(resp, "HTTP/%*s %d", &status);
    }
    while (total < 2048 && (r = recv(fd, drain, sizeof drain, 0)) > 0)
        total += (int)r;

    return status;
}

/* ---------- probes ---------- */

static void probe_internal(const char *ip, batch_t *b) {
    int fd = tcp_connect_ip(ip, 1883);

    if (fd >= 0) {
        batch_add(b, "iot/link open ip=%s port=1883", ip);
        close(fd);
    } else {
        batch_add(b, "iot/link closed ip=%s port=1883", ip);
    }
}

static void http_internal(batch_t *b) {
    int fd = tcp_connect_ip("192.168.1.1", 80);
    int status = -1;

    if (fd >= 0) {
        status = http_get(fd, "192.168.1.1", "/status");
        close(fd);
    }
    batch_add(b, "iot/http host=192.168.1.1 status=%d", status);
}

static void probe_external(const char *host, batch_t *b) {
    struct addrinfo hints, *res = NULL;
    int fd, rc, status;

    memset(&hints, 0, sizeof hints);
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL) {
        batch_add(b, "iot/dns unresolved host=%s", host);
        return;
    }

    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0) {
        set_timeouts(fd);
        if (connect(fd, res->ai_addr, res->ai_addrlen) == 0) {
            status = http_get(fd, host, "/");
            batch_add(b, "iot/http host=%s status=%d", host, status);
        } else {
            batch_add(b, "iot/http host=%s connect-failed", host);
        }
        close(fd);
    }
    freeaddrinfo(res);
}

/* ---------- readings, CPU work, files ---------- */

static uint32_t lcg_next(uint32_t *s) {
    *s = *s * 1664525u + 1013904223u;
    return *s;
}

static uint32_t crc32_buf(const unsigned char *buf, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= buf[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
    }
    return ~crc;
}

static void window_stats(const double *v, int n, double *mean, double *var) {
    double s = 0.0, ss = 0.0;
    int i;

    for (i = 0; i < n; i++)
        s += v[i];
    *mean = s / n;
    for (i = 0; i < n; i++) {
        double d = v[i] - *mean;
        ss += d * d;
    }
    *var = ss / n;
}

static void append_reading(unsigned iter, double value) {
    FILE *f = fopen(PATH_READINGS, "a");

    if (!f)
        return;
    fprintf(f, "%u,%.2f\n", iter, value);
    fclose(f);
}

static void rotate_if_needed(void) {
    struct stat st;

    if (stat(PATH_READINGS, &st) == 0 && st.st_size > ROTATE_BYTES) {
        remove(PATH_ROTATED);
        rename(PATH_READINGS, PATH_ROTATED);
    }
}

static uint32_t read_back_crc(void) {
    unsigned char buf[ROTATE_BYTES + 1];
    FILE *f = fopen(PATH_READINGS, "rb");
    size_t n;

    if (!f)
        return 0;
    n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    return crc32_buf(buf, n);
}

static unsigned load_state(void) {
    unsigned it = 0;
    FILE *f = fopen(PATH_STATE, "r");

    if (f) {
        if (fscanf(f, "iter=%u", &it) != 1)
            it = 0;
        fclose(f);
    }
    return it;
}

static void save_state(unsigned iter, uint32_t crc) {
    FILE *f = fopen(PATH_STATE, "w");

    if (!f)
        return;
    fprintf(f, "iter=%u\ncrc=%08lx\n", iter, (unsigned long)crc);
    fclose(f);
}

/* ---------- main ---------- */

int main(void) {
    struct timespec start;
    batch_t batch;
    double window[WINDOW];
    int wcount = 0, wpos = 0;
    unsigned iter, i;
    uint32_t rng, crc = 0;

    clock_gettime(CLOCK_MONOTONIC, &start);
    memset(&batch, 0, sizeof batch);
    iter = load_state();
    rng  = (uint32_t)(VARIATION_SEED ^ iter);

    for (;;) {
        double elapsed = elapsed_seconds(&start);
        double remaining, value, mean, var;
        long sleep_for;

        if (elapsed >= RUN_SECONDS)
            break;
        iter++;

        /* synthetic sensor reading and rolling statistics */
        value = 20.0 + (double)(lcg_next(&rng) % 1000) / 100.0;
        append_reading(iter, value);
        window[wpos] = value;
        wpos = (wpos + 1) % WINDOW;
        if (wcount < WINDOW)
            wcount++;
        window_stats(window, wcount, &mean, &var);
        batch_add(&batch, "iot/telemetry seq=%u temp=%.2f mean=%.2f var=%.4f",
                  iter, value, mean, var);

        /* UDP telemetry and link checks to internal addresses */
        for (i = 0; i < sizeof INTERNAL_HOSTS / sizeof INTERNAL_HOSTS[0]; i++) {
            char payload[MSG_MAX];

            snprintf(payload, sizeof payload, "seq=%u temp=%.2f", iter, value);
            udp_send(INTERNAL_HOSTS[i], TELEMETRY_PORT, payload);
            probe_internal(INTERNAL_HOSTS[i], &batch);
        }
        http_internal(&batch);

        /* DNS lookup and HTTP GET to external hosts */
        for (i = 0; i < sizeof EXTERNAL_HOSTS / sizeof EXTERNAL_HOSTS[0]; i++)
            probe_external(EXTERNAL_HOSTS[i], &batch);

        /* read back the readings file, rotate if large, persist batch and state */
        crc = read_back_crc();
        rotate_if_needed();
        batch_flush(&batch);
        save_state(iter, crc);

        remaining = RUN_SECONDS - elapsed_seconds(&start);
        if (remaining <= 0)
            break;
        sleep_for = LOOP_SLEEP_MS;
        if (remaining * 1000.0 < (double)sleep_for)
            sleep_for = (long)(remaining * 1000.0);
        sleep_ms(sleep_for);
    }

    batch_flush(&batch);
    return 0;
}
