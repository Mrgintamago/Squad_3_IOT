/* iot_telemetry.c - simulated sensor telemetry agent (OpenWrt / musl) */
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

#define RUN_SECONDS     120
#define LOOP_SLEEP_S    2
#define NET_TIMEOUT_S   2
#define TELEMETRY_PORT  5683
#define HTTP_PORT       80
#define RX_BUF          512
#define RX_LIMIT        8192
#define ROTATE_BYTES    4096L
#define DEVICE_SEED     0x5088b84d4c3fUL

#define LOG_PATH        "/tmp/iot_telemetry.log"
#define READINGS_PATH   "/tmp/iot_readings.csv"
#define STATE_PATH      "/tmp/iot_state.cfg"

static const char *INTERNAL_HOSTS[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof INTERNAL_HOSTS / sizeof INTERNAL_HOSTS[0])
#define N_EXTERNAL (sizeof EXTERNAL_HOSTS / sizeof EXTERNAL_HOSTS[0])

typedef struct {
    double temp_c;
    double humidity;
} reading_t;

/* ---------- simulated sensors ---------- */

static reading_t sensor_read(unsigned tick)
{
    reading_t r;
    unsigned pos = tick % 40u;
    double tri = (pos < 20u) ? pos / 20.0 : (40u - pos) / 20.0;   /* 0..1 */
    double noise_t = ((double)rand() / RAND_MAX - 0.5) * 0.6;
    double noise_h = ((double)rand() / RAND_MAX - 0.5) * 2.0;

    r.temp_c = 20.0 + 3.0 * tri + noise_t;
    r.humidity = 45.0 + 10.0 * (1.0 - tri) + noise_h;
    return r;
}

/* ---------- networking (all calls bounded by timeouts) ---------- */

static void set_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = NET_TIMEOUT_S;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
}

static void send_telemetry_udp(const reading_t *r, unsigned tick)
{
    char msg[128];
    int n = snprintf(msg, sizeof msg,
                     "{\"t\":%u,\"temp\":%.2f,\"hum\":%.2f}",
                     tick, r->temp_c, r->humidity);
    if (n <= 0 || (size_t)n >= sizeof msg)
        return;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    set_timeouts(fd);

    for (size_t i = 0; i < N_INTERNAL; i++) {
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof sa);
        sa.sin_family = AF_INET;
        sa.sin_port = htons(TELEMETRY_PORT);
        if (inet_pton(AF_INET, INTERNAL_HOSTS[i], &sa.sin_addr) != 1)
            continue;
        (void)sendto(fd, msg, (size_t)n, 0, (struct sockaddr *)&sa, sizeof sa);
    }
    close(fd);
}

static int connect_with_timeout(const struct sockaddr *sa, socklen_t len)
{
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_timeouts(fd);            /* SO_SNDTIMEO bounds connect() on Linux */
    if (connect(fd, sa, len) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static size_t http_get(int fd, const char *host, const char *path)
{
    char req[256];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\n"
                     "Host: %s\r\n"
                     "User-Agent: iot-agent/1.0\r\n"
                     "Connection: close\r\n\r\n",
                     path, host);
    if (n <= 0 || (size_t)n >= sizeof req)
        return 0;
    if (send(fd, req, (size_t)n, 0) < 0)
        return 0;

    char buf[RX_BUF];
    size_t total = 0;
    ssize_t got;
    while (total < RX_LIMIT && (got = recv(fd, buf, sizeof buf, 0)) > 0)
        total += (size_t)got;
    return total;
}

static void probe_internal(const char *ip)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(HTTP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    int fd = connect_with_timeout((struct sockaddr *)&sa, sizeof sa);
    if (fd < 0)
        return;                  /* device unreachable: fail quietly */
    (void)http_get(fd, ip, "/status");
    close(fd);
}

static void fetch_external(const char *host)
{
    struct addrinfo hints, *res = NULL, *ai;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    /* Resolver timeouts come from /etc/resolv.conf on OpenWrt. */
    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        int fd = connect_with_timeout(ai->ai_addr, ai->ai_addrlen);
        if (fd >= 0) {
            (void)http_get(fd, host, "/");
            close(fd);
            break;
        }
    }
    freeaddrinfo(res);
}

/* ---------- local storage under /tmp ---------- */

static void append_line(const char *path, const char *line)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

static long file_size(const char *path)
{
    struct stat st;
    return (stat(path, &st) == 0) ? (long)st.st_size : 0L;
}

static void rotate_if_needed(const char *path)
{
    char rotated[128];
    if (file_size(path) < ROTATE_BYTES)
        return;
    snprintf(rotated, sizeof rotated, "%s.1", path);
    rename(path, rotated);       /* replaces the previous rotation */
}

static void remove_rotations(void)
{
    char rotated[128];
    snprintf(rotated, sizeof rotated, "%s.1", LOG_PATH);
    remove(rotated);
    snprintf(rotated, sizeof rotated, "%s.1", READINGS_PATH);
    remove(rotated);
}

static unsigned load_state(void)
{
    unsigned tick = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (f) {
        if (fscanf(f, "tick=%u", &tick) != 1)
            tick = 0;
        fclose(f);
    }
    return tick;
}

static void save_state(unsigned tick)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "tick=%u\n", tick);
    fclose(f);
}

/* ---------- CPU work: checksum and statistics ---------- */

static uint32_t fnv1a(const unsigned char *data, size_t len)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; i++) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h;
}

static uint32_t summarize_readings(void)
{
    FILE *f = fopen(READINGS_PATH, "r");
    if (!f)
        return 0;

    char line[128];
    double sum_t = 0.0, sum_t2 = 0.0;
    unsigned n = 0;
    uint32_t h = 2166136261u;

    while (fgets(line, sizeof line, f)) {
        unsigned tick;
        double t, hum;
        size_t len = strlen(line);
        for (size_t i = 0; i < len; i++) {
            h ^= (unsigned char)line[i];
            h *= 16777619u;
        }
        if (sscanf(line, "%u,%lf,%lf", &tick, &t, &hum) == 3) {
            sum_t += t;
            sum_t2 += t * t;
            n++;
        }
    }
    fclose(f);

    if (n > 0) {
        double mean = sum_t / n;
        double var = sum_t2 / n - mean * mean;
        if (var < 0.0)
            var = 0.0;
        (void)mean;
        (void)var;
    }
    return h;
}

/* ---------- main loop ---------- */

int main(void)
{
    srand((unsigned)(DEVICE_SEED ^ (DEVICE_SEED >> 32)));

    time_t start = time(NULL);
    unsigned tick = load_state();
    unsigned long cycle = 0;

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        reading_t r = sensor_read(tick);
        char line[128];
        snprintf(line, sizeof line, "%u,%.2f,%.2f\n", tick, r.temp_c, r.humidity);

        rotate_if_needed(READINGS_PATH);
        append_line(READINGS_PATH, line);
        rotate_if_needed(LOG_PATH);
        append_line(LOG_PATH, line);

        send_telemetry_udp(&r, tick);

        for (size_t i = 0; i < N_INTERNAL; i++)
            probe_internal(INTERNAL_HOSTS[i]);

        if (cycle % 3 == 0) {
            for (size_t i = 0; i < N_EXTERNAL; i++)
                fetch_external(EXTERNAL_HOSTS[i]);
        }

        (void)summarize_readings();

        if (cycle % 5 == 4)
            remove_rotations();

        save_state(tick);
        tick++;
        cycle++;
        sleep(LOOP_SLEEP_S);
    }

    save_state(tick);
    return 0;
}
