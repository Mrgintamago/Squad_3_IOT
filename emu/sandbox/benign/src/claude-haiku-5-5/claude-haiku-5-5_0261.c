/*
 * iot_telemetry.c - benign IoT device telemetry task for OpenWrt (musl, C99/POSIX)
 * Variation seed: a033697b230b
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>
#include <errno.h>
#include <signal.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define VARIATION_SEED   0xa033697b230bULL
#define RUN_SECONDS      120
#define LOG_DIR          "/tmp/iotdev"
#define LOG_PATH         "/tmp/iotdev/device.log"
#define LOG_ROTATED      "/tmp/iotdev/device.log.1"
#define READINGS_PATH    "/tmp/iotdev/readings.csv"
#define STATE_PATH       "/tmp/iotdev/state.cfg"
#define SCRATCH_PATH     "/tmp/iotdev/scratch.tmp"
#define ROTATE_LIMIT     16384L
#define HTTP_TIMEOUT_MS  1500
#define MAX_READINGS     256
#define UPLOAD_TAIL      1024

static const char *INTERNAL_IPS[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(INTERNAL_IPS) / sizeof(INTERNAL_IPS[0]))
#define N_EXTERNAL (sizeof(EXTERNAL_HOSTS) / sizeof(EXTERNAL_HOSTS[0]))

static uint64_t rng_state;

static uint64_t rng_next(void)
{
    uint64_t z = (rng_state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 11) / 9007199254740992.0;
}

static time_t now_sec(void)
{
    return time(NULL);
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    if (ms <= 0) return;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static uint32_t crc32_buf(const unsigned char *buf, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    size_t i;
    int k;
    for (i = 0; i < n; i++) {
        c ^= buf[i];
        for (k = 0; k < 8; k++)
            c = (c & 1u) ? (c >> 1) ^ 0xEDB88320u : (c >> 1);
    }
    return ~c;
}

static void log_line(const char *msg)
{
    FILE *f = fopen(LOG_PATH, "a");
    char ts[32];
    struct tm tmv;
    time_t t = now_sec();
    if (!f) return;
    gmtime_r(&t, &tmv);
    strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%SZ", &tmv);
    fprintf(f, "%s %s\n", ts, msg);
    fclose(f);
}

static void ensure_dir(void)
{
    if (mkdir(LOG_DIR, 0755) < 0 && errno != EEXIST) {
        /* Fall back to /tmp directly if the subdirectory cannot be created. */
    }
}

/* ---------- state file ---------- */

static unsigned long load_counter(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned long v = 0;
    if (f) {
        if (fscanf(f, "counter=%lu", &v) != 1) v = 0;
        fclose(f);
    }
    return v;
}

static void save_state(unsigned long counter, double last_mean)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) return;
    fprintf(f, "counter=%lu\nlast_mean=%.4f\n", counter, last_mean);
    fclose(f);
}

/* ---------- sensor simulation, parsing and statistics ---------- */

static double simulate_reading(double base, double amp)
{
    return base + amp * (rng_unit() * 2.0 - 1.0);
}

static void append_reading(time_t t, double temp, double hum, unsigned int seq)
{
    FILE *f = fopen(READINGS_PATH, "a");
    if (!f) return;
    fprintf(f, "%ld,%.3f,%.3f,%u\n", (long)t, temp, hum, seq);
    fclose(f);
}

/* Read the most recent readings back and parse the temperature column. */
static size_t load_recent_temps(double *out, size_t max)
{
    FILE *f = fopen(READINGS_PATH, "r");
    char line[128];
    size_t count = 0, i;
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        char *p = strchr(line, ',');
        char *end;
        double v;
        if (!p) continue;
        v = strtod(p + 1, &end);
        if (end == p + 1) continue;
        if (count < max) {
            out[count++] = v;
        } else {
            for (i = 1; i < max; i++) out[i - 1] = out[i];
            out[max - 1] = v;
        }
    }
    fclose(f);
    return count;
}

static void stats(const double *v, size_t n, double *mean, double *sd)
{
    double sum = 0.0, var = 0.0;
    size_t i;
    if (n == 0) { *mean = 0.0; *sd = 0.0; return; }
    for (i = 0; i < n; i++) sum += v[i];
    *mean = sum / (double)n;
    for (i = 0; i < n; i++) {
        double d = v[i] - *mean;
        var += d * d;
    }
    *sd = (n > 1) ? __builtin_sqrt(var / (double)(n - 1)) : 0.0;
}

