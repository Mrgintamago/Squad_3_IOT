#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS      120
#define SEED             0xffab5433a964ULL
#define LOG_PATH         "/tmp/sensor_node.log"
#define LOG_OLD_PATH     "/tmp/sensor_node.log.1"
#define READINGS_PATH    "/tmp/sensor_readings.dat"
#define STATE_PATH       "/tmp/sensor_node.state"
#define ROTATE_BYTES     4096
#define NET_TIMEOUT_MS   2000
#define SAMPLE_COUNT     64
#define MAX_SLEEP_SEC   10

static const char *INTERNAL_HOSTS[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };

static uint64_t rng_state = SEED;

static uint32_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state & 0xffffffffu);
}

static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

/* ---------- sensor simulation and statistics ---------- */

static void generate_samples(int16_t *s, int n)
{
    int base = 200 + (int)(rng_next() % 100);   /* tenths of a degree */
    for (int i = 0; i < n; i++) {
        int noise = (int)(rng_next() % 21) - 10;
        s[i] = (int16_t)(base + noise + (i % 8));
    }
}

static void compute_stats(const int16_t *s, int n, double *mean, double *variance)
{
    double sum = 0.0, sq = 0.0;
    for (int i = 0; i < n; i++)
        sum += s[i];
    *mean = sum / n;

    for (int i = 0; i < n; i++) {
        double d = s[i] - *mean;
        sq += d * d;
    }
    *variance = sq / n;
}

/* ---------- file handling in /tmp ---------- */

static void append_log(const char *msg)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%ld %s\n", (long)time(NULL), msg);
    fclose(f);
}

static void rotate_log_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > ROTATE_BYTES)
        rename(LOG_PATH, LOG_OLD_PATH);
}

static uint32_t write_and_verify_readings(const int16_t *s, int n)
{
    unsigned char buf[SAMPLE_COUNT * 2];
    unsigned char back[SAMPLE_COUNT * 2];

    for (int i = 0; i < n; i++) {
        buf[2 * i]     = (unsigned char)(s[i] & 0xff);
        buf[2 * i + 1] = (unsigned char)((s[i] >> 8) & 0xff);
    }

    uint32_t crc = crc32_buf(buf, sizeof(buf));

    FILE *f = fopen(READINGS_PATH, "ab");
    if (!f)
        return crc;
    fwrite(buf, 1, sizeof(buf), f);
    fclose(f);

    /* read the record back and confirm it */
    f = fopen(READINGS_PATH, "rb");
    if (!f)
        return crc;
    if (fseek(f, -(long)sizeof(back), SEEK_END) == 0 &&
        fread(back, 1, sizeof(back), f) == sizeof(back)) {
        if (crc32_buf(back, sizeof(back)) != crc)
            append_log("readings verify mismatch");
    }
    fclose(f);
    return crc;
}

static long load_state(void)
{
    long iter = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (f) {
        if (fscanf(f, "iter=%ld", &iter) != 1)
            iter = 0;
        fclose(f);
    }
    return iter;
}

static void save_state(long iter, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iter=%ld crc=%08x\n", iter, (unsigned)crc);
    fclose(f);
}

static void periodic_cleanup(long iter)
{
    if (iter % 5 == 0) {
        unlink(LOG_OLD_PATH);
        unlink(READINGS_PATH);
    }
}

/* ---------- networking, all bounded by timeouts ---------- */

static void set_socket_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec  = NET_TIMEOUT_MS / 1000;
    tv.tv_usec = (NET_TIMEOUT_MS % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static int connect_timeout(const struct sockaddr *sa, socklen_t len, int timeout_ms)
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
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv;
        tv.tv_sec  = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }

        int err = 0;
        socklen_t el = sizeof(err);
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

static void udp_send(const char *ip, unsigned short port, const char *msg, size_t len)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, msg, len, 0, (struct sockaddr *)&sa, sizeof(sa));

    close(fd);
}

static void tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    int fd = connect_timeout((struct sockaddr *)&sa, sizeof(sa), NET_TIMEOUT_MS);
    if (fd < 0)
        return;

    set_socket_timeouts(fd);
    send(fd, "PING\n", 5, MSG_NOSIGNAL);
    close(fd);
}

static int http_get_sockaddr(const struct sockaddr *sa, socklen_t len, const char *host)
{
    int fd = connect_timeout(sa, len, NET_TIMEOUT_MS);
    if (fd < 0)
        return -1;

    set_socket_timeouts(fd);

    char req[256];
    int n = snprintf(req, sizeof(req),
                     "GET / HTTP/1.1\r\nHost: %s\r\n"
                     "User-Agent: sensor-node/1.0\r\nConnection: close\r\n\r\n",
                     host);
    if (n <= 0 || (size_t)n >= sizeof(req)) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)n, MSG_NOSIGNAL) < 0) {
        close(fd);
        return -1;
    }

    char buf[512];
    ssize_t r = recv(fd, buf, sizeof(buf) - 1, 0);
    close(fd);
    return r > 0 ? (int)r : -1;
}

static void http_get_internal(const char *ip)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(80);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    http_get_sockaddr((struct sockaddr *)&sa, sizeof(sa), ip);
}

static void resolve_and_get(const char *host)
{
    struct addrinfo hints, *res = NULL, *p;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    /* musl bounds the resolver with resolv.conf timeouts */
    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return;

    for (p = res; p != NULL; p = p->ai_next) {
        if (http_get_sockaddr(p->ai_addr, p->ai_addrlen, host) >= 0)
            break;
    }
    freeaddrinfo(res);
}

static void do_internal_traffic(void)
{
    const char *payload = "telemetry:v1";
    for (size_t i = 0; i < sizeof(INTERNAL_HOSTS) / sizeof(INTERNAL_HOSTS[0]); i++) {
        udp_send(INTERNAL_HOSTS[i], 9000, payload, strlen(payload));
        tcp_probe(INTERNAL_HOSTS[i], 8080);
    }
    http_get_internal("192.168.1.1");
}

static void do_external_traffic(void)
{
    for (size_t i = 0; i < sizeof(EXTERNAL_HOSTS) / sizeof(EXTERNAL_HOSTS[0]); i++)
        resolve_and_get(EXTERNAL_HOSTS[i]);
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    long iter = load_state();
    uint32_t last_crc = 0;
    int16_t samples[SAMPLE_COUNT];

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        iter++;

        generate_samples(samples, SAMPLE_COUNT);

        double mean, variance;
        compute_stats(samples, SAMPLE_COUNT, &mean, &variance);
        last_crc = write_and_verify_readings(samples, SAMPLE_COUNT);

        char msg[160];
        snprintf(msg, sizeof(msg), "iter=%ld mean=%.2f var=%.2f crc=%08x",
                 iter, mean / 10.0, variance / 100.0, (unsigned)last_crc);
        append_log(msg);
        rotate_log_if_needed();
        periodic_cleanup(iter);

        do_internal_traffic();
        do_external_traffic();

        save_state(iter, last_crc);

        double remaining = RUN_SECONDS - difftime(time(NULL), start);
        if (remaining <= 0)
            break;
        unsigned int wait = (unsigned int)remaining;
        if (wait > MAX_SLEEP_SEC)
            wait = MAX_SLEEP_SEC;
        if (wait == 0)
            break;
        sleep(wait);
    }

    save_state(iter, last_crc);
    return 0;
}
