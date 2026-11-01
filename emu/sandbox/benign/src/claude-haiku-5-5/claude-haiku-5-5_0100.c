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
#include <sys/time.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS         120
#define ITER_SLEEP_SECONDS  10
#define NET_TIMEOUT_SEC     2
#define TELEMETRY_PORT      9999
#define INTERNAL_TCP_PORT   8080
#define HTTP_PORT           80
#define LOG_PATH            "/tmp/iot_readings.log"
#define LOG_ROTATED         "/tmp/iot_readings.log.1"
#define STATE_PATH          "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES    (64 * 1024)
#define SEED_VALUE          0x13ece5ccf828ULL

static const char *internal_hosts[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    unsigned long n;
    double mean;
    double m2;
} stats_t;

static uint32_t rng_state;

static void rng_init(void)
{
    uint64_t s = SEED_VALUE;
    rng_state = (uint32_t)(s ^ (s >> 32));
    if (rng_state == 0)
        rng_state = 1;
}

static uint32_t rng_next(void)
{
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static double rng_uniform(void)
{
    return rng_next() / 4294967296.0;
}

static void stats_add(stats_t *s, double x)
{
    double d;
    s->n++;
    d = x - s->mean;
    s->mean += d / (double)s->n;
    s->m2 += d * (x - s->mean);
}

static double stats_variance(const stats_t *s)
{
    return s->n > 1 ? s->m2 / (double)(s->n - 1) : 0.0;
}

static uint16_t fletcher16(const uint8_t *d, size_t n)
{
    uint32_t s1 = 0, s2 = 0;
    size_t i;
    for (i = 0; i < n; i++) {
        s1 = (s1 + d[i]) % 255;
        s2 = (s2 + s1) % 255;
    }
    return (uint16_t)((s2 << 8) | s1);
}

static void sensor_read(double *temp, double *hum)
{
    static double t = 22.5;
    static double h = 45.0;

    t += (rng_uniform() - 0.5) * 0.6;
    h += (rng_uniform() - 0.5) * 1.2;

    if (t < 5.0)  t = 5.0;
    if (t > 40.0) t = 40.0;
    if (h < 20.0) h = 20.0;
    if (h > 90.0) h = 90.0;

    *temp = t;
    *hum = h;
}

static unsigned long load_state(void)
{
    unsigned long seq = 0;
    FILE *fp = fopen(STATE_PATH, "r");
    if (fp) {
        if (fscanf(fp, "seq=%lu", &seq) != 1)
            seq = 0;
        fclose(fp);
    }
    return seq;
}

static void save_state(unsigned long seq, const stats_t *t, const stats_t *h, unsigned iter)
{
    FILE *fp = fopen(STATE_PATH, "w");
    if (!fp)
        return;
    fprintf(fp, "seq=%lu temp_mean=%.4f hum_mean=%.4f iter=%u\n",
            seq, t->mean, h->mean, iter);
    fclose(fp);
}

static void rotate_log_if_needed(void)
{
    struct stat sb;
    if (stat(LOG_PATH, &sb) == 0 && sb.st_size >= LOG_ROTATE_BYTES) {
        remove(LOG_ROTATED);
        rename(LOG_PATH, LOG_ROTATED);
    }
}

static int append_reading(unsigned long seq, time_t ts, double temp, double hum)
{
    char body[160];
    FILE *fp;
    int blen;

    blen = snprintf(body, sizeof body, "seq=%lu ts=%ld temp=%.2f hum=%.2f",
                    seq, (long)ts, temp, hum);
    if (blen < 0 || (size_t)blen >= sizeof body)
        return -1;

    fp = fopen(LOG_PATH, "a");
    if (!fp)
        return -1;
    fprintf(fp, "%s crc=%04x\n", body, fletcher16((const uint8_t *)body, (size_t)blen));
    fclose(fp);
    return 0;
}

/* Read back the log, verify each line's checksum, and parse the readings. */
static size_t verify_log(stats_t *temp_stats)
{
    FILE *fp;
    char *buf, *p;
    size_t n, ok = 0;

    fp = fopen(LOG_PATH, "r");
    if (!fp)
        return 0;

    buf = malloc(LOG_ROTATE_BYTES + 1);
    if (!buf) {
        fclose(fp);
        return 0;
    }

    n = fread(buf, 1, LOG_ROTATE_BYTES, fp);
    buf[n] = '\0';
    fclose(fp);

    p = buf;
    while (p && *p) {
        char *nl = strchr(p, '\n');
        char *crc;

        if (nl)
            *nl = '\0';

        crc = strstr(p, " crc=");
        if (crc) {
            size_t blen = (size_t)(crc - p);
            uint16_t stored = (uint16_t)strtoul(crc + 5, NULL, 16);

            if (fletcher16((const uint8_t *)p, blen) == stored) {
                unsigned long seq;
                long ts;
                double t, h;
                if (sscanf(p, "seq=%lu ts=%ld temp=%lf hum=%lf", &seq, &ts, &t, &h) == 4) {
                    stats_add(temp_stats, t);
                    ok++;
                }
            }
        }

        p = nl ? nl + 1 : NULL;
    }

    free(buf);
    return ok;
}

static void remove_rotated_log(void)
{
    remove(LOG_ROTATED);
}

static void set_io_timeout(int fd)
{
    struct timeval tv;
    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Non-blocking connect bounded by a select() timeout; restores blocking mode. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags, rc, err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, len);
    if (rc < 0) {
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

        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0) {
            fcntl(fd, F_SETFL, flags);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return 0;
}

static int send_all(int fd, const char *buf, size_t len)
{
    size_t off = 0;
    while (off < len) {
        ssize_t w = send(fd, buf + off, len - off, 0);
        if (w <= 0)
            return -1;
        off += (size_t)w;
    }
    return 0;
}

static long read_some(int fd, long limit)
{
    char buf[512];
    long total = 0;
    while (total < limit) {
        ssize_t r = recv(fd, buf, sizeof buf, 0);
        if (r <= 0)
            break;
        total += (long)r;
    }
    return total;
}

static void udp_telemetry(const char *ip, const char *msg, size_t len)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, msg, len, 0, (struct sockaddr *)&sa, sizeof sa);

    close(fd);
}

