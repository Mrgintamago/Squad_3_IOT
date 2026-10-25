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
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS      120
#define LOOP_SLEEP_SEC   5
#define NET_TIMEOUT_SEC  2
#define SAMPLES          64
#define LOG_MAX_BYTES    4096
#define READINGS_MAX     200
#define SEED             0xc0b9ed3aU

#define TELE_DIR         "/tmp/telemetry"
#define LOG_PATH         "/tmp/telemetry/device.log"
#define LOG_ROTATED      "/tmp/telemetry/device.log.1"
#define READINGS_PATH    "/tmp/telemetry/readings.csv"
#define READINGS_ROTATED "/tmp/telemetry/readings.csv.1"
#define STATE_PATH       "/tmp/telemetry/state.dat"
#define STATE_TMP        "/tmp/telemetry/state.tmp"
#define SYNC_BLOB        "/tmp/telemetry/sync.blob"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

/* ---------- logging and files ---------- */

static void log_write(const char *msg)
{
    char line[512];
    char ts[32];
    time_t now = time(NULL);
    struct tm tmv;
    int fd;

    gmtime_r(&now, &tmv);
    strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%SZ", &tmv);
    snprintf(line, sizeof line, "%s %s\n", ts, msg);

    fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0)
        return;
    (void)write(fd, line, strlen(line));
    close(fd);
}

static void rotate_file_if_large(const char *path, const char *rotated, long limit)
{
    struct stat st;

    if (stat(path, &st) != 0 || st.st_size < limit)
        return;
    unlink(rotated);
    rename(path, rotated);
}

static int count_lines(const char *path)
{
    FILE *f = fopen(path, "r");
    int c, lines = 0;

    if (!f)
        return 0;
    while ((c = fgetc(f)) != EOF)
        if (c == '\n')
            lines++;
    fclose(f);
    return lines;
}

static void load_state(unsigned int *iter, unsigned int *crc)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned int i = 0, c = 0;

    if (!f)
        return;
    if (fscanf(f, "iter=%u crc=%x", &i, &c) == 2) {
        *iter = i;
        *crc = c;
    }
    fclose(f);
}

static void save_state(unsigned int iter, unsigned int crc)
{
    FILE *f = fopen(STATE_TMP, "w");

    if (!f)
        return;
    fprintf(f, "iter=%u crc=%08x\n", iter, crc);
    fclose(f);
    rename(STATE_TMP, STATE_PATH);
}

/* ---------- CPU work: sampling, statistics, checksum ---------- */

static uint32_t crc32_bytes(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void simulate_readings(double *v, int n)
{
    int i;

    for (i = 0; i < n; i++)
        v[i] = 21.0 + (double)(rand() % 1500) / 100.0;
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;

    return (x > y) - (x < y);
}

static void compute_stats(const double *v, int n, double *mean, double *var, double *median)
{
    double sum = 0.0, sq = 0.0;
    double tmp[SAMPLES];
    int i;

    for (i = 0; i < n; i++)
        sum += v[i];
    *mean = sum / n;

    for (i = 0; i < n; i++)
        sq += (v[i] - *mean) * (v[i] - *mean);
    *var = sq / n;

    memcpy(tmp, v, sizeof(double) * n);
    qsort(tmp, n, sizeof(double), cmp_double);
    *median = tmp[n / 2];
}

/* Writes data to a file, reads it back and checks the checksum. */
static int write_and_verify(const char *path, const char *data, size_t len)
{
    FILE *f;
    unsigned char *buf;
    size_t got;
    int ok;

    f = fopen(path, "wb");
    if (!f)
        return -1;
    if (fwrite(data, 1, len, f) != len) {
        fclose(f);
        return -1;
    }
    fclose(f);

    buf = malloc(len);
    if (!buf)
        return -1;
    f = fopen(path, "rb");
    if (!f) {
        free(buf);
        return -1;
    }
    got = fread(buf, 1, len, f);
    fclose(f);

    ok = (got == len) &&
         (crc32_bytes(buf, len) == crc32_bytes((const unsigned char *)data, len));
    free(buf);
    return ok ? 0 : -1;
}

/* ---------- networking helpers (short timeouts, no blocking forever) ---------- */

static int make_inet(struct sockaddr_in *sa, const char *ip, unsigned short port)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static void set_io_timeout(int fd, int secs)
{
    struct timeval tv;

    tv.tv_sec = secs;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_with_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0)
        return -1;
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t el = sizeof err;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 1) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = (err == 0) ? 0 : -1;
        } else {
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

static void send_udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    int fd;

    if (make_inet(&sa, ip, 5140) != 0)
        return;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static int tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    int fd, rc;

    if (make_inet(&sa, ip, port) != 0)
        return -1;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_io_timeout(fd, NET_TIMEOUT_SEC);
    rc = connect_with_timeout(fd, (struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_SEC);
    close(fd);
    return rc;
}

/* Connects, sends a simple HTTP/1.0 GET and reads a bounded response. */
static long http_get(const struct sockaddr *sa, socklen_t salen, const char *host, const char *path)
{
    char req[256], buf[1024];
    long total = 0;
    int fd;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_io_timeout(fd, NET_TIMEOUT_SEC);

    if (connect_with_timeout(fd, sa, salen, NET_TIMEOUT_SEC) != 0) {
        close(fd);
        return -1;
    }

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: telemetry-agent/1.0\r\nConnection: close\r\n\r\n",
             path, host);
    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    for (;;) {
        ssize_t n = recv(fd, buf, sizeof buf, 0);
        if (n <= 0)
            break;
        total += (long)n;
        if (total > 64 * 1024)
            break;
    }

    close(fd);
    return total;
}

