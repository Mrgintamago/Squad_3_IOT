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
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS      120
#define SEED_VARIATION   0x007ce243e31dULL
#define CONTROLLER_IP    "172.50.0.1"
#define CONTROLLER_PORT  5683
#define NET_TIMEOUT_MS   1500
#define LOG_PATH         "/tmp/iot_readings.log"
#define LOG_OLD_PATH     "/tmp/iot_readings.log.old"
#define STATE_PATH       "/tmp/iot_hb_state.txt"
#define LOG_ROTATE_BYTES 8192
#define MAX_MISSED_LOG   3

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static uint32_t crc_table[256];
static uint64_t rng_state;

/* ---------- CPU helpers ---------- */

static void crc_init(void)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = (c & 1) ? (0xEDB88320U ^ (c >> 1)) : (c >> 1);
        crc_table[i] = c;
    }
}

static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t c = 0xFFFFFFFFU;
    for (size_t i = 0; i < len; i++)
        c = crc_table[(c ^ buf[i]) & 0xFFU] ^ (c >> 8);
    return c ^ 0xFFFFFFFFU;
}

static uint64_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

typedef struct {
    unsigned long n;
    double mean;
    double m2;
} running_stats_t;

/* Welford's online mean/variance */
static void stats_add(running_stats_t *s, double x)
{
    s->n++;
    double d = x - s->mean;
    s->mean += d / (double)s->n;
    s->m2 += d * (x - s->mean);
}

static double stats_variance(const running_stats_t *s)
{
    return (s->n > 1) ? s->m2 / (double)(s->n - 1) : 0.0;
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

/* ---------- Disk helpers (/tmp only) ---------- */

static void log_append(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%s\n", line);
    fclose(f);
}

static void log_rotate_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_OLD_PATH);
}

static void log_cleanup_old(unsigned seq)
{
    if (seq % 10 == 0)
        remove(LOG_OLD_PATH);
}

static void state_save(unsigned seq, unsigned missed)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "seq=%u\nmissed=%u\n", seq, missed);
    fclose(f);
}

static void state_load(unsigned *seq, unsigned *missed)
{
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return;
    unsigned s = 0, m = 0;
    if (fscanf(f, "seq=%u\nmissed=%u", &s, &m) == 2) {
        *seq = s;
        *missed = m;
    }
    fclose(f);
}

/* ---------- Network helpers ---------- */

static int fill_addr(struct sockaddr_in *sa, const char *ip, int port)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons((uint16_t)port);
    return (inet_pton(AF_INET, ip, &sa->sin_addr) == 1) ? 0 : -1;
}

static void set_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = NET_TIMEOUT_MS / 1000;
    tv.tv_usec = (NET_TIMEOUT_MS % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Non-blocking connect bounded by a select() timeout. Returns 0 on success. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv;
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1) {
            int err = 0;
            socklen_t el = sizeof err;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = (err == 0) ? 0 : -1;
        } else {
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

static int tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    if (fill_addr(&sa, ip, port) != 0)
        return -1;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_timeouts(fd);

    int rc = connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_MS);
    close(fd);
    return rc;
}

/* Sends a heartbeat datagram and waits briefly for a reply. Returns 1 if answered. */
static int udp_heartbeat(const char *ip, int port, const char *msg, int len)
{
    struct sockaddr_in sa;
    if (fill_addr(&sa, ip, port) != 0)
        return 0;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return 0;
    set_timeouts(fd);

    if (sendto(fd, msg, (size_t)len, 0, (struct sockaddr *)&sa, sizeof sa) < 0) {
        close(fd);
        return 0;
    }

    char reply[64];
    ssize_t r = recvfrom(fd, reply, sizeof reply, 0, NULL, NULL);
    close(fd);
    return r > 0;
}

/* Resolves host (name or IPv4 literal), connects to port 80 and issues a GET.
 * Writes the HTTP status line into status. Returns 0 if a response was received. */
