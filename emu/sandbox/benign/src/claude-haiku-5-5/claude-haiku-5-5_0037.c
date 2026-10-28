/*
 * iot_telemetry.c - sensor telemetry agent for an OpenWrt gateway.
 * Samples simulated sensor readings, computes checksums and statistics,
 * keeps a rotating log under /tmp, reports to local collectors and checks
 * upstream health endpoints. Runs for a fixed period, then exits with 0.
 */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <signal.h>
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

#define RUN_SECONDS        120
#define DEVICE_SEED        0xfddcc5af8cefULL
#define SAMPLES_PER_BATCH  32
#define LOG_FILE           "/tmp/telemetry.log"
#define LOG_MAX_BYTES      16384
#define BATCH_FILE         "/tmp/telemetry_batch.bin"
#define STATE_FILE         "/tmp/telemetry.state"
#define CONNECT_TIMEOUT_MS 1500
#define IO_TIMEOUT_SEC     2
#define SLEEP_STEP_SEC     3
#define TELEMETRY_PORT     9000

static const char *internal_udp_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[]     = { "www.google.com", "www.bing.com", "example.com" };

#define N_INTERNAL (sizeof internal_udp_hosts / sizeof internal_udp_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    double temperature;
    double humidity;
    double voltage;
} sample_t;

typedef struct {
    double mean;
    double min;
    double max;
    double variance;
} stats_t;

static uint32_t crc_table[256];
static uint64_t rng_state;

/* ---------- checksums ---------- */

static void crc_init(void)
{
    uint32_t i;
    int k;
    for (i = 0; i < 256; i++) {
        uint32_t c = i;
        for (k = 0; k < 8; k++)
            c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crc_table[i] = c;
    }
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    size_t i;
    for (i = 0; i < n; i++)
        c = crc_table[(c ^ p[i]) & 0xFFu] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

/* RFC 1071 Internet checksum */
static uint16_t inet_checksum(const unsigned char *p, size_t n)
{
    uint32_t sum = 0;
    size_t i;
    for (i = 0; i + 1 < n; i += 2)
        sum += (uint32_t)((p[i] << 8) | p[i + 1]);
    if (i < n)
        sum += (uint32_t)(p[i] << 8);
    while (sum >> 16)
        sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)~sum;
}

/* ---------- pseudo-random sensor noise (xorshift64) ---------- */

static uint64_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 11) * (1.0 / 9007199254740992.0);
}

static void sample_batch(sample_t *out, size_t n)
{
    static double temp = 22.0, hum = 45.0, volt = 3.30;
    size_t i;
    for (i = 0; i < n; i++) {
        temp += (rng_unit() - 0.5) * 0.4;
        hum  += (rng_unit() - 0.5) * 0.8;
        volt += (rng_unit() - 0.5) * 0.01;
        if (temp < 10.0) temp = 10.0;
        if (temp > 35.0) temp = 35.0;
        if (hum < 20.0)  hum = 20.0;
        if (hum > 90.0)  hum = 90.0;
        if (volt < 3.00) volt = 3.00;
        if (volt > 3.60) volt = 3.60;
        out[i].temperature = temp;
        out[i].humidity = hum;
        out[i].voltage = volt;
    }
}

static stats_t compute_stats(const double *v, size_t n)
{
    stats_t s;
    double sum = 0.0, sq = 0.0;
    size_t i;

    s.min = s.max = v[0];
    for (i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < s.min) s.min = v[i];
        if (v[i] > s.max) s.max = v[i];
    }
    s.mean = sum / (double)n;
    for (i = 0; i < n; i++) {
        double d = v[i] - s.mean;
        sq += d * d;
    }
    s.variance = sq / (double)n;
    return s;
}

/* ---------- local files under /tmp ---------- */

static void log_append(const char *line)
{
    struct stat st;
    FILE *f;

    if (stat(LOG_FILE, &st) == 0 && st.st_size > LOG_MAX_BYTES)
        rename(LOG_FILE, LOG_FILE ".1");   /* keeps one previous generation */

    f = fopen(LOG_FILE, "a");
    if (!f)
        return;
    fprintf(f, "%s\n", line);
    fclose(f);
}