/* ---------- networking helpers (all with timeouts) ---------- */

static int connect_timed(const struct sockaddr *sa, socklen_t slen, int timeout_ms)
{
    struct timeval io;
    fd_set wfds;
    struct timeval tv;
    int fd, flags, rc, err = 0;
    socklen_t el = sizeof err;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, slen);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) { close(fd); return -1; }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) { close(fd); return -1; }
    }

    fcntl(fd, F_SETFL, flags);
    io.tv_sec = 2;
    io.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
    return fd;
}

static int make_addr_in(const char *ip, int port, struct sockaddr_in *sin)
{
    memset(sin, 0, sizeof *sin);
    sin->sin_family = AF_INET;
    sin->sin_port = htons((uint16_t)port);
    return inet_pton(AF_INET, ip, &sin->sin_addr) == 1;
}

static void send_udp_telemetry(const char *ip, int port, const char *payload)
{
    struct sockaddr_in sin;
    int fd;
    if (!make_addr_in(ip, port, &sin)) return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;
    sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sin, sizeof sin);
    close(fd);
}

static void http_request(int fd, const char *host, const char *method,
                         const char *path, const char *body, size_t blen)
{
    char req[1400];
    char resp[512];
    int n;
    if (body) {
        n = snprintf(req, sizeof req,
            "%s %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iotdev/1.0\r\n"
            "Content-Type: text/plain\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n",
            method, path, host, blen);
        if (n < 0 || (size_t)n + blen >= sizeof req) return;
        memcpy(req + n, body, blen);
        n += (int)blen;
    } else {
        n = snprintf(req, sizeof req,
            "%s %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iotdev/1.0\r\nConnection: close\r\n\r\n",
            method, path, host);
        if (n < 0) return;
    }
    send(fd, req, (size_t)n, 0);
    /* Read a little of the response; timeouts or closed sockets are fine. */
    recv(fd, resp, sizeof resp, 0);
}

static void probe_internal(const char *ip)
{
    struct sockaddr_in sin;
    int fd;

    if (!make_addr_in(ip, 8080, &sin)) return;
    fd = connect_timed((struct sockaddr *)&sin, sizeof sin, HTTP_TIMEOUT_MS);
    if (fd >= 0) close(fd);

    if (!make_addr_in(ip, 80, &sin)) return;
    fd = connect_timed((struct sockaddr *)&sin, sizeof sin, HTTP_TIMEOUT_MS);
    if (fd >= 0) {
        http_request(fd, ip, "GET", "/status", NULL, 0);
        close(fd);
    }
}

static void fetch_external(const char *host)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res)
        return;

    for (ai = res; ai; ai = ai->ai_next) {
        fd = connect_timed(ai->ai_addr, ai->ai_addrlen, HTTP_TIMEOUT_MS);
        if (fd >= 0) {
            http_request(fd, host, "GET", "/", NULL, 0);
            close(fd);
            break;
        }
    }
    freeaddrinfo(res);
}

static void upload_log_tail(void)
{
    struct sockaddr_in sin;
    char buf[UPLOAD_TAIL + 1];
    FILE *f;
    long size;
    size_t got;
    int fd;

    f = fopen(LOG_PATH, "r");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, size > UPLOAD_TAIL ? size - UPLOAD_TAIL : 0, SEEK_SET);
    got = fread(buf, 1, UPLOAD_TAIL, f);
    fclose(f);
    buf[got] = '\0';

    if (!make_addr_in("172.50.0.2", 80, &sin)) return;
    fd = connect_timed((struct sockaddr *)&sin, sizeof sin, HTTP_TIMEOUT_MS);
    if (fd >= 0) {
        http_request(fd, "172.50.0.2", "POST", "/upload", buf, got);
        close(fd);
    }
}

static void network_round(unsigned int seq)
{
    char payload[128];
    size_t i;

    for (i = 0; i < N_INTERNAL; i++) {
        snprintf(payload, sizeof payload, "TELEM seq=%u dev=iot-%02u crc=%08lx",
                 seq, (unsigned)i,
                 (unsigned long)crc32_buf((const unsigned char *)&seq, sizeof seq));
        send_udp_telemetry(INTERNAL_IPS[i], 9999, payload);
        probe_internal(INTERNAL_IPS[i]);
    }
    for (i = 0; i < N_EXTERNAL; i++)
        fetch_external(EXTERNAL_HOSTS[i]);
}

