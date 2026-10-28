#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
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

#define VARIATION_SEED   0xef3273534503ULL
#define RUN_SECONDS      120
#define LOOP_SLEEP_SEC   5
#define NET_TIMEOUT_SEC  3
#define READINGS_N       256
#define LOG_ROTATE_BYTES 4096L
#define LOG_PATH         "/tmp/iot_telemetry.log"
#define LOG_BACKUP_PATH  "/tmp/iot_telemetry.log.1"
#define STATE_PATH       "/tmp/iot_state.dat"
#define MANIFEST_TMP     "/tmp/fw_manifest.tmp"
#define FW_VERSION       "1.4.2"
#define BUF_SZ           2048

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    double mean;
    double var;
} stats_t;

static double now_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static uint64_t mix64(uint64_t x)
{
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33;
    x *= 0xc4ceb9fe1a85ec53ULL;
    x ^= x >> 33;
    return x;
}

static uint64_t xorshift64(uint64_t *s)
{
    uint64_t x = *s;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    *s = x;
    return x;
}

static uint32_t crc32_buf(const unsigned char *d, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < n; i++) {
        c ^= d[i];
        for (k = 0; k < 8; k++)
            c = (c & 1u) ? (c >> 1) ^ 0xEDB88320u : (c >> 1);
    }
    return ~c;
}

static stats_t compute_stats(const double *v, size_t n)
{
    stats_t s = { 0.0, 0.0 };
    size_t i;

    for (i = 0; i < n; i++)
        s.mean += v[i];
    s.mean /= (double)n;

    for (i = 0; i < n; i++) {
        double d = v[i] - s.mean;
        s.var += d * d;
    }
    s.var /= (double)n;
    return s;
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a;
    double y = *(const double *)b;
    return (x > y) - (x < y);
}

/* Moving-average smoothing followed by a median over the smoothed values. */
static double cpu_filter_median(const double *in, size_t n, double *out)
{
    double tmp[READINGS_N];
    size_t i, j, lo, hi, cnt;
    const size_t w = 8;

    for (i = 0; i < n; i++) {
        double sum = 0.0;
        lo = (i >= w) ? i - w : 0;
        hi = (i + w < n) ? i + w : n - 1;
        cnt = 0;
        for (j = lo; j <= hi; j++) {
            sum += in[j];
            cnt++;
        }
        out[i] = sum / (double)cnt;
    }

    memcpy(tmp, out, n * sizeof(double));
    qsort(tmp, n, sizeof(double), cmp_double);
    return tmp[n / 2];
}

static int resolve_ipv4(const char *host, const char *port, struct sockaddr_in *out)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0 || res == NULL)
        return -1;

    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

/* Connects with a bounded timeout. Returns a blocking socket fd or -1. */
static int tcp_connect_timeout(const struct sockaddr_in *sa, int secs)
{
    int fd, flags, rc, err = 0;
    socklen_t el = sizeof err;
    fd_set wfds;
    struct timeval tv;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)sa, sizeof *sa);
    if (rc < 0 && errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;

        if (select(fd + 1, NULL, &wfds, NULL, &tv) == 1) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = (err == 0) ? 0 : -1;
        } else {
            rc = -1;
        }
    }

    if (rc != 0) {
        close(fd);
        return -1;
    }

    fcntl(fd, F_SETFL, flags);
    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

static void udp_send(const struct sockaddr_in *sa, const char *msg, size_t len)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;
    sendto(fd, msg, len, 0, (const struct sockaddr *)sa, sizeof *sa);
    close(fd);
}

/* Minimal HTTP/1.0 GET on port 80. Returns bytes received or -1. */
static int http_get(const char *host, const char *path, char *body, size_t bodysz)
{
    struct sockaddr_in sa;
    char req[512];
    char tmp[1024];
    size_t total = 0, kept = 0;
    ssize_t n;
    int fd;

    if (body && bodysz)
        body[0] = '\0';

    if (resolve_ipv4(host, "80", &sa) < 0)
        return -1;

    fd = tcp_connect_timeout(&sa, NET_TIMEOUT_SEC);
    if (fd < 0)
        return -1;

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/1.4\r\nConnection: close\r\n\r\n",
             path, host);

    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    while ((n = recv(fd, tmp, sizeof tmp, 0)) > 0) {
        total += (size_t)n;
        if (body && bodysz > 1 && kept < bodysz - 1) {
            size_t room = bodysz - 1 - kept;
            size_t take = ((size_t)n < room) ? (size_t)n : room;
            memcpy(body + kept, tmp, take);
            kept += take;
        }
    }

    if (body && bodysz)
        body[kept] = '\0';

    close(fd);
    return total > 0 ? (int)total : -1;
}

static void rotate_log_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_BACKUP_PATH);
}

