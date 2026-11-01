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
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define VARIATION_SEED   0x61b55f223a2dULL
#define RUN_SECONDS      120
#define LOOP_DELAY_SEC   3
#define NET_TIMEOUT_SEC  2
#define UDP_PORT         9999
#define TCP_PORT         8080
#define HTTP_PORT        80
#define LOG_PATH         "/tmp/iot_telemetry.log"
#define LOG_ROLL_PATH    "/tmp/iot_telemetry.log.1"
#define CSV_PATH         "/tmp/iot_readings.csv"
#define STATE_PATH       "/tmp/iot_state.dat"
#define LOG_MAX_BYTES    4096
#define READINGS_N       16
#define HTTP_BUF         512
#define TAIL_BYTES       512

static const char *internal_hosts[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};

typedef struct {
    double temp;
    double hum;
} reading_t;

typedef struct {
    double temp_mean;
    double temp_min;
    double temp_max;
    double hum_mean;
} stats_t;

/* ---------- CPU work: CRC-32 checksum ---------- */

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int k = 0; k < 8; k++) {
            if (crc & 1u)
                crc = (crc >> 1) ^ 0xEDB88320u;
            else
                crc >>= 1;
        }
    }
    return ~crc;
}

/* ---------- Simulated sensors ---------- */

static double clamp_d(double v, double lo, double hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static reading_t sample_sensor(unsigned int *rng, reading_t prev)
{
    reading_t r;
    double dt = ((double)rand_r(rng) / RAND_MAX) - 0.5;
    double dh = ((double)rand_r(rng) / RAND_MAX) - 0.5;

    r.temp = clamp_d(prev.temp + dt * 0.8, -10.0, 60.0);
    r.hum  = clamp_d(prev.hum + dh * 2.0, 0.0, 100.0);
    return r;
}

static stats_t compute_stats(const reading_t *rs, size_t n)
{
    stats_t s;
    double tsum = 0.0, hsum = 0.0;

    s.temp_min = rs[0].temp;
    s.temp_max = rs[0].temp;
    for (size_t i = 0; i < n; i++) {
        tsum += rs[i].temp;
        hsum += rs[i].hum;
        if (rs[i].temp < s.temp_min) s.temp_min = rs[i].temp;
        if (rs[i].temp > s.temp_max) s.temp_max = rs[i].temp;
    }
    s.temp_mean = tsum / (double)n;
    s.hum_mean  = hsum / (double)n;
    return s;
}

/* ---------- Local file activity under /tmp ---------- */

static void append_line(const char *path, const char *line)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

static void rotate_log_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_MAX_BYTES) {
        remove(LOG_ROLL_PATH);
        rename(LOG_PATH, LOG_ROLL_PATH);
    }
}

static int read_last_line(const char *path, char *out, size_t outsz)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return -1;

    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return -1;
    }
    long size = ftell(f);
    long start = size > TAIL_BYTES ? size - TAIL_BYTES : 0;
    fseek(f, start, SEEK_SET);

    char tail[TAIL_BYTES + 1];
    size_t n = fread(tail, 1, TAIL_BYTES, f);
    fclose(f);
    tail[n] = '\0';

    while (n > 0 && (tail[n - 1] == '\n' || tail[n - 1] == '\r'))
        tail[--n] = '\0';

    char *nl = strrchr(tail, '\n');
    const char *last = nl ? nl + 1 : tail;
    snprintf(out, outsz, "%s", last);
    return 0;
}

static unsigned long read_state_counter(void)
{
    unsigned long v = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return 0;
    if (fscanf(f, "%lu", &v) != 1)
        v = 0;
    fclose(f);
    return v;
}

static void write_state_counter(unsigned long v)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "%lu\n", v);
    fclose(f);
}

/* ---------- Network activity (bounded timeouts, errors ignored) ---------- */

static int connect_timed(const struct sockaddr *sa, socklen_t len, int timeout_sec)
{
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        fd_set wset;
        FD_ZERO(&wset);
        FD_SET(fd, &wset);
        struct timeval tv = {timeout_sec, 0};
        if (select(fd + 1, NULL, &wset, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t el = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);

    struct timeval rt = {timeout_sec, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &rt, sizeof rt);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &rt, sizeof rt);
    return fd;
}

