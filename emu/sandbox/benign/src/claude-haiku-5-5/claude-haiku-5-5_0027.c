#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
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

#define RUN_SECONDS         120
#define LOOP_SLEEP_SEC      5
#define NET_TIMEOUT_SEC     2
#define SAMPLE_COUNT        32
#define READ_BUF_SIZE       1024
#define LOG_ROTATE_BYTES    (64L * 1024L)
#define TELEMETRY_PORT      9000
#define TCP_PROBE_PORT      8080
#define HTTP_PORT           80

#define LOG_PATH            "/tmp/sensor_telemetry.log"
#define LOG_ROTATED_PATH    "/tmp/sensor_telemetry.log.1"
#define STATE_PATH          "/tmp/sensor_state.dat"

static const char *const internal_hosts[] = {
    "172.50.0.1",
    "172.50.0.2",
    "192.168.1.1"
};
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))

static const char *const external_hosts[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

static uint32_t rng_state;

/* Derive the PRNG seed from the hex variation string. */
static void seed_from_string(const char *s)
{
    rng_state = 2166136261u;
    for (; *s; s++) {
        rng_state ^= (uint32_t)(unsigned char)*s;
        rng_state *= 16777619u;
    }
}

static uint32_t rng_next(void)
{
    rng_state = rng_state * 1103515245u + 12345u;
    return (rng_state >> 16) & 0x7fffu;
}

/* Bitwise CRC-32 (IEEE 802.3). */
static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (k = 0; k < 8; k++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

/* ---------- Sensor processing (CPU work) ---------- */

struct stats {
    long mean;
    long variance;
    long min;
    long max;
    uint32_t crc;
};

static void compute_sensor_stats(struct stats *out)
{
    int32_t samples[SAMPLE_COUNT];
    long sum = 0;
    long sq_sum = 0;
    long min_v;
    long max_v;
    int i;

    /* Simulated temperature readings in centi-degrees C. */
    for (i = 0; i < SAMPLE_COUNT; i++) {
        samples[i] = 2150 + (int32_t)(rng_next() % 400) - 200;
    }

    min_v = samples[0];
    max_v = samples[0];
    for (i = 0; i < SAMPLE_COUNT; i++) {
        sum += samples[i];
        sq_sum += (long)samples[i] * samples[i];
        if (samples[i] < min_v) min_v = samples[i];
        if (samples[i] > max_v) max_v = samples[i];
    }

    out->mean = sum / SAMPLE_COUNT;
    out->variance = sq_sum / SAMPLE_COUNT - out->mean * out->mean;
    out->min = min_v;
    out->max = max_v;
    out->crc = crc32_buf((const unsigned char *)samples, sizeof(samples));
}

/* ---------- Network helpers ---------- */

static void set_io_timeouts(int fd, int seconds)
{
    struct timeval tv;

    tv.tv_sec = seconds;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static int make_addr(struct sockaddr_in *addr, const char *ip, unsigned short port)
{
    memset(addr, 0, sizeof(*addr));
    addr->sin_family = AF_INET;
    addr->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &addr->sin_addr) == 1 ? 0 : -1;
}

/* Non-blocking connect bounded by a select() timeout. Returns fd or -1. */
static int connect_with_timeout(const struct sockaddr_in *addr, int seconds)
{
    int fd;
    int flags;
    int rc;
    int err = 0;
    socklen_t len = sizeof(err);
    fd_set wfds;
    struct timeval tv;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        return -1;
    }

    rc = connect(fd, (const struct sockaddr *)addr, sizeof(*addr));
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = seconds;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0 || err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    set_io_timeouts(fd, seconds);
    return fd;
}

static void send_udp_telemetry(const char *ip, const char *payload, size_t len)
{
    struct sockaddr_in addr;
    int fd;

    if (make_addr(&addr, ip, TELEMETRY_PORT) != 0) {
        return;
    }
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return;
    }
    set_io_timeouts(fd, NET_TIMEOUT_SEC);
    sendto(fd, payload, len, 0, (const struct sockaddr *)&addr, sizeof(addr));
    close(fd);
}

static void tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in addr;
    int fd;

    if (make_addr(&addr, ip, port) != 0) {
        return;
    }
    fd = connect_with_timeout(&addr, NET_TIMEOUT_SEC);
    if (fd >= 0) {
        close(fd);
    }
}

/* Sends a simple HTTP/1.0 GET and returns the number of response bytes, or -1. */
static long http_get(const char *ip, const char *host_header, const char *path)
{
    struct sockaddr_in addr;
    char req[512];
    char buf[READ_BUF_SIZE];
    long total = 0;
    ssize_t n;
    int fd;
    int req_len;

    if (make_addr(&addr, ip, HTTP_PORT) != 0) {
        return -1;
    }

    fd = connect_with_timeout(&addr, NET_TIMEOUT_SEC);
    if (fd < 0) {
        return -1;
    }

    req_len = snprintf(req, sizeof(req),
                       "GET %s HTTP/1.0\r\n"
                       "Host: %s\r\n"
                       "User-Agent: sensor-node/1.0\r\n"
                       "Connection: close\r\n"
                       "\r\n",
                       path, host_header);
    if (req_len < 0 || (size_t)req_len >= sizeof(req)) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)req_len, 0) != req_len) {
        close(fd);
        return -1;
    }

    while ((n = recv(fd, buf, sizeof(buf), 0)) > 0) {
        total += (long)n;
    }

    close(fd);
    return total;
}

