/* iot_telemetry.c - OpenWrt sensor telemetry task: batch readings, checksums,
 * local statistics, /tmp log maintenance, and periodic status reporting. */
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

#define RUN_SECONDS      120
#define LOOP_SLEEP       10
#define BATCH_SIZE       20
#define MAX_SAMPLES      1024
#define LOG_ROTATE_BYTES 2048
#define ROTATE_EVERY     6
#define RX_BUF           512
#define CONNECT_TIMEOUT  2
#define IO_TIMEOUT       3
#define TELEMETRY_PORT   9001
#define DEVICE_ID        "openwrt-node"

static const uint64_t DATASET_SEED = 0x5cfeef8e1f51ULL;

static const char *READINGS_PATH = "/tmp/iot_readings.csv";
static const char *LOG_PATH      = "/tmp/iot_telemetry.log";
static const char *LOG_ROTATED   = "/tmp/iot_telemetry.log.1";
static const char *STATE_PATH    = "/tmp/iot_state.dat";

static const char *INTERNAL_HOSTS[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    long   count;
    double mean;
    double min;
    double max;
    double var;
    double median;
} stats_t;

static uint64_t rng_state;

static uint32_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
    }
    return ~crc;
}

static uint16_t fletcher16(const unsigned char *data, size_t len)
{
    uint16_t s1 = 0, s2 = 0;
    for (size_t i = 0; i < len; i++) {
        s1 = (uint16_t)((s1 + data[i]) % 255);
        s2 = (uint16_t)((s2 + s1) % 255);
    }
    return (uint16_t)((s2 << 8) | s1);
}

static void append_readings(FILE *f, long ts, int count)
{
    for (int i = 0; i < count; i++) {
        double temp = 18.0 + (rng_next() % 1200) / 100.0;
        double hum  = 30.0 + (rng_next() % 4000) / 100.0;
        double volt = 3.00 + (rng_next() % 120) / 100.0;
        fprintf(f, "ts=%ld;temp=%.2f;hum=%.2f;volt=%.2f\n", ts + i, temp, hum, volt);
    }
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static int compute_stats(const char *path, stats_t *st, uint32_t *crc_out)
{
    static double samples[MAX_SAMPLES];
    char line[160];
    size_t n = 0;

    FILE *f = fopen(path, "r");
    if (!f)
        return -1;

    while (n < MAX_SAMPLES && fgets(line, sizeof line, f)) {
        long ts;
        double t, h, v;
        if (sscanf(line, "ts=%ld;temp=%lf;hum=%lf;volt=%lf", &ts, &t, &h, &v) == 4)
            samples[n++] = t;
    }
    fclose(f);
    if (n == 0)
        return -1;

    double sum = 0.0, mn = samples[0], mx = samples[0];
    for (size_t i = 0; i < n; i++) {
        sum += samples[i];
        if (samples[i] < mn) mn = samples[i];
        if (samples[i] > mx) mx = samples[i];
    }
    double mean = sum / (double)n, var = 0.0;
    for (size_t i = 0; i < n; i++) {
        double d = samples[i] - mean;
        var += d * d;
    }
    var /= (double)n;

    *crc_out = crc32_buf((const unsigned char *)samples, n * sizeof(double));

    qsort(samples, n, sizeof samples[0], cmp_double);

    st->count  = (long)n;
    st->mean   = mean;
    st->min    = mn;
    st->max    = mx;
    st->var    = var;
    st->median = (n % 2) ? samples[n / 2] : (samples[n / 2 - 1] + samples[n / 2]) / 2.0;
    return 0;
}

static int make_addr(const char *ip, int port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port   = htons((uint16_t)port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static void set_io_timeouts(int fd, int secs)
{
    struct timeval tv = { secs, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Non-blocking connect bounded by a select() timeout. Returns fd or -1. */
static int connect_timeout(const struct sockaddr *sa, socklen_t len, int secs)
{
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, sa, len) < 0) {
        if (errno != EINPROGRESS)
            goto fail;

        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { secs, 0 };
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0)
            goto fail;

        int err = 0;
        socklen_t el = sizeof err;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) < 0 || err != 0)
            goto fail;
    }

    fcntl(fd, F_SETFL, flags);
    set_io_timeouts(fd, IO_TIMEOUT);
    return fd;

fail:
    close(fd);
    return -1;
}