/* Write the batch, read it back, verify the CRC, and delete it every 5th pass. */
static void batch_roundtrip(const sample_t *batch, unsigned int iter)
{
    static unsigned char back[SAMPLES_PER_BATCH * sizeof(sample_t)];
    const unsigned char *out = (const unsigned char *)batch;
    size_t nbytes = sizeof back;
    size_t got = 0;
    FILE *f;

    f = fopen(BATCH_FILE, "wb");
    if (!f)
        return;
    fwrite(out, 1, nbytes, f);
    fclose(f);

    f = fopen(BATCH_FILE, "rb");
    if (f) {
        got = fread(back, 1, nbytes, f);
        fclose(f);
    }
    if (got != nbytes || crc32_buf(back, nbytes) != crc32_buf(out, nbytes))
        log_append("batch verify failed");

    if (iter % 5 == 0)
        unlink(BATCH_FILE);
}

static unsigned int load_state(void)
{
    unsigned int iter = 0;
    FILE *f = fopen(STATE_FILE, "r");
    if (f) {
        if (fscanf(f, "iter=%u", &iter) != 1)
            iter = 0;
        fclose(f);
    }
    return iter;
}

static void save_state(unsigned int iter)
{
    FILE *f = fopen(STATE_FILE, "w");
    if (!f)
        return;
    fprintf(f, "iter=%u\n", iter);
    fclose(f);
}

/* ---------- networking (IPv4, short timeouts) ---------- */

static int make_addr(const char *ip, unsigned short port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static void udp_send(const char *ip, unsigned short port, const char *msg, size_t len)
{
    struct sockaddr_in sa;
    struct timeval tv;
    int fd;

    if (make_addr(ip, port, &sa) != 0)
        return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    sendto(fd, msg, len, 0, (const struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/* Non-blocking connect bounded by CONNECT_TIMEOUT_MS. Returns a blocking fd with I/O timeouts, or -1. */
static int tcp_connect(const struct sockaddr_in *sa)
{
    int fd, flags, ok = -1;
    struct timeval tv;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, (const struct sockaddr *)sa, sizeof *sa) == 0) {
        ok = 0;
    } else if (errno == EINPROGRESS) {
        fd_set wfds;
        int err = 0;
        socklen_t len = sizeof err;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = CONNECT_TIMEOUT_MS / 1000;
        tv.tv_usec = (CONNECT_TIMEOUT_MS % 1000) * 1000;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0 &&
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) == 0 && err == 0)
            ok = 0;
    }

    if (ok != 0) {
        close(fd);
        return -1;
    }

    fcntl(fd, F_SETFL, flags);   /* back to blocking, bounded by the timeouts below */
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

static void tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    int fd;

    if (make_addr(ip, port, &sa) != 0)
        return;
    fd = tcp_connect(&sa);
    if (fd >= 0)
        close(fd);
}

/* Sends a GET and returns the HTTP status code, or -1 on any failure. */
static int http_get(const struct sockaddr_in *sa, const char *host, const char *path)
{
    char req[512];
    char resp[1024];
    int fd, n, status = -1;
    size_t got = 0;
    ssize_t r;

    fd = tcp_connect(sa);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n > 0 && (size_t)n < sizeof req && send(fd, req, (size_t)n, 0) == n) {
        while (got < sizeof resp - 1 &&
               (r = recv(fd, resp + got, sizeof resp - 1 - got, 0)) > 0)
            got += (size_t)r;
        resp[got] = '\0';

        {
            int code = 0;
            if (sscanf(resp, "HTTP/%*d.%*d %d", &code) == 1)
                status = code;
        }
    }

    close(fd);
    return status;
}

static int http_get_ip(const char *ip, const char *host, const char *path)
{
    struct sockaddr_in sa;
    if (make_addr(ip, 80, &sa) != 0)
        return -1;
    return http_get(&sa, host, path);
}

/* Resolves an IPv4 address with getaddrinfo, then performs an HTTP GET on port 80. */
static int fetch_external(const char *name)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in sa;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(name, "80", &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;

    memcpy(&sa, res->ai_addr, sizeof sa);
    freeaddrinfo(res);

    return http_get(&sa, name, "/");
}