/* ---------- disk housekeeping (only inside /tmp/iotdev) ---------- */

static void rotate_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > ROTATE_LIMIT) {
        unlink(LOG_ROTATED);
        rename(LOG_PATH, LOG_ROTATED);
        log_line("log rotated");
    }
    if (stat(READINGS_PATH, &st) == 0 && st.st_size > ROTATE_LIMIT) {
        unlink(READINGS_PATH);
        log_line("readings reset");
    }
}

static void scratch_io(unsigned int seq)
{
    FILE *f = fopen(SCRATCH_PATH, "w");
    char buf[64];
    unsigned char raw[256];
    size_t n, i;
    if (!f) return;
    for (i = 0; i < sizeof raw; i++) raw[i] = (unsigned char)rng_next();
    fprintf(f, "seq=%u crc=%08lx\n", seq,
            (unsigned long)crc32_buf(raw, sizeof raw));
    fclose(f);

    f = fopen(SCRATCH_PATH, "r");
    if (f) {
        n = fread(buf, 1, sizeof buf - 1, f);
        buf[n] = '\0';
        fclose(f);
    }
    unlink(SCRATCH_PATH);
}

/* ---------- main ---------- */

int main(void)
{
    static double temps[MAX_READINGS];
    time_t start, now;
    unsigned long counter;
    unsigned int seq = 0;
    unsigned long iter = 0;
    double base_temp = 21.0 + (double)(VARIATION_SEED % 37) / 10.0;
    double base_hum = 45.0 + (double)(VARIATION_SEED % 23) / 2.0;
    char msg[160];

    signal(SIGPIPE, SIG_IGN);
    rng_state = VARIATION_SEED ^ (uint64_t)time(NULL);
    ensure_dir();

    counter = load_counter();
    start = now_sec();
    log_line("device start");

    while ((now = now_sec()) - start < RUN_SECONDS) {
        double temp, hum, mean, sd;
        size_t n;
        int sleep_s;
        long remaining_ms;

        seq++;
        iter++;
        counter++;

        /* Sensor sampling */
        temp = simulate_reading(base_temp, 1.5);
        hum = simulate_reading(base_hum, 6.0);
        append_reading(now, temp, hum, seq);

        /* Parse back and compute statistics */
        n = load_recent_temps(temps, MAX_READINGS);
        stats(temps, n, &mean, &sd);
        snprintf(msg, sizeof msg,
                 "seq=%u temp=%.2f hum=%.2f n=%zu mean=%.3f sd=%.3f",
                 seq, temp, hum, n, mean, sd);
        log_line(msg);

        /* CPU work: checksum over the readings file contents */
        {
            FILE *f = fopen(READINGS_PATH, "r");
            unsigned char chunk[512];
            uint32_t crc = 0;
            size_t got;
            if (f) {
                while ((got = fread(chunk, 1, sizeof chunk, f)) > 0)
                    crc ^= crc32_buf(chunk, got);
                fclose(f);
            }
            snprintf(msg, sizeof msg, "readings crc=%08lx", (unsigned long)crc);
            log_line(msg);
        }

        /* Network activity every third iteration */
        if (iter % 3 == 1)
            network_round(seq);

        /* Periodic sync of the device log to the server */
        if (iter % 4 == 0)
            upload_log_tail();

        /* Temporary file create/write/read/delete */
        if (iter % 2 == 0)
            scratch_io(seq);

        /* Rotate or reset files when they grow */
        rotate_if_needed();

        save_state(counter, mean);

        /* Sleep between iterations without exceeding the total run time */
        sleep_s = 2 + (int)(rng_next() % 4);
        remaining_ms = (long)(RUN_SECONDS - (now_sec() - start)) * 1000L;
        if (remaining_ms <= 0) break;
        if ((long)sleep_s * 1000L > remaining_ms)
            sleep_s = (int)(remaining_ms / 1000L);
        if (sleep_s > 0)
            sleep_ms((long)sleep_s * 1000L);
        else
            sleep_ms(remaining_ms);
    }

    log_line("device stop");
    save_state(counter, 0.0);
    return 0;
}
