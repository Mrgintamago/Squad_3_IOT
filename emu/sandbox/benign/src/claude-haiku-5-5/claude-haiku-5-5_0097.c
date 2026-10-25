#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    5
#define SEED_HEX          "67177a4960fe"
#define LOG_PATH          "/tmp/iot_readings.log"
#define LOG_ROTATED       "/tmp/iot_readings.log.1"
#define STATE_PATH        "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES  4096
#define NET_TIMEOUT_SEC   2
#define UDP_PORT          5005
#define TCP_PORT          8080
#define HTTP_PORT         80
#define READINGS_PER_LOOP 16
#define LINE_MAX_LEN      160
#define RESP_BUF_LEN     512

static const char *internal_ips[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(internal_ips) / sizeof(internal_ips[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

typedef struct {
    unsigned int ts;
    double temp;
    double hum;
    unsigned int adc;
} reading_t;

/* ---------- CPU work: checksums and statistics ---------- */

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (k = 0; k < 8; k++) {
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
        }
    }
    return ~crc;
}

static uint32_t adler_like(const unsigned char *data, size_t len)
{
    uint32_t a = 1, b = 0;
    size_t i;

    for (i = 0; i < len; i++) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

static int cmp_double(const void *x, const void *y)
{
    double a = *(const double *)x;
    double b = *(const double *)y;
    return (a > b) - (a < b);
}

static double urand(unsigned int *seed)
{
    return (double)rand_r(seed) / ((double)RAND_MAX + 1.0);
}

static void gen_readings(unsigned int *seed, reading_t *out, int n, unsigned int base_ts)
{
    int i;

    for (i = 0; i < n; i++) {
        out[i].ts = base_ts + (unsigned int)(i * 5);
        out[i].temp = 18.0 + 10.0 * urand(seed);
        out[i].hum = 30.0 + 50.0 * urand(seed);
        out[i].adc = (unsigned int)(rand_r(seed) & 0x0FFF);
    }
}

static void compute_stats(const reading_t *r, int n,
                          double *mean, double *variance, double *median)
{
    double temps[READINGS_PER_LOOP];
    double sum = 0.0, var = 0.0;
    int i;

    for (i = 0; i < n; i++) {
        temps[i] = r[i].temp;
        sum += r[i].temp;
    }
    *mean = sum / n;

    for (i = 0; i < n; i++) {
        double d = r[i].temp - *mean;
        var += d * d;
    }
    *variance = var / n;

    qsort(temps, (size_t)n, sizeof(double), cmp_double);
    *median = (n % 2) ? temps[n / 2] : (temps[n / 2 - 1] + temps[n / 2]) / 2.0;
}

/* ---------- Disk activity under /tmp ---------- */

static long file_size(const char *path)
{
    struct stat st;

    if (stat(path, &st) != 0) {
        return -1;
    }
    return (long)st.st_size;
}

static void rotate_log_if_needed(void)
{
    long sz = file_size(LOG_PATH);

    if (sz >= LOG_ROTATE_BYTES) {
        remove(LOG_ROTATED);
        rename(LOG_PATH, LOG_ROTATED);
    }
}

static void append_line(const char *path, const char *line)
{
    FILE *fp = fopen(path, "a");

    if (fp == NULL) {
        return;
    }
    fputs(line, fp);
    fclose(fp);
}

/* Reads the log back, parses each record, and returns a CRC over the raw bytes. */
static uint32_t read_back_log(unsigned int *parsed_count, double *sum_temp)
{
    FILE *fp = fopen(LOG_PATH, "r");
    char line[LINE_MAX_LEN];
    uint32_t crc = 0;
    unsigned int ts, adc;
    double t, h;

    *parsed_count = 0;
    *sum_temp = 0.0;

    if (fp == NULL) {
        return 0;
    }

    while (fgets(line, sizeof(line), fp) != NULL) {
        size_t len = strlen(line);
        crc ^= crc32_buf((const unsigned char *)line, len);

        if (sscanf(line, "ts=%u;t=%lf;h=%lf;adc=%u", &ts, &t, &h, &adc) == 4) {
            (*parsed_count)++;
            *sum_temp += t;
        }
    }
    fclose(fp);
    return crc;
}

static void load_state(unsigned int *iter, uint32_t *last_crc)
{
    FILE *fp = fopen(STATE_PATH, "r");
    unsigned int it = 0, crc = 0;

    *iter = 0;
    *last_crc = 0;

    if (fp == NULL) {
        return;
    }
    if (fscanf(fp, "iter=%u crc=%x", &it, &crc) == 2) {
        *iter = it;
        *last_crc = (uint32_t)crc;
    }
    fclose(fp);
}

static void save_state(unsigned int iter, uint32_t crc)
{
    FILE *fp = fopen(STATE_PATH, "w");

    if (fp == NULL) {
        return;
    }
    fprintf(fp, "iter=%u crc=%08x\n", iter, (unsigned int)crc);
    fclose(fp);
}

/* ---------- Network activity (short timeouts, failures ignored) ---------- */

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc, err = 0;
    socklen_t el = sizeof(err);
    fd_set wfds;
    struct timeval tv;

    if (flags < 0) {
        return -1;
    }
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc != 0) {
        if (errno != EINPROGRESS) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err != 0) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return 0;
}

