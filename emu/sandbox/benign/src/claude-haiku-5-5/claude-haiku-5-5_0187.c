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
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS          120
#define IO_TIMEOUT_SEC       2
#define CONNECT_TIMEOUT_SEC  2
#define TELEMETRY_PORT       9000
#define HTTP_PORT            80
#define SAMPLES_PER_ITER     32
#define MAX_SAMPLES          256
#define LOG_ROTATE_BYTES     4096
#define LOG_PATH             "/tmp/iot_telemetry.log"
#define LOG_ROTATE_PATH      "/tmp/iot_telemetry.log.1"
#define STATE_PATH           "/tmp/iot_state.dat"

static const char *internal_hosts[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

struct reading {
    int temp_x10;
    int hum_x10;
    int press_hpa;
};

struct summary {
    int count;
    int mean_x10;
    int sd_x10;
};

static uint64_t rng_state;
static uint32_t last_batch_crc;
static int last_iteration;
static struct summary summary;

/* ---------- random numbers and checksums ---------- */

static uint64_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static int rng_range(int lo, int hi)
{
    return lo + (int)(rng_next() % (uint64_t)(hi - lo + 1));
}

static uint32_t crc32_buf(const void *data, size_t len)
{
    const unsigned char *p = data;
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int b;

    for (i = 0; i < len; i++) {
        crc ^= p[i];
        for (b = 0; b < 8; b++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
    }
    return ~crc;
}

static int isqrt_int(long long n)
{
    long long x, y;

    if (n <= 0)
        return 0;
    x = n;
    y = (x + 1) / 2;
    while (y < x) {
        x = y;
        y = (x + n / x) / 2;
    }
    return (int)x;
}

/* ---------- sensor simulation and local storage ---------- */

static void sample_sensors(struct reading *buf, int n)
{
    int i;

    for (i = 0; i < n; i++) {
        buf[i].temp_x10 = rng_range(180, 350);
        buf[i].hum_x10 = rng_range(300, 700);
        buf[i].press_hpa = rng_range(990, 1030);
    }
}

static int append_samples(const struct reading *buf, int n, int iteration)
{
    FILE *fp;
    char fields[48];
    int i;

    fp = fopen(LOG_PATH, "a");
    if (!fp)
        return -1;

    for (i = 0; i < n; i++) {
        snprintf(fields, sizeof(fields), "%d,%d,%d",
                 buf[i].temp_x10, buf[i].hum_x10, buf[i].press_hpa);
        fprintf(fp, "%d,%d,%s,%08x\n", iteration, i, fields,
                (unsigned int)crc32_buf(fields, strlen(fields)));
    }
    fclose(fp);
    return 0;
}

static void rotate_log(int iteration)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size >= LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_ROTATE_PATH);

    if (iteration % 5 == 0)
        remove(LOG_ROTATE_PATH);
}

static void summarize_log(void)
{
    static int temps[MAX_SAMPLES];
    char line[128];
    char fields[48];
    FILE *fp;
    int n = 0, i;
    int it, idx, temp, hum, press;
    unsigned int crc;
    long long sum = 0, var_sum = 0;

    fp = fopen(LOG_PATH, "r");
    if (!fp)
        return;

    while (n < MAX_SAMPLES && fgets(line, sizeof(line), fp)) {
        if (sscanf(line, "%d,%d,%d,%d,%d,%x",
                   &it, &idx, &temp, &hum, &press, &crc) != 6)
            continue;
        snprintf(fields, sizeof(fields), "%d,%d,%d", temp, hum, press);
        if (crc32_buf(fields, strlen(fields)) != crc)
            continue;  /* skip corrupted lines */
        temps[n++] = temp;
        sum += temp;
    }
    fclose(fp);

    if (n == 0)
        return;

    summary.count = n;
    summary.mean_x10 = (int)(sum / n);
    for (i = 0; i < n; i++) {
        long long d = (long long)temps[i] - summary.mean_x10;
        var_sum += d * d;
    }
    summary.sd_x10 = isqrt_int(var_sum / n);
}

static void save_state(int iteration, uint32_t batch_crc)
{
    FILE *fp = fopen(STATE_PATH, "w");

    if (!fp)
        return;
    fprintf(fp, "iter=%d crc=%08x\n", iteration, (unsigned int)batch_crc);
    fclose(fp);
}

static void load_state(void)
{
    FILE *fp = fopen(STATE_PATH, "r");
    int it = 0;
    unsigned int crc = 0;

    if (!fp)
        return;
    if (fscanf(fp, "iter=%d crc=%x", &it, &crc) == 2) {
        last_iteration = it;
        last_batch_crc = crc;
    }
    fclose(fp);
}

/* ---------- networking (all operations bounded by timeouts) ---------- */