static void tcp_probe_internal(const char *ip)
{
    struct sockaddr_in sa;
    char req[128];
    int n, fd;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(INTERNAL_TCP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        set_io_timeout(fd);
        if (connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_SEC) == 0) {
            n = snprintf(req, sizeof req,
                         "GET /status HTTP/1.0\r\nHost: %s\r\n\r\n", ip);
            if (n > 0 && (size_t)n < sizeof req) {
                if (send_all(fd, req, (size_t)n) == 0)
                    read_some(fd, 512);
            }
        }
    }

    close(fd);
}

/* Resolves the host, performs an HTTP GET on port 80, returns bytes read or -1. */
static long http_get_external(const char *host)
{
    struct addrinfo hints, *res = NULL, *ai;
    char port[8];
    char req[256];
    long total = -1;
    int n;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    snprintf(port, sizeof port, "%d", HTTP_PORT);
    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;

        set_io_timeout(fd);
        if (connect_timeout(fd, ai->ai_addr, ai->ai_addrlen, NET_TIMEOUT_SEC) == 0) {
            n = snprintf(req, sizeof req,
                         "GET / HTTP/1.1\r\nHost: %s\r\n"
                         "User-Agent: iot-telemetry/1.0\r\n"
                         "Connection: close\r\n\r\n", host);
            if (n > 0 && (size_t)n < sizeof req) {
                if (send_all(fd, req, (size_t)n) == 0)
                    total = read_some(fd, 4096);
            }
        }

        close(fd);
        if (total >= 0)
            break;
    }

    freeaddrinfo(res);
    return total;
}

/* Some CPU work: checksums over generated data and a small prime count. */
static unsigned cpu_work(void)
{
    unsigned char buf[4096];
    unsigned sum = 0, primes = 0, n, d;
    size_t i;
    int r;

    for (i = 0; i < sizeof buf; i++)
        buf[i] = (unsigned char)(rng_next() & 0xff);

    for (r = 0; r < 16; r++)
        sum ^= fletcher16(buf, sizeof buf);

    for (n = 2; n < 20000; n++) {
        int is_prime = 1;
        for (d = 2; d * d <= n; d++) {
            if (n % d == 0) {
                is_prime = 0;
                break;
            }
        }
        primes += (unsigned)is_prime;
    }

    return sum ^ primes;
}

int main(void)
{
    time_t start = time(NULL);
    stats_t temp_stats = {0, 0.0, 0.0};
    stats_t hum_stats = {0, 0.0, 0.0};
    unsigned long seq;
    unsigned iter = 0;
    size_t i;

    rng_init();
    seq = load_state();

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        double temp, hum, left;
        time_t now;
        unsigned sleep_s;
        char msg[160];
        int mlen;

        iter++;

        /* Simulated sensors */
        sensor_read(&temp, &hum);
        stats_add(&temp_stats, temp);
        stats_add(&hum_stats, hum);

        /* Local log append and rotation */
        seq++;
        now = time(NULL);
        rotate_log_if_needed();
        append_reading(seq, now, temp, hum);

        /* Read back and verify the log */
        verify_log(&temp_stats);

        /* Telemetry to internal addresses */
        mlen = snprintf(msg, sizeof msg,
                        "dev=sensor-node seq=%lu temp=%.2f hum=%.2f\n",
                        seq, temp, hum);
        if (mlen > 0 && (size_t)mlen < sizeof msg) {
            for (i = 0; i < N_INTERNAL; i++)
                udp_telemetry(internal_hosts[i], msg, (size_t)mlen);
        }

        /* TCP connection attempts and simple status request to internal hosts */
        for (i = 0; i < N_INTERNAL; i++)
            tcp_probe_internal(internal_hosts[i]);

        /* External DNS lookup and HTTP GET, every third iteration */
        if (iter % 3 == 1) {
            for (i = 0; i < N_EXTERNAL; i++)
                http_get_external(external_hosts[i]);
        }

        /* Occasional cleanup of the rotated log */
        if (iter % 4 == 0)
            remove_rotated_log();

        save_state(seq, &temp_stats, &hum_stats, iter);

        (void)cpu_work();

        /* Sleep between iterations, never past the run budget */
        left = RUN_SECONDS - difftime(time(NULL), start);
        if (left > 0) {
            sleep_s = (unsigned)left;
            if (sleep_s < 1)
                sleep_s = 1;
            if (sleep_s > ITER_SLEEP_SECONDS)
                sleep_s = ITER_SLEEP_SECONDS;
            sleep(sleep_s);
        }
    }

    save_state(seq, &temp_stats, &hum_stats, iter);
    return 0;
}