static int http_get(const char *host, char *status, size_t status_len)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *p;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return -1;

    int fd = -1;
    int connected = 0;
    for (p = res; p != NULL; p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0)
            continue;
        set_timeouts(fd);
        if (connect_timeout(fd, p->ai_addr, p->ai_addrlen, NET_TIMEOUT_MS) == 0) {
            connected = 1;
            break;
        }
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);

    if (!connected)
        return -1;

    char req[256];
    int n = snprintf(req, sizeof req,
                     "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-hb/1.0\r\nConnection: close\r\n\r\n",
                     host);
    if (n < 0 || (size_t)n >= sizeof req) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)n, 0) < 0) {
        close(fd);
        return -1;
    }

    char buf[512];
    ssize_t r = recv(fd, buf, sizeof buf - 1, 0);
    close(fd);

    if (r <= 0)
        return -1;

    buf[r] = '\0';
    snprintf(status, status_len, "%.*s", (int)strcspn(buf, "\r\n"), buf);
    return 0;
}

/* ---------- Main loop ---------- */

int main(void)
{
    crc_init();
    rng_state = SEED_VARIATION ? SEED_VARIATION : 1ULL;

    unsigned seq = 0;
    unsigned missed = 0;
    state_load(&seq, &missed);

    running_stats_t temp_stats;
    memset(&temp_stats, 0, sizeof temp_stats);

    time_t start = time(NULL);
    unsigned iter = 0;

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        iter++;
        seq++;

        /* 1. Synthetic sensor reading, parsed back and folded into statistics */
        double temp = 18.0 + (double)(rng_next() % 1500) / 100.0;
        double hum = 30.0 + (double)(rng_next() % 4000) / 100.0;

        char reading[96];
        snprintf(reading, sizeof reading, "temp=%.2f;hum=%.2f", temp, hum);

        double parsed_temp = 0.0;
        double parsed_hum = 0.0;
        if (sscanf(reading, "temp=%lf;hum=%lf", &parsed_temp, &parsed_hum) == 2)
            stats_add(&temp_stats, parsed_temp);

        char line[160];
        snprintf(line, sizeof line, "%ld seq=%u %s", (long)time(NULL), seq, reading);

        log_rotate_if_needed();
        log_append(line);
        log_cleanup_old(seq);

        /* 2. Heartbeat to controller, track missed replies */
        char hb[128];
        int hb_len = snprintf(hb, sizeof hb, "HB seq=%u crc=%08lx", seq,
                              (unsigned long)crc32_buf((const unsigned char *)line, strlen(line)));
        if (hb_len > 0 && udp_heartbeat(CONTROLLER_IP, CONTROLLER_PORT, hb, hb_len))
            missed = 0;
        else
            missed++;

        if (missed >= MAX_MISSED_LOG)
            log_append("warning: controller unresponsive");

        /* 3. Internal probes: TCP attempt and HTTP GET, rotating targets */
        const char *ih = internal_hosts[iter % 3];
        tcp_probe(ih, 80);

        char int_status[128] = "no-response";
        http_get(ih, int_status, sizeof int_status);

        /* 4. External lookup + GET every third iteration */
        if (iter % 3 == 0) {
            const char *eh = external_hosts[(iter / 3) % 3];
            char ext_status[128] = "no-network";
            http_get(eh, ext_status, sizeof ext_status);

            char ext_line[256];
            snprintf(ext_line, sizeof ext_line, "external host=%s status=%s", eh, ext_status);
            log_append(ext_line);
        }

        /* 5. Periodic summary and state file update */
        if (iter % 10 == 0) {
            char sum[160];
            snprintf(sum, sizeof sum, "summary n=%lu mean_temp=%.2f var_temp=%.4f",
                     temp_stats.n, temp_stats.mean, stats_variance(&temp_stats));
            log_append(sum);
        }

        char int_line[192];
        snprintf(int_line, sizeof int_line, "internal host=%s status=%s", ih, int_status);
        log_append(int_line);

        state_save(seq, missed);

        /* 6. Pause between iterations */
        sleep_ms(1000 + (long)(rng_next() % 1000));
    }

    return 0;
}