/* ---------- one telemetry cycle ---------- */

static void run_iteration(unsigned int iter)
{
    sample_t batch[SAMPLES_PER_BATCH];
    double temps[SAMPLES_PER_BATCH];
    char csv[4096];
    char line[512];
    char pkt[256];
    size_t csv_len = 0, parsed = 0, i;
    double parsed_sum = 0.0;
    uint32_t csv_crc;
    uint16_t csum;
    stats_t st;
    char *cur;
    int plen;

    sample_batch(batch, SAMPLES_PER_BATCH);

    for (i = 0; i < SAMPLES_PER_BATCH; i++)
        temps[i] = batch[i].temperature;
    st = compute_stats(temps, SAMPLES_PER_BATCH);

    /* Serialize to text, then parse it back as a consistency check */
    for (i = 0; i < SAMPLES_PER_BATCH; i++) {
        int w = snprintf(csv + csv_len, sizeof csv - csv_len,
                         "t=%.2f;h=%.2f;v=%.3f\n",
                         batch[i].temperature, batch[i].humidity, batch[i].voltage);
        if (w < 0 || (size_t)w >= sizeof csv - csv_len)
            break;
        csv_len += (size_t)w;
    }

    cur = csv;
    while (cur && *cur) {
        double t = 0.0, h = 0.0, v = 0.0;
        if (sscanf(cur, "t=%lf;h=%lf;v=%lf", &t, &h, &v) == 3) {
            parsed_sum += t;
            parsed++;
        }
        cur = strchr(cur, '\n');
        if (cur)
            cur++;
    }

    csv_crc = crc32_buf((const unsigned char *)csv, csv_len);
    csum = inet_checksum((const unsigned char *)csv, csv_len);

    batch_roundtrip(batch, iter);

    snprintf(line, sizeof line,
             "%lu iter=%u mean=%.3f min=%.2f max=%.2f var=%.4f parsed=%lu sum=%.2f crc=%08lx csum=%04x",
             (unsigned long)time(NULL), iter, st.mean, st.min, st.max, st.variance,
             (unsigned long)parsed, parsed_sum,
             (unsigned long)csv_crc, (unsigned int)csum);
    log_append(line);

    /* Telemetry to the internal collectors */
    plen = snprintf(pkt, sizeof pkt, "TLM seq=%u mean=%.3f crc=%08lx\n",
                    iter, st.mean, (unsigned long)csv_crc);
    if (plen > 0)
        for (i = 0; i < N_INTERNAL; i++)
            udp_send(internal_udp_hosts[i], TELEMETRY_PORT, pkt, (size_t)plen);

    /* Internal TCP reachability and a simple HTTP status request */
    tcp_probe("172.50.0.1", 1883);
    tcp_probe("172.50.0.2", 8080);
    snprintf(line, sizeof line, "local http status=%d",
             http_get_ip("192.168.1.1", "192.168.1.1", "/cgi-bin/status"));
    log_append(line);

    /* External health checks, every third iteration */
    if (iter % 3 == 1) {
        for (i = 0; i < N_EXTERNAL; i++) {
            int status = fetch_external(external_hosts[i]);
            snprintf(line, sizeof line, "http host=%s status=%d", external_hosts[i], status);
            log_append(line);
        }
    }
}

static void seed_rng(void)
{
    rng_state = DEVICE_SEED ^ (uint64_t)time(NULL);
    if (rng_state == 0)
        rng_state = DEVICE_SEED;
}

int main(void)
{
    unsigned int iter;
    time_t deadline;

    signal(SIGPIPE, SIG_IGN);
    crc_init();
    seed_rng();

    iter = load_state();
    deadline = time(NULL) + RUN_SECONDS;

    while (time(NULL) < deadline) {
        time_t remaining;

        iter++;
        run_iteration(iter);
        save_state(iter);

        remaining = deadline - time(NULL);
        if (remaining <= 0)
            break;
        sleep((unsigned int)(remaining < SLEEP_STEP_SEC ? remaining : SLEEP_STEP_SEC));
    }

    return 0;
}
