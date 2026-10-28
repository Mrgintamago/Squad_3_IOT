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

#define SEED_HEX            "7613c3771cc8"
#define RUN_SECONDS         120
#define ITER_SLEEP_S        4
#define CONNECT_TIMEOUT_S   2
#define IO_TIMEOUT_S        3
#define COAP_PORT           5683
#define HTTP_PORT           80
#define SAMPLES             64
#define LOG_PATH            "/tmp/gw_readings.log"
#define LOG_ROTATED         "/tmp/gw_readings.log.1"
#define STATE_PATH          "/tmp/gw_state.dat"
#define LOG_MAX_BYTES       4096L
#define ROTATE_EVERY        5

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

static uint32_t rng_state = 1;

static uint32_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}

static void rng_seed_from_hex(const char *hex)
{
    uint64_t s = strtoull(hex, NULL, 16);
    rng_state = (uint32_t)(s ^ (s >> 32)) | 1u;
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = (c & 1u) ? (c >> 1) ^ 0xEDB88320u : (c >> 1);
    }
    return ~c;
}

/* Non-blocking connect bounded by CONNECT_TIMEOUT_S. Returns fd or -1. */
static int connect_bounded(const struct sockaddr *sa, socklen_t len)
{
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int ok = 0;
    if (connect(fd, sa, len) == 0) {
        ok = 1;
    } else if (errno == EINPROGRESS) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { CONNECT_TIMEOUT_S, 0 };
        if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0) {
            int err = 0;
            socklen_t el = sizeof err;
            if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && err == 0)
                ok = 1;
        }
    }

    if (!ok) {
        close(fd);
        return -1;
    }

    fcntl(fd, F_SETFL, flags);   /* back to blocking mode for simple I/O */
    struct timeval io = { IO_TIMEOUT_S, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
    return fd;
}

static int tcp_probe(const struct sockaddr *sa, socklen_t len)
{
    int fd = connect_bounded(sa, len);
    if (fd < 0)
        return 0;
    close(fd);
    return 1;
}

static long http_get(const struct sockaddr *sa, socklen_t len, const char *host)
{
    int fd = connect_bounded(sa, len);
    if (fd < 0)
        return -1;

    char req[256];
    int rl = snprintf(req, sizeof req,
                      "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: gateway-poll/1.0\r\n"
                      "Connection: close\r\n\r\n", host);
    long total = -1;
    if (rl > 0 && send(fd, req, (size_t)rl, 0) == (ssize_t)rl) {
        char buf[512];
        ssize_t n;
        total = 0;
        while (total < 4096 && (n = recv(fd, buf, sizeof buf, 0)) > 0)
            total += n;
    }
    close(fd);
    return total;
}

static int make_v4(const char *ip, uint16_t port, struct sockaddr_in *out)
{
    memset(out, 0, sizeof *out);
    out->sin_family = AF_INET;
    out->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &out->sin_addr) == 1;
}

static void udp_send(const char *ip, const unsigned char *pkt, size_t n)
{
    struct sockaddr_in dst;
    if (!make_v4(ip, COAP_PORT, &dst))
        return;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    sendto(fd, pkt, n, 0, (struct sockaddr *)&dst, sizeof dst);
    close(fd);
}

static long http_get_domain(const char *host)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    /* The resolver applies its own timeout and retry limits; failures are skipped. */
    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return -1;

    long r = http_get(res->ai_addr, res->ai_addrlen, host);
    freeaddrinfo(res);
    return r;
}

static void sample_stats(double *temps, double *hums,
                         double *mean_t, double *var_t, double *mean_h)
{
    double st = 0.0, sh = 0.0;
    for (int i = 0; i < SAMPLES; i++) {
        temps[i] = 20.0 + (rng_next() % 1000u) / 100.0;
        hums[i]  = 40.0 + (rng_next() % 600u) / 10.0;
        st += temps[i];
        sh += hums[i];
    }
    *mean_t = st / SAMPLES;
    *mean_h = sh / SAMPLES;

    double sv = 0.0;
    for (int i = 0; i < SAMPLES; i++) {
        double d = temps[i] - *mean_t;
        sv += d * d;
    }
    *var_t = sv / SAMPLES;
}

static void append_log(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

static void rotate_log_if_large(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_MAX_BYTES)
        rename(LOG_PATH, LOG_ROTATED);
}

static int state_roundtrip(int iter, unsigned long seq, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return 0;
    fprintf(f, "%d %lu %08lx\n", iter, seq, (unsigned long)crc);
    fclose(f);

    f = fopen(STATE_PATH, "r");
    if (!f)
        return 0;
    int it = -1;
    unsigned long sq = 0, cr = 0;
    int ok = fscanf(f, "%d %lu %lx", &it, &sq, &cr) == 3;
    fclose(f);
    return ok && it == iter && sq == seq && cr == (unsigned long)crc;
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    rng_seed_from_hex(SEED_HEX);

    time_t start = time(NULL);
    unsigned long seq = 0;
    int iter;

    for (iter = 0; difftime(time(NULL), start) < RUN_SECONDS; iter++) {
        double temps[SAMPLES], hums[SAMPLES];
        double mean_t, var_t, mean_h;
        sample_stats(temps, hums, &mean_t, &var_t, &mean_h);

        char line[192];
        snprintf(line, sizeof line,
                 "iter=%d seq=%lu mean_t=%.2f var_t=%.4f mean_h=%.2f\n",
                 iter, seq, mean_t, var_t, mean_h);
        append_log(line);

        /* CoAP-like POST: ver=1, confirmable, token length 0, message id */
        unsigned char pkt[160];
        pkt[0] = 0x40;
        pkt[1] = 0x02;
        pkt[2] = (unsigned char)((seq >> 8) & 0xFF);
        pkt[3] = (unsigned char)(seq & 0xFF);
        int pl = snprintf((char *)pkt + 4, sizeof pkt - 4,
                          "gw=poll seq=%lu t=%.2f h=%.1f", seq, mean_t, mean_h);
        size_t pkt_len = 4 + (size_t)(pl > 0 ? pl : 0);
        uint32_t crc = crc32_buf(pkt, pkt_len);

        /* Internal gateway polling */
        for (size_t i = 0; i < N_INTERNAL; i++) {
            udp_send(internal_hosts[i], pkt, pkt_len);

            struct sockaddr_in dst;
            if (make_v4(internal_hosts[i], HTTP_PORT, &dst)) {
                tcp_probe((struct sockaddr *)&dst, sizeof dst);
                http_get((struct sockaddr *)&dst, sizeof dst, internal_hosts[i]);
            }
        }

        /* External lookups: DNS, then HTTP GET on port 80 */
        for (size_t i = 0; i < N_EXTERNAL; i++)
            http_get_domain(external_hosts[i]);

        /* Local file housekeeping under /tmp only */
        rotate_log_if_large();
        if (iter % ROTATE_EVERY == ROTATE_EVERY - 1)
            remove(LOG_ROTATED);
        (void)state_roundtrip(iter, seq, crc);

        seq++;
        sleep(ITER_SLEEP_S);
    }

    return 0;
}
