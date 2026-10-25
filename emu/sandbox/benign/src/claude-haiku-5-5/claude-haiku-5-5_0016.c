#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define WORK_DIR        "/tmp/iot_sim"
#define LOG_FILE        WORK_DIR "/telemetry.log"
#define READINGS_FILE   WORK_DIR "/readings.csv"
#define STATE_FILE      WORK_DIR "/state.dat"
#define RUN_SECONDS     120
#define LOOP_SLEEP_SEC  5
#define NET_TIMEOUT_SEC 2
#define MAX_LOG_BYTES   (32 * 1024)
#define MAX_LOG_AGE_SEC 3600
#define SAMPLES         32
#define RNG_SEED        0x1ea18dbbu

static uint32_t rng_state = RNG_SEED;

static uint32_t rng_next(void)
{
    /* xorshift32 */
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= buf[i];
        for (k = 0; k < 8; k++) {
            if (crc & 1u)
                crc = (crc >> 1) ^ 0xEDB88320u;
            else
                crc >>= 1;
        }
    }
    return ~crc;
}

static void ensure_work_dir(void)
{
    if (mkdir(WORK_DIR, 0755) < 0 && errno != EEXIST) {
        /* Not fatal: later file operations will simply fail quietly. */
    }
}

static void append_text(const char *path, const char *text)
{
    FILE *fp = fopen(path, "a");
    if (!fp)
        return;
    fputs(text, fp);
    fclose(fp);
}

static long file_size(const char *path)
{
    struct stat st;
    if (stat(path, &st) < 0)
        return -1;
    return (long)st.st_size;
}

/* Rotate the log by size, and remove rotated copies that are too old. */
static void rotate_logs(const char *path)
{
    char rotated[256];
    struct stat st;
    time_t now = time(NULL);

    snprintf(rotated, sizeof(rotated), "%s.1", path);

    if (file_size(path) > MAX_LOG_BYTES) {
        rename(path, rotated);
    }

    if (stat(rotated, &st) == 0 && (now - st.st_mtime) > MAX_LOG_AGE_SEC) {
        remove(rotated);
    }
}

/* Remove stale readings files in the work directory (never outside /tmp/iot_sim). */
static void prune_old_files(void)
{
    DIR *dir = opendir(WORK_DIR);
    struct dirent *de;
    struct stat st;
    char full[512];
    time_t now = time(NULL);

    if (!dir)
        return;

    while ((de = readdir(dir)) != NULL) {
        if (de->d_name[0] == '.')
            continue;
        snprintf(full, sizeof(full), "%s/%s", WORK_DIR, de->d_name);
        if (stat(full, &st) == 0 && S_ISREG(st.st_mode) &&
            (now - st.st_mtime) > (MAX_LOG_AGE_SEC * 4)) {
            remove(full);
        }
    }
    closedir(dir);
}

/* Non-blocking connect with a bounded wait. Returns a connected socket or -1. */
static int connect_with_timeout(const struct sockaddr *sa, socklen_t len, int secs)
{
    int fd, flags, ok = 0, err = 0, sel;
    fd_set wset;
    struct timeval tv;
    socklen_t elen = sizeof(err);

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, sa, len) == 0) {
        ok = 1;
    } else if (errno == EINPROGRESS) {
        FD_ZERO(&wset);
        FD_SET(fd, &wset);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        sel = select(fd + 1, NULL, &wset, NULL, &tv);
        if (sel > 0 && getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) == 0 && err == 0)
            ok = 1;
    }

    if (!ok) {
        close(fd);
        return -1;
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

static int tcp_connect_host(const char *host, const char *port)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        fd = connect_with_timeout(ai->ai_addr, ai->ai_addrlen, NET_TIMEOUT_SEC);
        if (fd >= 0)
            break;
    }
    freeaddrinfo(res);
    return fd;
}

static int udp_telemetry(const char *host, uint16_t port, const char *payload)
{
    struct addrinfo hints, *res = NULL;
    char portstr[8];
    int fd, ok = -1;

    snprintf(portstr, sizeof(portstr), "%u", (unsigned)port);
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;

    if (getaddrinfo(host, portstr, &hints, &res) != 0)
        return -1;

    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0) {
        if (sendto(fd, payload, strlen(payload), 0, res->ai_addr, res->ai_addrlen) >= 0)
            ok = 0;
        close(fd);
    }
    freeaddrinfo(res);
    return ok;
}

static int tcp_attempt(const char *host, const char *port)
{
    int fd = tcp_connect_host(host, port);
    if (fd < 0)
        return -1;
    close(fd);
    return 0;
}

/* Simple HTTP/1.0 GET. Returns HTTP status code, or -1 on failure. */
static int http_get(const char *host, const char *path)
{
    char req[512];
    char buf[1024];
    int fd, status = -1;
    ssize_t n, total = 0;
    fd_set rset;
    struct timeval tv;
    int tries;

    fd = tcp_connect_host(host, "80");
    if (fd < 0)
        return -1;

    snprintf(req, sizeof(req),
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
             path, host);

    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    for (tries = 0; tries < 4 && total < (ssize_t)sizeof(buf) - 1; tries++) {
        FD_ZERO(&rset);
        FD_SET(fd, &rset);
        tv.tv_sec = NET_TIMEOUT_SEC;
        tv.tv_usec = 0;
        if (select(fd + 1, &rset, NULL, NULL, &tv) <= 0)
            break;
        n = recv(fd, buf + total, sizeof(buf) - 1 - (size_t)total, 0);
        if (n <= 0)
            break;
        total += n;
    }
    buf[total] = '\0';
    close(fd);

    if (total >= 12 && strncmp(buf, "HTTP/1.", 7) == 0)
        status = atoi(buf + 9);

    return status;
}