static void udp_send(const char *ip, int port, const void *buf, size_t len)
{
    struct sockaddr_in sa;
    if (make_addr(ip, port, &sa) < 0)
        return;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    set_io_timeouts(fd, IO_TIMEOUT);
    sendto(fd, buf, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/* Minimal HTTP/1.1 GET; returns the status code or -1 on any failure. */
static int http_get(const struct sockaddr *sa, socklen_t len,
                    const char *host, const char *path)
{
    int fd = connect_timeout(sa, len, CONNECT_TIMEOUT);
    if (fd < 0)
        return -1;

    char req[256];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.1\r\nHost: %s\r\n"
                     "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                     path, host);

    int status = -1;
    if (n > 0 && send(fd, req, (size_t)n, 0) == n) {
        char rx[RX_BUF];
        ssize_t got = recv(fd, rx, sizeof rx - 1, 0);
        if (got > 0) {
            rx[got] = '\0';
            int code = 0;
            if (sscanf(rx, "HTTP/%*d.%*d %d", &code) == 1)
                status = code;
        }
    }
    close(fd);
    return status;
}

static int http_get_host(const char *host)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return -1;

    int status = http_get(res->ai_addr, res->ai_addrlen, host, "/");
    freeaddrinfo(res);
    return status;
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    rng_state = DATASET_SEED;

    time_t start = time(NULL);
    unsigned iter = 0;
    uint32_t last_crc = 0;

    FILE *sf = fopen(STATE_PATH, "r");
    if (sf) {
        if (fscanf(sf, "%u %x", &iter, &last_crc) != 2) {
            iter = 0;
            last_crc = 0;
        }
        fclose(sf);
    }

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        iter++;
        long ts = (long)time(NULL);

        /* 1. Sensor batch -> readings file */
        FILE *rf = fopen(READINGS_PATH, "a");
        if (rf) {
            append_readings(rf, ts, BATCH_SIZE);
            fclose(rf);
        }

        /* 2. Read back, compute statistics and checksums */
        stats_t st;
        uint32_t crc = 0;
        int have_stats = (compute_stats(READINGS_PATH, &st, &crc) == 0);
        if (!have_stats)
            memset(&st, 0, sizeof st);

        char summary[256];
        int slen = snprintf(summary, sizeof summary,
                            "dev=%s ts=%ld iter=%u n=%ld mean=%.2f min=%.2f max=%.2f "
                            "var=%.4f median=%.2f crc=%08x\n",
                            DEVICE_ID, ts, iter, st.count, st.mean, st.min, st.max,
                            st.var, st.median, crc);
        if (slen < 0)
            slen = 0;
        if ((size_t)slen >= sizeof summary)
            slen = sizeof summary - 1;

        uint16_t f16 = fletcher16((const unsigned char *)summary, (size_t)slen);
        last_crc = crc ^ f16;

        /* 3. Append to log and rotate when it grows too large */
        FILE *lf = fopen(LOG_PATH, "a");
        if (lf) {
            fputs(summary, lf);
            fclose(lf);
        }

        struct stat sb;
        if (stat(LOG_PATH, &sb) == 0 && sb.st_size >= LOG_ROTATE_BYTES)
            rename(LOG_PATH, LOG_ROTATED);

        /* 4. Periodically drop the readings file so it starts fresh */
        if (iter % ROTATE_EVERY == 0)
            remove(READINGS_PATH);

        /* 5. Persist small state file */
        sf = fopen(STATE_PATH, "w");
        if (sf) {
            fprintf(sf, "%u %08x\n", iter, last_crc);
            fclose(sf);
        }

        /* 6. Telemetry over UDP to internal collectors */
        char packet[300];
        int plen = snprintf(packet, sizeof packet, "%s", summary);
        if (plen > 0 && (size_t)plen < sizeof packet) {
            size_t pl = (size_t)plen;
            int fl = snprintf(packet + pl, sizeof packet - pl, "f16=%04x\n", f16);
            if (fl > 0)
                pl += (size_t)fl;
            udp_send("172.50.0.1", TELEMETRY_PORT, packet, pl);
            udp_send("172.50.0.2", TELEMETRY_PORT, packet, pl);
        }

        /* 7. Internal TCP connection attempts and simple HTTP status requests */
        for (size_t i = 0; i < sizeof INTERNAL_HOSTS / sizeof INTERNAL_HOSTS[0]; i++) {
            struct sockaddr_in sa;
            if (make_addr(INTERNAL_HOSTS[i], 80, &sa) < 0)
                continue;
            if (i == 1) {
                int fd = connect_timeout((struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT);
                if (fd >= 0)
                    close(fd);
            } else {
                http_get((struct sockaddr *)&sa, sizeof sa, INTERNAL_HOSTS[i], "/status");
            }
        }

        /* 8. External DNS lookup followed by HTTP GET on port 80 */
        for (size_t i = 0; i < sizeof EXTERNAL_HOSTS / sizeof EXTERNAL_HOSTS[0]; i++)
            http_get_host(EXTERNAL_HOSTS[i]);

        /* 9. Sleep until the next iteration, respecting the total run time */
        double remaining = RUN_SECONDS - difftime(time(NULL), start);
        if (remaining > 0) {
            unsigned wait = (remaining < LOOP_SLEEP) ? (unsigned)remaining : LOOP_SLEEP;
            if (wait > 0)
                sleep(wait);
        }
    }

    return 0;
}
