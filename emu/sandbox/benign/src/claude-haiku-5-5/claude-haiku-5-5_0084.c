#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdarg.h>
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

#define RUN_SECONDS        120
#define ITER_SLEEP_S       3
#define CONNECT_TIMEOUT_S  2
#define IO_TIMEOUT_S       2
#define COAP_PORT          5683
#define CHILD_PORT         8080
#define HTTP_PORT          80
#define LOG_ROTATE_BYTES   4096
#define READINGS_MAX_BYTES 8192
#define READINGS_PER_ITER  16
#define RECV_BUF_BYTES     512
#define SEED_STR           "e2700ffc193a"

#define LOG_PATH       "/tmp/cgw_gateway.log"
#define LOG_OLD_PATH   "/tmp/cgw_gateway.log.1"
#define READINGS_PATH  "/tmp/cgw_readings.dat"
#define STATE_PATH     "/tmp/cgw_state.cfg"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL ((int)(sizeof(internal_hosts) / sizeof(internal_hosts[0])))
#define N_EXTERNAL ((int)(sizeof(external_hosts) / sizeof(external_hosts[0])))

static uint32_t rng_state = 1;

static uint32_t hash_seed(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    return h ? h : 1u;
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

static uint32_t crc32_update(uint32_t crc, const unsigned char *p, size_t n)
{
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    return crc;
}

static void log_msg(const char *fmt, ...)
{
    char msg[256];
    char stamp[32];
    time_t now = time(NULL);
    struct tm tmv;
    va_list ap;
    FILE *fp;

    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    gmtime_r(&now, &tmv);
    strftime(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%SZ", &tmv);

    fp = fopen(LOG_PATH, "a");
    if (fp) {
        fprintf(fp, "%s %s\n", stamp, msg);
        fclose(fp);
    }
}

static void rotate_files_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_OLD_PATH);
        rename(LOG_PATH, LOG_OLD_PATH);
    }
    if (stat(READINGS_PATH, &st) == 0 && st.st_size > READINGS_MAX_BYTES) {
        remove(READINGS_PATH);
    }
}

static int connect_with_timeout(const struct sockaddr *sa, socklen_t salen, int socktype)
{
    int fd, flags, rc, err;
    socklen_t elen = sizeof(err);
    fd_set wfds;
    struct timeval tv;

    fd = socket(sa->sa_family, socktype, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, salen);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = CONNECT_TIMEOUT_S;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    tv.tv_sec = IO_TIMEOUT_S;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    return fd;
}

static void make_inet_addr(struct sockaddr_in *sin, const char *ip, int port)
{
    memset(sin, 0, sizeof(*sin));
    sin->sin_family = AF_INET;
    sin->sin_port = htons((uint16_t)port);
    inet_pton(AF_INET, ip, &sin->sin_addr);
}

static void send_coap_telemetry(const char *ip, uint16_t msg_id, unsigned int seq)
{
    struct sockaddr_in sin;
    unsigned char pkt[96];
    char payload[48];
    int fd, plen;
    struct timeval tv;

    make_inet_addr(&sin, ip, COAP_PORT);
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    tv.tv_sec = IO_TIMEOUT_S;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    pkt[0] = 0x40;                 /* ver 1, CON, no token */
    pkt[1] = 0x01;                 /* code 0.01 GET */
    pkt[2] = (unsigned char)(msg_id >> 8);
    pkt[3] = (unsigned char)(msg_id & 0xFF);
    pkt[4] = 0xFF;                 /* payload marker */

    plen = snprintf(payload, sizeof(payload), "gw=cgw;seq=%u;state=ok", seq);
    memcpy(pkt + 5, payload, (size_t)plen);

    if (sendto(fd, pkt, (size_t)(5 + plen), 0,
               (struct sockaddr *)&sin, sizeof(sin)) > 0) {
        unsigned char ack[32];
        recvfrom(fd, ack, sizeof(ack), 0, NULL, NULL);   /* quiet if no reply */
    }
    close(fd);
}

static int poll_child_device(const char *ip)
{
    struct sockaddr_in sin;
    char reply[64];
    int fd, n;

    make_inet_addr(&sin, ip, CHILD_PORT);
    fd = connect_with_timeout((struct sockaddr *)&sin, sizeof(sin), SOCK_STREAM);
    if (fd < 0)
        return -1;

    if (send(fd, "STATUS\n", 7, 0) < 0) {
        close(fd);
        return -1;
    }
    n = (int)recv(fd, reply, sizeof(reply) - 1, 0);
    close(fd);
    return n > 0 ? 0 : -1;
}

static int http_get_addr(const char *host, const struct sockaddr *sa, socklen_t salen)
{
    char req[256];
    char buf[RECV_BUF_BYTES];
    int fd, n, status = -1;

    fd = connect_with_timeout(sa, salen, SOCK_STREAM);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof(req),
                 "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: cgw-gateway/1.0\r\n"
                 "Connection: close\r\n\r\n", host);
    if (send(fd, req, (size_t)n, 0) >= 0) {
        n = (int)recv(fd, buf, sizeof(buf) - 1, 0);
        if (n > 0) {
            buf[n] = '\0';
            sscanf(buf, "HTTP/%*d.%*d %d", &status);
        }
    }
    close(fd);
    return status;
}