static void append_log(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");

    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

/* Reads back the tail of the telemetry log and returns its CRC-32. */
static uint32_t readback_log_crc(void)
{
    unsigned char buf[512];
    size_t n;
    long sz, off;
    FILE *f = fopen(LOG_PATH, "r");

    if (!f)
        return 0;

    if (fseek(f, 0, SEEK_END) == 0) {
        sz = ftell(f);
        off = (sz > (long)sizeof buf) ? sz - (long)sizeof buf : 0;
        fseek(f, off, SEEK_SET);
    }

    n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    return crc32_buf(buf, n);
}

static void save_state(int iter, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "iter=%d\nseed=%012llx\ncrc=%08x\n",
            iter, (unsigned long long)VARIATION_SEED, (unsigned int)crc);
    fclose(f);
}

static int load_state_iter(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    int it = 0;

    if (!f)
        return 0;
    if (fscanf(f, "iter=%d", &it) != 1)
        it = 0;
    fclose(f);
    return it;
}

/* Downloads only the manifest into a temp file, reads its version, then deletes it. */
static int check_firmware_manifest(void)
{
    char body[BUF_SZ];
    const char *p;
    FILE *f;
    int n;

    n = http_get("172.50.0.2", "/fw/manifest.json", body, sizeof body);
    if (n <= 0)
        return -1;

    f = fopen(MANIFEST_TMP, "w");
    if (f) {
        fwrite(body, 1, strlen(body), f);
        fclose(f);
    }

    p = strstr(body, "\"version\"");
    if (p) {
        p = strchr(p, ':');
        if (p) {
            p++;
            while (*p == ' ' || *p == '"')
                p++;
            if (strncmp(p, FW_VERSION, strlen(FW_VERSION)) == 0)
                append_log("manifest,up_to_date\n");
            else
                append_log("manifest,update_available\n");
        }
    }

    remove(MANIFEST_TMP);
    return 0;
}

int main(void)
{
    double start = now_sec();
    uint64_t rng = mix64(VARIATION_SEED) ^ (uint64_t)time(NULL);
    unsigned int device_tag = (unsigned int)(mix64(VARIATION_SEED) & 0xFFFFFFFFu);
    int udp_port = 9000 + (int)(VARIATION_SEED % 100);
    int iter = load_state_iter();
    double readings[READINGS_N];
    double smoothed[READINGS_N];
    double cpu_median;
    stats_t st;
    uint32_t crc, readback;
    char line[256];
    struct sockaddr_in sa;
    size_t i;
    int fd;

    if (rng == 0)
        rng = 1;

    while (now_sec() - start < RUN_SECONDS) {
        iter++;

        /* Synthetic sensor readings and CPU work */
        for (i = 0; i < READINGS_N; i++) {
            uint64_t r = xorshift64(&rng);
            readings[i] = 20.0 + (double)(r % 10000) / 1000.0;
        }
        cpu_median = cpu_filter_median(readings, READINGS_N, smoothed);
        st = compute_stats(smoothed, READINGS_N);
        crc = crc32_buf((const unsigned char *)smoothed, sizeof smoothed);

        /* Disk: rotate, append, read back, persist state */
        if (iter % 10 == 0)
            remove(LOG_BACKUP_PATH);
        rotate_log_if_needed();
        snprintf(line, sizeof line, "%08X,%d,%.3f,%.4f,%.3f,%08x\n",
                 device_tag, iter, st.mean, st.var, cpu_median, (unsigned int)crc);
        append_log(line);
        readback = readback_log_crc();
        save_state(iter, readback);

        /* Internal: UDP telemetry, TCP connection attempt, HTTP status request */
        for (i = 0; i < N_INTERNAL; i++) {
            if (now_sec() - start >= RUN_SECONDS)
                break;

            if (resolve_ipv4(internal_hosts[i], "0", &sa) == 0) {
                sa.sin_port = htons((unsigned short)udp_port);
                snprintf(line, sizeof line,
                         "{\"dev\":\"%08X\",\"iter\":%d,\"mean\":%.3f}",
                         device_tag, iter, st.mean);
                udp_send(&sa, line, strlen(line));

                sa.sin_port = htons(80);
                fd = tcp_connect_timeout(&sa, NET_TIMEOUT_SEC);
                if (fd >= 0)
                    close(fd);
            }

            if (i != 1)
                http_get(internal_hosts[i], "/status", NULL, 0);
        }

        /* External: DNS lookup followed by HTTP GET on port 80 */
        for (i = 0; i < N_EXTERNAL; i++) {
            if (now_sec() - start >= RUN_SECONDS)
                break;

            if (resolve_ipv4(external_hosts[i], "80", &sa) == 0)
                http_get(external_hosts[i], "/", NULL, 0);
        }

        /* Firmware manifest check, roughly every sixth iteration */
        if (iter % 6 == 0 && now_sec() - start < RUN_SECONDS)
            check_firmware_manifest();

        /* Sleep between iterations, never past the run window */
        {
            double remain = RUN_SECONDS - (now_sec() - start);
            double nap = (remain < LOOP_SLEEP_SEC) ? remain : LOOP_SLEEP_SEC;

            if (nap > 0) {
                struct timespec ts;
                ts.tv_sec = (time_t)nap;
                ts.tv_nsec = (long)((nap - (double)ts.tv_sec) * 1e9);
                nanosleep(&ts, NULL);
            }
        }
    }

    return 0;
}