static void set_io_timeouts(int fd, int secs)
{
    struct timeval tv;

    tv.tv_sec = secs;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static void udp_send_telemetry(const char *payload, size_t len)
{
    int fd;
    size_t i;
    struct sockaddr_in sa;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return;
    }
    set_io_timeouts(fd, NET_TIMEOUT_SEC);

    for (i = 0; i < N_INTERNAL; i++) {
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_port = htons(UDP_PORT);
        if (inet_pton(AF_INET, internal_ips[i], &sa.sin_addr) != 1) {
            continue;
        }
        sendto(fd, payload, len, 0, (struct sockaddr *)&sa, sizeof(sa));
    }
    close(fd);
}

static void tcp_probe(const char *ip)
{
    int fd;
    struct sockaddr_in sa;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return;
    }

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TCP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        connect_timeout(fd, (struct sockaddr *)&sa, sizeof(sa), NET_TIMEOUT_SEC);
    }
    close(fd);
}

/* Resolves host (name or IP literal), sends a simple HTTP/1.0 GET, returns bytes read or -1. */
static long http_get(const char *host, int port, const char *path, uint32_t *crc_out)
{
    struct addrinfo hints, *res = NULL, *ai;
    char port_str[8];
    char req[256];
    char buf[RESP_BUF_LEN];
    long total = -1;
    ssize_t n;
    int fd, req_len;

    snprintf(port_str, sizeof(port_str), "%d", port);
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port_str, &hints, &res) != 0) {
        return -1;
    }

    req_len = snprintf(req, sizeof(req),
                       "GET %s HTTP/1.0\r\nHost: %s\r\n"
                       "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                       path, host);

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) {
            continue;
        }
        set_io_timeouts(fd, NET_TIMEOUT_SEC);

        if (connect_timeout(fd, ai->ai_addr, ai->ai_addrlen, NET_TIMEOUT_SEC) != 0) {
            close(fd);
            continue;
        }

        if (send(fd, req, (size_t)req_len, 0) == req_len) {
            total = 0;
            *crc_out = 0;
            while ((n = recv(fd, buf, sizeof(buf), 0)) > 0) {
                total += n;
                *crc_out ^= crc32_buf((const unsigned char *)buf, (size_t)n);
            }
        }
        close(fd);
        break;
    }

    freeaddrinfo(res);
    return total;
}

/* ---------- Main loop ---------- */

int main(void)
{
    unsigned int seed_lo, seed_hi;
    unsigned int seed;
    unsigned long long seed_raw;
    unsigned int iter;
    uint32_t prev_crc;
    time_t start, now;
    char hostname[64];
    reading_t readings[READINGS_PER_LOOP];
    double mean, variance, median;
    unsigned int parsed;
    double sum_temp;
    uint32_t log_crc, net_crc = 0;
    char line[LINE_MAX_LEN];
    char payload[256];
    long got;
    size_t i;
    int remaining;

    seed_raw = strtoull(SEED_HEX, NULL, 16);
    seed_lo = (unsigned int)(seed_raw & 0xFFFFFFFFu);
    seed_hi = (unsigned int)(seed_raw >> 32);
    seed = seed_lo ^ seed_hi;
    srand(seed);

    if (gethostname(hostname, sizeof(hostname)) != 0) {
        strcpy(hostname, "sensor-node");
    }
    hostname[sizeof(hostname) - 1] = '\0';

    load_state(&iter, &prev_crc);

    start = time(NULL);
    while ((now = time(NULL)) - start < RUN_SECONDS) {
        iter++;

        /* Sensor acquisition, statistics, and log write */
        gen_readings(&seed, readings, READINGS_PER_LOOP, (unsigned int)now);
        compute_stats(readings, READINGS_PER_LOOP, &mean, &variance, &median);

        rotate_log_if_needed();
        for (i = 0; i < READINGS_PER_LOOP; i++) {
            snprintf(line, sizeof(line), "ts=%u;t=%.2f;h=%.2f;adc=%u\n",
                     readings[i].ts, readings[i].temp, readings[i].hum, readings[i].adc);
            append_line(LOG_PATH, line);
        }

        /* Read back and parse the log, checksum it */
        log_crc = read_back_log(&parsed, &sum_temp);

        /* Occasionally remove the rotated log */
        if (iter % 7 == 0) {
            remove(LOG_ROTATED);
        }

        /* Telemetry payload with checksums */
        snprintf(payload, sizeof(payload),
                 "dev=%s iter=%u parsed=%u logcrc=%08x adler=%08x mean=%.2f var=%.3f med=%.2f\n",
                 hostname, iter, parsed, (unsigned int)log_crc,
                 (unsigned int)adler_like((const unsigned char *)payload, 0),
                 mean, variance, median);
        udp_send_telemetry(payload, strlen(payload));

        /* TCP connection attempts to internal addresses */
        for (i = 0; i < N_INTERNAL; i++) {
            tcp_probe(internal_ips[i]);
        }

        /* Simple HTTP request to the internal gateway */
        got = http_get("192.168.1.1", HTTP_PORT, "/status", &net_crc);
        (void)got;

        /* DNS lookup and HTTP GET to external hosts */
        for (i = 0; i < N_EXTERNAL; i++) {
            got = http_get(external_hosts[i], HTTP_PORT, "/", &net_crc);
            (void)got;
        }

        /* State file: store iteration and checksum of the previous state */
        save_state(iter, log_crc ^ net_crc ^ prev_crc);
        prev_crc = log_crc ^ net_crc;

        /* Sleep between iterations, never past the run window */
        remaining = (int)(RUN_SECONDS - (time(NULL) - start));
        if (remaining <= 0) {
            break;
        }
        sleep((unsigned int)(remaining < LOOP_SLEEP_SEC ? remaining : LOOP_SLEEP_SEC));
    }

    return 0;
}