/* DNS lookup (resolver applies its own timeouts from resolv.conf), then HTTP GET on port 80. */
static long resolve_and_get(const char *host)
{
    struct addrinfo hints, *res = NULL, *p;
    long got = -1;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;

    for (p = res; p != NULL && got < 0; p = p->ai_next)
        got = http_get(p->ai_addr, p->ai_addrlen, host, "/");

    freeaddrinfo(res);
    return got;
}

/* ---------- one agent iteration ---------- */

static void network_round(unsigned int iter, const char *summary)
{
    char payload[256];
    char msg[256];
    struct sockaddr_in sa;
    size_t i;
    long n;

    snprintf(payload, sizeof payload, "telemetry iter=%u %s", iter, summary);

    for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
        const char *ip = internal_hosts[i];
        int rc;

        send_udp_telemetry(ip, payload);

        rc = tcp_probe(ip, 8080);
        snprintf(msg, sizeof msg, "tcp probe host=%s rc=%d", ip, rc);
        log_write(msg);

        if (make_inet(&sa, ip, 80) == 0) {
            n = http_get((struct sockaddr *)&sa, sizeof sa, ip, "/status");
            snprintf(msg, sizeof msg, "http internal host=%s bytes=%ld", ip, n);
            log_write(msg);
        }
    }

    for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
        n = resolve_and_get(external_hosts[i]);
        snprintf(msg, sizeof msg, "http external host=%s bytes=%ld", external_hosts[i], n);
        log_write(msg);
    }
}

int main(void)
{
    unsigned int iter = 0, prev_crc = 0;
    double readings[SAMPLES];
    double mean, var, median;
    char line[256], summary[128], msg[256];
    char csv[512];
    uint32_t crc;
    time_t start;
    int lines;

    signal(SIGPIPE, SIG_IGN);
    srand(SEED);
    mkdir(TELE_DIR, 0755); /* EEXIST is expected on later runs */

    load_state(&iter, &prev_crc);
    log_write("telemetry agent started");
    start = time(NULL);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        unsigned int elapsed, left, nap;

        iter++;

        /* sample and compute statistics */
        simulate_readings(readings, SAMPLES);
        compute_stats(readings, SAMPLES, &mean, &var, &median);

        snprintf(csv, sizeof csv, "%u,%.3f,%.3f,%.3f\n", iter, mean, var, median);
        crc = crc32_bytes((const unsigned char *)csv, strlen(csv));

        /* append to readings file, verify by reading back */
        {
            FILE *f = fopen(READINGS_PATH, "a");
            if (f) {
                fputs(csv, f);
                fclose(f);
            }
        }
        lines = count_lines(READINGS_PATH);
        if (lines > READINGS_MAX) {
            unlink(READINGS_ROTATED);
            rename(READINGS_PATH, READINGS_ROTATED);
        }

        /* sync blob: write, verify, then remove */
        snprintf(summary, sizeof summary, "mean=%.3f var=%.3f median=%.3f crc=%08x",
                 mean, var, median, crc);
        if (write_and_verify(SYNC_BLOB, csv, strlen(csv)) == 0) {
            snprintf(msg, sizeof msg, "sync blob verified %s", summary);
        } else {
            snprintf(msg, sizeof msg, "sync blob verify failed");
        }
        log_write(msg);
        unlink(SYNC_BLOB);

        snprintf(line, sizeof line, "iteration %u %s prev_crc=%08x", iter, summary, prev_crc);
        log_write(line);

        save_state(iter, crc);
        prev_crc = crc;

        /* network activity every third iteration */
        if (iter % 3 == 0)
            network_round(iter, summary);

        rotate_file_if_large(LOG_PATH, LOG_ROTATED, LOG_MAX_BYTES);

        /* sleep without overshooting the total run time */
        elapsed = (unsigned int)difftime(time(NULL), start);
        if (elapsed >= RUN_SECONDS)
            break;
        left = RUN_SECONDS - elapsed;
        nap = left < LOOP_SLEEP_SEC ? left : LOOP_SLEEP_SEC;
        sleep(nap);
    }

    log_write("telemetry agent stopping");
    return 0;
}