/* Generate simulated sensor readings and return their mean and variance (scaled x1000). */
static void simulate_readings(int32_t *mean_milli, int64_t *var_milli, char *csv, size_t csvlen)
{
    int i;
    int64_t sum = 0, sumsq = 0;
    int32_t values[SAMPLES];
    size_t off = 0;

    for (i = 0; i < SAMPLES; i++) {
        values[i] = (int32_t)(rng_next() % 1000) - 500; /* -500..499 */
        sum += values[i];
        sumsq += (int64_t)values[i] * values[i];
    }

    *mean_milli = (int32_t)((sum * 1000) / SAMPLES);
    *var_milli = ((sumsq * 1000) / SAMPLES) - ((int64_t)(*mean_milli) * (*mean_milli)) / 1000;

    for (i = 0; i < SAMPLES && off + 16 < csvlen; i++) {
        off += (size_t)snprintf(csv + off, csvlen - off, "%d,", values[i]);
    }
    if (off < csvlen)
        csv[off] = '\n', csv[off + 1] = '\0';
}

static void save_state(unsigned long iteration, uint32_t checksum)
{
    FILE *fp = fopen(STATE_FILE, "w");
    if (!fp)
        return;
    fprintf(fp, "iteration=%lu\nchecksum=%08lx\nrng=%08lx\n",
            iteration, (unsigned long)checksum, (unsigned long)rng_state);
    fclose(fp);
}

static unsigned long load_state_iteration(void)
{
    FILE *fp = fopen(STATE_FILE, "r");
    char line[64];
    unsigned long it = 0;

    if (!fp)
        return 0;
    while (fgets(line, sizeof(line), fp)) {
        if (strncmp(line, "iteration=", 10) == 0)
            it = strtoul(line + 10, NULL, 10);
    }
    fclose(fp);
    return it;
}

int main(void)
{
    time_t start = time(NULL);
    unsigned long iteration;
    unsigned long resumed;
    char csv[256];
    char logline[384];
    char payload[128];
    char readback[256];
    int32_t mean_milli;
    int64_t var_milli;
    uint32_t crc;
    FILE *fp;
    int status;

    static const char *internal_ips[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
    static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
    size_t i;

    rng_state = RNG_SEED;
    ensure_work_dir();
    resumed = load_state_iteration();
    iteration = resumed;

    while ((time(NULL) - start) < RUN_SECONDS) {
        iteration++;

        /* CPU work: sensor statistics and checksums. */
        simulate_readings(&mean_milli, &var_milli, csv, sizeof(csv));
        crc = crc32_buf((const unsigned char *)csv, strlen(csv));

        /* Disk: append readings, then read back the last line to verify. */
        append_text(READINGS_FILE, csv);
        fp = fopen(READINGS_FILE, "r");
        if (fp) {
            char *last = NULL;
            while (fgets(readback, sizeof(readback), fp))
                last = strdup(readback);
            fclose(fp);
            free(last);
        }

        snprintf(logline, sizeof(logline),
                 "[%ld] iter=%lu mean=%ld.%03ld var=%lld crc=%08lx\n",
                 (long)time(NULL), iteration,
                 (long)(mean_milli / 1000), (long)labs(mean_milli % 1000),
                 (long long)var_milli, (unsigned long)crc);
        append_text(LOG_FILE, logline);
        rotate_logs(LOG_FILE);

        if (iteration % 10 == 0)
            prune_old_files();

        /* Network: UDP telemetry and TCP connection attempts to internal devices. */
        for (i = 0; i < sizeof(internal_ips) / sizeof(internal_ips[0]); i++) {
            snprintf(payload, sizeof(payload), "telemetry iter=%lu mean=%ld node=%zu",
                     iteration, (long)mean_milli, i);
            (void)udp_telemetry(internal_ips[i], 9999, payload);
            (void)tcp_attempt(internal_ips[i], "80");
            status = http_get(internal_ips[i], "/status");
            if (status > 0) {
                snprintf(logline, sizeof(logline), "internal %s status=%d\n",
                         internal_ips[i], status);
                append_text(LOG_FILE, logline);
            }
        }

        /* Network: DNS resolution and HTTP GET to external hosts. */
        for (i = 0; i < sizeof(external_hosts) / sizeof(external_hosts[0]); i++) {
            status = http_get(external_hosts[i], "/");
            if (status > 0) {
                snprintf(logline, sizeof(logline), "external %s status=%d\n",
                         external_hosts[i], status);
                append_text(LOG_FILE, logline);
            }
        }

        save_state(iteration, crc);

        {
            time_t elapsed = time(NULL) - start;
            long remaining = RUN_SECONDS - (long)elapsed;
            if (remaining > 0) {
                struct timespec ts;
                ts.tv_sec = remaining < LOOP_SLEEP_SEC ? remaining : LOOP_SLEEP_SEC;
                ts.tv_nsec = 0;
                nanosleep(&ts, NULL);
            }
        }
    }

    return 0;
}