static int http_get_internal(const char *ip)
{
    struct sockaddr_in sin;

    make_inet_addr(&sin, ip, HTTP_PORT);
    return http_get_addr(ip, (struct sockaddr *)&sin, sizeof(sin));
}

static int resolve_and_get(const char *host)
{
    struct addrinfo hints, *res = NULL;
    int rc, status = -1;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    /* resolver applies its own timeouts from resolv.conf */
    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL) {
        log_msg("dns unresolved host=%s", host);
        return -1;
    }
    status = http_get_addr(host, res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);
    return status;
}

static void append_readings(void)
{
    FILE *fp = fopen(READINGS_PATH, "a");
    int i;

    if (!fp)
        return;
    for (i = 0; i < READINGS_PER_ITER; i++) {
        uint32_t r = rng_next();
        double value = 18.0 + (double)(r % 1500) / 100.0;
        fprintf(fp, "%ld,%d,%.2f\n", (long)time(NULL), i % 4, value);
    }
    fclose(fp);
}

static void summarize_readings(void)
{
    FILE *fp = fopen(READINGS_PATH, "r");
    char line[128];
    double sum = 0.0, sumsq = 0.0, mn = 0.0, mx = 0.0;
    long count = 0;
    uint32_t crc = 0xFFFFFFFFu;

    if (!fp)
        return;

    while (fgets(line, sizeof(line), fp)) {
        long ts;
        int sensor;
        double v;

        if (sscanf(line, "%ld,%d,%lf", &ts, &sensor, &v) != 3)
            continue;
        if (count == 0 || v < mn)
            mn = v;
        if (count == 0 || v > mx)
            mx = v;
        sum += v;
        sumsq += v * v;
        count++;
        crc = crc32_update(crc, (const unsigned char *)line, strlen(line));
    }
    fclose(fp);

    if (count > 0) {
        double mean = sum / (double)count;
        double var = sumsq / (double)count - mean * mean;
        if (var < 0.0)
            var = 0.0;
        log_msg("readings n=%ld mean=%.2f sd=%.2f min=%.2f max=%.2f crc=%08lx",
                count, mean, var, mn, mx, (unsigned long)(crc ^ 0xFFFFFFFFu));
    }
}

static long load_state_iter(void)
{
    FILE *fp = fopen(STATE_PATH, "r");
    long it = 0;

    if (fp) {
        if (fscanf(fp, "iter=%ld", &it) != 1)
            it = 0;
        fclose(fp);
    }
    return it;
}

static void save_state(long iter, uint32_t crc)
{
    FILE *fp = fopen(STATE_PATH, "w");

    if (!fp)
        return;
    fprintf(fp, "iter=%ld\ncrc=%08lx\nseed=%s\n",
            iter, (unsigned long)crc, SEED_STR);
    fclose(fp);
}

int main(void)
{
    time_t start = time(NULL);
    long iter, elapsed;
    uint16_t msg_id = 0x1000;
    unsigned int seq = 0;
    int i, status;

    rng_state = hash_seed(SEED_STR);
    iter = load_state_iter();

    for (;;) {
        time_t now = time(NULL);
        unsigned int remaining;

        elapsed = (long)(now - start);
        if (elapsed >= RUN_SECONDS)
            break;

        iter++;
        rotate_files_if_needed();
        log_msg("iteration %ld start", iter);

        /* Internal endpoints: telemetry, child status poll, HTTP probe */
        for (i = 0; i < N_INTERNAL; i++) {
            send_coap_telemetry(internal_hosts[i], msg_id++, seq++);
            if (poll_child_device(internal_hosts[i]) != 0)
                log_msg("child poll no-reply ip=%s", internal_hosts[i]);
            status = http_get_internal(internal_hosts[i]);
            log_msg("internal probe ip=%s http_status=%d", internal_hosts[i], status);
        }

        /* External endpoints: DNS lookup then HTTP GET on port 80 */
        for (i = 0; i < N_EXTERNAL; i++) {
            status = resolve_and_get(external_hosts[i]);
            log_msg("external probe host=%s http_status=%d", external_hosts[i], status);
        }

        append_readings();
        summarize_readings();
        save_state(iter, crc32_update(0xFFFFFFFFu, (const unsigned char *)&iter,
                                      sizeof(iter)) ^ 0xFFFFFFFFu);
        log_msg("iteration %ld done", iter);

        elapsed = (long)(time(NULL) - start);
        if (elapsed >= RUN_SECONDS)
            break;
        remaining = (unsigned int)(RUN_SECONDS - elapsed);
        sleep(remaining < ITER_SLEEP_S ? remaining : ITER_SLEEP_S);
    }

    log_msg("gateway run complete");
    return 0;
}
