#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdarg.h>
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

#define RUN_SECONDS      120
#define LOOP_INTERVAL    4
#define NET_TIMEOUT_SEC  2
#define WINDOW           32
#define MAX_LOG_BYTES    8192
#define SEED             0x8324255ee012ULL
#define UDP_PORT         "9001"
#define TCP_PROBE_PORT   "1883"

#define DATA_DIR         "/tmp/iot_telemetry"
#define LOG_FILE         DATA_DIR "/device.log"
#define READINGS_FILE    DATA_DIR "/readings.csv"
#define STATE_FILE       DATA_DIR "/state.txt"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

struct stats {
    double mean;
    double var;
    double min;
    double max;
};

static uint64_t rng_state = SEED;
static double window_temp[WINDOW];
static double window_hum[WINDOW];
static unsigned window_fill = 0;
static unsigned window_pos = 0;
static uint32_t last_crc = 0;

static uint64_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 11) / 9007199254740992.0;
}

static void log_msg(const char *fmt, ...)
{
    char ts[32];
    time_t now = time(NULL);
    struct tm tm_now;
    FILE *fp;
    va_list ap;

    gmtime_r(&now, &tm_now);
    strftime(ts, sizeof(ts), "%Y-%m-%dT%H:%M:%SZ", &tm_now);

    fp = fopen(LOG_FILE, "a");
    if (!fp)
        return;
    fprintf(fp, "[%s] ", ts);
    va_start(ap, fmt);
    vfprintf(fp, fmt, ap);
    va_end(ap);
    fputc('\n', fp);
    fclose(fp);
}

static uint32_t crc32_buf(const void *data, size_t len)
{
    const unsigned char *p = data;
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
    }
    return ~crc;
}

static unsigned load_state(void)
{
    FILE *fp = fopen(STATE_FILE, "r");
    unsigned value = 0;

    if (!fp)
        return 0;
    if (fscanf(fp, "%u", &value) != 1)
        value = 0;
    fclose(fp);
    return value;
}

static void save_state(unsigned iter)
{
    FILE *fp = fopen(STATE_FILE, "w");

    if (!fp)
        return;
    fprintf(fp, "%u\n", iter);
    fclose(fp);
}

static struct stats compute_stats(const double *v, unsigned n)
{
    struct stats s;
    double sum = 0.0, sq = 0.0;
    unsigned i;

    s.min = s.max = v[0];
    for (i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < s.min)
            s.min = v[i];
        if (v[i] > s.max)
            s.max = v[i];
    }
    s.mean = sum / n;
    for (i = 0; i < n; i++) {
        double d = v[i] - s.mean;
        sq += d * d;
    }
    s.var = sq / n;
    return s;
}

static void sample_and_store(unsigned iter)
{
    double temp = 18.0 + 10.0 * rng_unit();
    double hum = 40.0 + 30.0 * rng_unit();
    struct stats st_t, st_h;
    char record[192];
    uint32_t crc;
    FILE *fp;
    struct stat sb;
    time_t now = time(NULL);

    window_temp[window_pos] = temp;
    window_hum[window_pos] = hum;
    window_pos = (window_pos + 1) % WINDOW;
    if (window_fill < WINDOW)
        window_fill++;

    st_t = compute_stats(window_temp, window_fill);
    st_h = compute_stats(window_hum, window_fill);

    snprintf(record, sizeof(record), "%u,%ld,%.2f,%.2f,%.2f,%.4f,%.2f,%.4f",
             iter, (long)now, temp, hum, st_t.mean, st_t.var, st_h.mean, st_h.var);
    crc = crc32_buf(record, strlen(record));
    last_crc = crc;

    if (stat(READINGS_FILE, &sb) != 0 || sb.st_size == 0) {
        fp = fopen(READINGS_FILE, "a");
        if (fp) {
            fputs("iter,epoch,temp,hum,temp_mean,temp_var,hum_mean,hum_var,crc\n", fp);
            fclose(fp);
        }
    }

    fp = fopen(READINGS_FILE, "a");
    if (fp) {
        fprintf(fp, "%s,%08x\n", record, crc);
        fclose(fp);
    }

    log_msg("sample iter=%u temp=%.2f hum=%.2f t_min=%.2f t_max=%.2f crc=%08x",
            iter, temp, hum, st_t.min, st_t.max, crc);
}

static void set_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static int tcp_connect(const char *host, const char *port)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        set_timeouts(fd);
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

static int udp_send(const char *host, const char *port, const char *buf, size_t len)
{
    struct addrinfo hints, *res = NULL;
    int fd, ok = -1;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0) {
        set_timeouts(fd);
        if (sendto(fd, buf, len, 0, res->ai_addr, res->ai_addrlen) == (ssize_t)len)
            ok = 0;
        close(fd);
    }
    freeaddrinfo(res);
    return ok;
}