static int resolve_ipv4(const char *host, char *out, size_t outlen)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct sockaddr_in *sin;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, NULL, &hints, &res) != 0 || res == NULL) {
        return -1;
    }

    sin = (struct sockaddr_in *)res->ai_addr;
    if (inet_ntop(AF_INET, &sin->sin_addr, out, (socklen_t)outlen) == NULL) {
        freeaddrinfo(res);
        return -1;
    }

    freeaddrinfo(res);
    return 0;
}

/* ---------- File helpers (disk activity) ---------- */

static void append_log_line(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");

    if (f == NULL) {
        return;
    }
    fputs(line, f);
    fclose(f);
}

static void rotate_log_if_needed(unsigned long iteration)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        rename(LOG_PATH, LOG_ROTATED_PATH);
    }

    /* Remove the old rotated log every few iterations. */
    if (iteration % 5 == 0) {
        remove(LOG_ROTATED_PATH);
    }
}

static void write_state(unsigned long iteration, uint32_t last_crc)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (f == NULL) {
        return;
    }
    fprintf(f, "iterations=%lu\nlast_crc=%08lx\n",
            iteration, (unsigned long)last_crc);
    fclose(f);
}

static int read_state(unsigned long *iteration)
{
    FILE *f = fopen(STATE_PATH, "r");
    int ok = 0;

    if (f == NULL) {
        return -1;
    }
    if (fscanf(f, "iterations=%lu", iteration) == 1) {
        ok = 1;
    }
    fclose(f);
    return ok ? 0 : -1;
}

/* ---------- Main work cycle ---------- */

static void run_cycle(unsigned long iteration)
{
    struct stats st;
    char line[256];
    char payload[256];
    char resolved[INET_ADDRSTRLEN];
    char host_hdr[64];
    unsigned long readback = 0;
    size_t i;
    int n;
    long mean_abs;

    compute_sensor_stats(&st);

    mean_abs = st.mean < 0 ? -st.mean : st.mean;

    n = snprintf(line, sizeof(line),
                 "%lu,%ld,%ld,%ld,%ld,%08lx\n",
                 iteration, st.mean, st.min, st.max, st.variance,
                 (unsigned long)st.crc);
    if (n > 0 && (size_t)n < sizeof(line)) {
        append_log_line(line);
    }

    rotate_log_if_needed(iteration);

    /* UDP telemetry to internal collectors. */
    n = snprintf(payload, sizeof(payload),
                 "dev=node01 seq=%lu mean=%ld crc=%08lx\n",
                 iteration, mean_abs, (unsigned long)st.crc);
    if (n > 0 && (size_t)n < sizeof(payload)) {
        for (i = 0; i < N_INTERNAL; i++) {
            send_udp_telemetry(internal_hosts[i], payload, (size_t)n);
        }
    }

    /* TCP connection attempt and a simple HTTP request on the internal LAN. */
    tcp_probe(internal_hosts[1], TCP_PROBE_PORT);
    http_get(internal_hosts[2], internal_hosts[2], "/status");

    /* DNS lookup followed by HTTP GET for each external host. */
    for (i = 0; i < N_EXTERNAL; i++) {
        if (resolve_ipv4(external_hosts[i], resolved, sizeof(resolved)) == 0) {
            snprintf(host_hdr, sizeof(host_hdr), "%s", external_hosts[i]);
            http_get(resolved, host_hdr, "/");
        }
    }

    /* Persist state and read it back to verify. */
    write_state(iteration, st.crc);
    if (read_state(&readback) == 0 && readback != iteration) {
        write_state(iteration, st.crc);
    }
}

int main(void)
{
    time_t start;
    time_t now;
    unsigned long iteration = 0;
    int remaining;
    int sleep_for;

    signal(SIGPIPE, SIG_IGN);
    seed_from_string("033e15963c0a");

    if (read_state(&iteration) != 0) {
        iteration = 0;
    }

    start = time(NULL);

    for (;;) {
        now = time(NULL);
        remaining = RUN_SECONDS - (int)(now - start);
        if (remaining <= 0) {
            break;
        }

        iteration++;
        run_cycle(iteration);

        now = time(NULL);
        remaining = RUN_SECONDS - (int)(now - start);
        if (remaining <= 0) {
            break;
        }

        sleep_for = remaining < LOOP_SLEEP_SEC ? remaining : LOOP_SLEEP_SEC;
        sleep((unsigned int)sleep_for);
    }

    return 0;
}