static void set_socket_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static int ipv4_sockaddr(const char *ip, int port, struct sockaddr_in *sin)
{
    memset(sin, 0, sizeof(*sin));
    sin->sin_family = AF_INET;
    sin->sin_port = htons((unsigned short)port);
    return inet_pton(AF_INET, ip, &sin->sin_addr) == 1 ? 0 : -1;
}

static int connect_with_timeout(const struct sockaddr *addr, socklen_t alen)
{
    int fd, flags, rc, err;
    socklen_t elen = sizeof(err);
    fd_set wfds;
    struct timeval tv;

    fd = socket(addr->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, addr, alen);
    if (rc < 0 && errno != EINPROGRESS)
        goto fail;

    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = CONNECT_TIMEOUT_SEC;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0)
            goto fail;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0)
            goto fail;
    }

    fcntl(fd, F_SETFL, flags);
    set_socket_timeouts(fd);
    return fd;

fail:
    close(fd);
    return -1;
}

static void send_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sin;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    set_socket_timeouts(fd);
    if (ipv4_sockaddr(ip, TELEMETRY_PORT, &sin) == 0)
        sendto(fd, payload, strlen(payload), 0,
               (struct sockaddr *)&sin, sizeof(sin));
    close(fd);
}

static void tcp_attempt(const char *ip, int port)
{
    struct sockaddr_in sin;
    int fd;

    if (ipv4_sockaddr(ip, port, &sin) < 0)
        return;
    fd = connect_with_timeout((struct sockaddr *)&sin, sizeof(sin));
    if (fd >= 0)
        close(fd);
}

static void http_get_on_fd(int fd, const char *host)
{
    char req[256];
    char resp[512];
    size_t total = 0;
    ssize_t n;
    int len;

    len = snprintf(req, sizeof(req),
                   "GET / HTTP/1.0\r\nHost: %s\r\n"
                   "User-Agent: edge-telemetry/1.0\r\nConnection: close\r\n\r\n",
                   host);
    if (len <= 0 || (size_t)len >= sizeof(req))
        return;
    if (send(fd, req, (size_t)len, 0) < 0)
        return;

    while (total < sizeof(resp) - 1 &&
           (n = recv(fd, resp + total, sizeof(resp) - 1 - total, 0)) > 0)
        total += (size_t)n;
    resp[total] = '\0';
}

static void internal_http_get(const char *ip)
{
    struct sockaddr_in sin;
    int fd;

    if (ipv4_sockaddr(ip, HTTP_PORT, &sin) < 0)
        return;
    fd = connect_with_timeout((struct sockaddr *)&sin, sizeof(sin));
    if (fd < 0)
        return;
    http_get_on_fd(fd, ip);
    close(fd);
}

static void external_contact(const char *host)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return;

    for (ai = res; ai && fd < 0; ai = ai->ai_next)
        fd = connect_with_timeout(ai->ai_addr, ai->ai_addrlen);

    freeaddrinfo(res);
    if (fd < 0)
        return;

    http_get_on_fd(fd, host);
    close(fd);
}

static void network_round(int iteration)
{
    char payload[160];
    size_t i;

    snprintf(payload, sizeof(payload),
             "dev=fb960776e8a1 it=%d n=%d mean=%d.%d sd=%d.%d crc=%08x",
             iteration, summary.count,
             summary.mean_x10 / 10, summary.mean_x10 % 10,
             summary.sd_x10 / 10, summary.sd_x10 % 10,
             (unsigned int)last_batch_crc);

    for (i = 0; i < N_INTERNAL; i++)
        send_telemetry(internal_hosts[i], payload);

    tcp_attempt(internal_hosts[0], TELEMETRY_PORT);
    tcp_attempt(internal_hosts[1], TELEMETRY_PORT);
    internal_http_get(internal_hosts[N_INTERNAL - 1]);

    external_contact(external_hosts[(size_t)iteration % N_EXTERNAL]);
}

/* ---------- main loop ---------- */

int main(void)
{
    struct reading batch[SAMPLES_PER_ITER];
    time_t start;
    int iteration, remaining, pause;
    uint32_t batch_crc;

    rng_state = strtoull("fb960776e8a1", NULL, 16) | 1ULL;
    signal(SIGPIPE, SIG_IGN);

    load_state();
    iteration = last_iteration;
    start = time(NULL);

    for (;;) {
        if (time(NULL) - start >= RUN_SECONDS)
            break;

        iteration++;

        sample_sensors(batch, SAMPLES_PER_ITER);
        batch_crc = crc32_buf(batch, sizeof(batch));
        last_batch_crc = batch_crc;

        append_samples(batch, SAMPLES_PER_ITER, iteration);
        rotate_log(iteration);
        summarize_log();
        save_state(iteration, batch_crc);
        network_round(iteration);

        remaining = RUN_SECONDS - (int)(time(NULL) - start);
        if (remaining <= 0)
            break;

        pause = rng_range(3, 7);
        if (pause > remaining)
            pause = remaining;
        sleep((unsigned int)pause);
    }

    return 0;
}