static int tcp_probe(const char *host, const char *port)
{
    int fd = tcp_connect(host, port);

    if (fd < 0)
        return -1;
    close(fd);
    return 0;
}

static int http_get(const char *host, const char *path)
{
    char req[256];
    char resp[512];
    int fd, status = -1;
    ssize_t n, total = 0, sent;

    fd = tcp_connect(host, "80");
    if (fd < 0)
        return -1;

    snprintf(req, sizeof(req),
             "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: owrt-telemetry/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);

    sent = send(fd, req, strlen(req), 0);
    if (sent > 0) {
        while (total < (ssize_t)sizeof(resp) - 1 &&
               (n = recv(fd, resp + total, sizeof(resp) - 1 - total, 0)) > 0)
            total += n;
    }
    close(fd);

    resp[total] = '\0';
    if (total >= 12 && strncmp(resp, "HTTP/1.", 7) == 0)
        status = atoi(resp + 9);
    return status;
}

static int dns_lookup(const char *host)
{
    struct addrinfo hints, *res = NULL;
    char addr[INET_ADDRSTRLEN];
    struct sockaddr_in *sin;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res)
        return -1;

    sin = (struct sockaddr_in *)res->ai_addr;
    inet_ntop(AF_INET, &sin->sin_addr, addr, sizeof(addr));
    log_msg("dns host=%s addr=%s", host, addr);
    freeaddrinfo(res);
    return 0;
}

static void send_internal_telemetry(unsigned iter)
{
    char payload[128];
    size_t i;
    int status;

    snprintf(payload, sizeof(payload), "dev=OWRT-SENSOR-01 seq=%u crc=%08x", iter, last_crc);

    for (i = 0; i < N_INTERNAL; i++) {
        int udp_rc = udp_send(internal_hosts[i], UDP_PORT, payload, strlen(payload));
        int tcp_rc = tcp_probe(internal_hosts[i], TCP_PROBE_PORT);
        log_msg("telemetry host=%s udp=%d tcp=%d", internal_hosts[i], udp_rc, tcp_rc);
    }

    status = http_get("192.168.1.1", "/status");
    log_msg("internal http host=192.168.1.1 status=%d", status);
}

static void check_external(void)
{
    size_t i;

    for (i = 0; i < N_EXTERNAL; i++) {
        if (dns_lookup(external_hosts[i]) != 0) {
            log_msg("dns failed host=%s", external_hosts[i]);
            continue;
        }
        log_msg("http host=%s status=%d", external_hosts[i], http_get(external_hosts[i], "/"));
    }
}

static void verify_readings(void)
{
    FILE *fp = fopen(READINGS_FILE, "r");
    char line[256];
    unsigned ok = 0, bad = 0;

    if (!fp)
        return;

    while (fgets(line, sizeof(line), fp)) {
        char *comma = strrchr(line, ',');
        unsigned stored;
        size_t plen;

        if (!comma || strncmp(line, "iter", 4) == 0)
            continue;
        if (sscanf(comma + 1, "%x", &stored) != 1) {
            bad++;
            continue;
        }
        plen = (size_t)(comma - line);
        if (crc32_buf(line, plen) == stored)
            ok++;
        else
            bad++;
    }
    fclose(fp);
    log_msg("readings verified ok=%u bad=%u", ok, bad);
}

static void rotate_files(void)
{
    struct stat sb;

    if (stat(LOG_FILE, &sb) == 0 && sb.st_size > MAX_LOG_BYTES) {
        rename(LOG_FILE, LOG_FILE ".1");
        log_msg("device log rotated");
    }

    if (stat(READINGS_FILE, &sb) == 0 && sb.st_size > MAX_LOG_BYTES * 2) {
        unlink(READINGS_FILE ".1");
        rename(READINGS_FILE, READINGS_FILE ".1");
        log_msg("readings rotated");
    }

    verify_readings();
}

int main(void)
{
    time_t start = time(NULL);
    unsigned iter;

    signal(SIGPIPE, SIG_IGN);
    mkdir(DATA_DIR, 0755);

    iter = load_state();
    log_msg("telemetry agent started, resuming at iteration %u", iter);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        double elapsed, left;
        unsigned nap;

        iter++;
        sample_and_store(iter);
        send_internal_telemetry(iter);

        if (iter % 3 == 0)
            check_external();
        if (iter % 5 == 0)
            rotate_files();

        save_state(iter);

        elapsed = difftime(time(NULL), start);
        if (elapsed >= RUN_SECONDS)
            break;

        left = RUN_SECONDS - elapsed;
        nap = (left > LOOP_INTERVAL) ? LOOP_INTERVAL : (unsigned)left;
        if (nap > 0)
            sleep(nap);
    }

    log_msg("telemetry agent finished after %u iterations", iter);
    return 0;
}