static void send_udp_telemetry(const char *ip, const char *payload)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(UDP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);

    close(fd);
}

static void tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    int fd = connect_timed((struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_SEC);
    if (fd >= 0)
        close(fd);
}

static int http_get(int fd, const char *host)
{
    char req[256];
    int n = snprintf(req, sizeof req,
                     "GET / HTTP/1.1\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
                     "Connection: close\r\n\r\n", host);
    if (n < 0 || n >= (int)sizeof req)
        return -1;
    if (send(fd, req, (size_t)n, 0) < 0)
        return -1;

    char buf[HTTP_BUF];
    ssize_t got = recv(fd, buf, sizeof buf - 1, 0);
    if (got <= 0)
        return -1;
    buf[got] = '\0';

    int code = -1;
    sscanf(buf, "HTTP/%*s %d", &code);
    return code;
}

static void http_probe_internal(const char *ip)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(HTTP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    int fd = connect_timed((struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_SEC);
    if (fd < 0)
        return;
    http_get(fd, ip);
    close(fd);
}

static void probe_external(const char *host)
{
    struct addrinfo hints, *res = NULL, *p;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return;

    for (p = res; p != NULL; p = p->ai_next) {
        int fd = connect_timed(p->ai_addr, p->ai_addrlen, NET_TIMEOUT_SEC);
        if (fd >= 0) {
            http_get(fd, host);
            close(fd);
            break;
        }
    }
    freeaddrinfo(res);
}

/* ---------- Main telemetry loop ---------- */

int main(void)
{
    unsigned int rng = (unsigned int)(VARIATION_SEED ^ (VARIATION_SEED >> 32));
    reading_t prev = {25.0, 50.0};
    reading_t batch[READINGS_N];
    unsigned long counter = read_state_counter();
    unsigned long cycle = 0;
    time_t start = time(NULL);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        for (int i = 0; i < READINGS_N; i++) {
            prev = sample_sensor(&rng, prev);
            batch[i] = prev;
        }

        stats_t st = compute_stats(batch, READINGS_N);
        uint32_t crc = crc32_buf((const unsigned char *)batch, sizeof batch);

        char line[256];
        snprintf(line, sizeof line,
                 "cycle=%lu t_mean=%.2f t_min=%.2f t_max=%.2f h_mean=%.2f crc=%08lx\n",
                 cycle, st.temp_mean, st.temp_min, st.temp_max, st.hum_mean,
                 (unsigned long)crc);

        rotate_log_if_needed();
        append_line(LOG_PATH, line);

        for (int i = 0; i < READINGS_N; i++) {
            char row[96];
            snprintf(row, sizeof row, "%lu,%d,%.2f,%.2f\n", cycle, i,
                     batch[i].temp, batch[i].hum);
            append_line(CSV_PATH, row);
        }

        /* Telemetry to internal devices: UDP, TCP attempt, HTTP GET */
        for (size_t i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
            send_udp_telemetry(internal_hosts[i], line);
            tcp_probe(internal_hosts[i], TCP_PORT);
            http_probe_internal(internal_hosts[i]);
        }

        /* DNS lookup then HTTP GET to external hosts */
        for (size_t i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++)
            probe_external(external_hosts[i]);

        /* Read back the most recent record and persist state */
        char last[256];
        if (read_last_line(CSV_PATH, last, sizeof last) == 0)
            append_line(LOG_PATH, last);

        counter++;
        write_state_counter(counter);

        /* Occasionally rotate/delete our own /tmp artifacts */
        if (cycle % 10 == 9) {
            remove(LOG_ROLL_PATH);
            remove(CSV_PATH);
        }

        cycle++;

        double remaining = RUN_SECONDS - difftime(time(NULL), start);
        if (remaining > 0) {
            unsigned int nap = remaining < LOOP_DELAY_SEC ? (unsigned int)remaining + 1
                                                          : LOOP_DELAY_SEC;
            sleep(nap);
        }
    }

    return 0;
}
