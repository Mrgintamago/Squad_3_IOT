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

#define RUN_SECONDS          120
#define LOOP_SLEEP_SEC       5
#define NET_TIMEOUT_SEC      2
#define TELEMETRY_UDP_PORT   9000
#define READINGS_PER_RUN     32
#define SEED                 0x7dc153169d0cULL

#define DATA_DIR             "/tmp/telemetry"
#define LOG_FILE             DATA_DIR "/device.log"
#define LOG_ROTATED          DATA_DIR "/device.log.1"
#define READINGS_FILE        DATA_DIR "/readings.csv"
#define READINGS_ROTATED     DATA_DIR "/readings.csv.1"
#define STATE_FILE           DATA_DIR "/state.dat"
#define LOG_MAX_BYTES        4096L
#define READINGS_MAX_BYTES   8192L
#define ROTATED_MAX_AGE_SEC  60L

static const char *internal_hosts[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};

static uint64_t rng_state = SEED;

static uint64_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static uint16_t crc16_update(uint16_t crc, const unsigned char *data, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (int b = 0; b < 8; b++)
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    }
    return crc;
}

static void ensure_dir(void)
{
    mkdir(DATA_DIR, 0700); /* EEXIST is fine */
}

static void log_msg(const char *fmt, ...)
{
    FILE *f = fopen(LOG_FILE, "a");
    if (!f)
        return;
    fprintf(f, "[%ld] ", (long)time(NULL));
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static void rotate_if_big(const char *path, const char *rotated, long max_bytes)
{
    struct stat st;
    if (stat(path, &st) == 0 && (long)st.st_size > max_bytes)
        rename(path, rotated);
}

static void expire_rotated(const char *path, long max_age)
{
    struct stat st;
    if (stat(path, &st) == 0 && (long)(time(NULL) - st.st_mtime) > max_age)
        remove(path);
}

static void rotate_logs(void)
{
    rotate_if_big(LOG_FILE, LOG_ROTATED, LOG_MAX_BYTES);
    expire_rotated(LOG_ROTATED, ROTATED_MAX_AGE_SEC);
    rotate_if_big(READINGS_FILE, READINGS_ROTATED, READINGS_MAX_BYTES);
    expire_rotated(READINGS_ROTATED, ROTATED_MAX_AGE_SEC);
}

static long load_state(void)
{
    long v = 0;
    FILE *f = fopen(STATE_FILE, "r");
    if (f) {
        if (fscanf(f, "%ld", &v) != 1)
            v = 0;
        fclose(f);
    }
    return v;
}

static void save_state(long v)
{
    FILE *f = fopen(STATE_FILE, "w");
    if (f) {
        fprintf(f, "%ld\n", v);
        fclose(f);
    }
}

/* Append simulated readings, read the file back, and compute mean, variance and CRC. */
static int sensor_batch(double *avg, double *var, uint16_t *crc)
{
    FILE *f = fopen(READINGS_FILE, "a");
    if (f) {
        for (int i = 0; i < READINGS_PER_RUN; i++)
            fprintf(f, "%.2f\n", 20.0 + (double)(rng_next() % 1000) / 100.0);
        fclose(f);
    }

    *avg = 0.0;
    *var = 0.0;
    *crc = 0xFFFF;

    f = fopen(READINGS_FILE, "r");
    if (!f)
        return 0;

    char line[64];
    double sum = 0.0, sumsq = 0.0;
    long n = 0;
    while (fgets(line, sizeof line, f)) {
        double v;
        *crc = crc16_update(*crc, (const unsigned char *)line, strlen(line));
        if (sscanf(line, "%lf", &v) != 1)
            continue;
        sum += v;
        sumsq += v * v;
        n++;
    }
    fclose(f);

    if (n > 0) {
        *avg = sum / (double)n;
        *var = sumsq / (double)n - (*avg) * (*avg);
        if (*var < 0.0)
            *var = 0.0;
    }
    return (int)n;
}

static int make_addr(const char *ip, unsigned short port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static void udp_telemetry(const char *ip, double avg, long seq)
{
    struct sockaddr_in sa;
    if (make_addr(ip, TELEMETRY_UDP_PORT, &sa) != 0)
        return;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    char msg[96];
    int n = snprintf(msg, sizeof msg, "TLM seq=%ld avg=%.2f\n", seq, avg);
    if (n > 0)
        sendto(fd, msg, (size_t)n, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/* Non-blocking connect bounded by 'secs'. Returns a blocking socket fd or -1. */
static int connect_with_timeout(const struct sockaddr_in *sa, int secs)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, (const struct sockaddr *)sa, sizeof *sa);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wset;
        FD_ZERO(&wset);
        FD_SET(fd, &wset);
        struct timeval tv = {secs, 0};
        if (select(fd + 1, NULL, &wset, NULL, &tv) > 0) {
            int err = 0;
            socklen_t len = sizeof err;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }

    if (rc < 0) {
        close(fd);
        return -1;
    }

    fcntl(fd, F_SETFL, flags);
    struct timeval itv = {secs, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &itv, sizeof itv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &itv, sizeof itv);
    return fd;
}

static int tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    if (make_addr(ip, port, &sa) != 0)
        return -1;
    int fd = connect_with_timeout(&sa, NET_TIMEOUT_SEC);
    if (fd < 0)
        return -1;
    close(fd);
    return 0;
}

static int http_get(const struct sockaddr_in *sa, const char *host)
{
    int fd = connect_with_timeout(sa, NET_TIMEOUT_SEC);
    if (fd < 0)
        return -1;

    char req[256];
    int n = snprintf(req, sizeof req,
                     "GET / HTTP/1.1\r\nHost: %s\r\nUser-Agent: telemetry-agent/1.0\r\n"
                     "Connection: close\r\n\r\n",
                     host);
    if (n > 0)
        send(fd, req, (size_t)n, MSG_NOSIGNAL);

    char buf[512];
    ssize_t got;
    long total = 0;
    while ((got = recv(fd, buf, sizeof buf, 0)) > 0 && total < 4096)
        total += (long)got;

    close(fd);
    return total > 0 ? 0 : -1;
}

static int resolve_and_get(const char *host)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res)
        return -1;

    int rc = -1;
    if (res->ai_addrlen >= sizeof(struct sockaddr_in))
        rc = http_get((const struct sockaddr_in *)res->ai_addr, host);
    freeaddrinfo(res);
    return rc;
}

int main(void)
{
    ensure_dir();

    time_t start = time(NULL);
    long iter = load_state();
    log_msg("start iter=%ld", iter);

    for (;;) {
        long elapsed = (long)(time(NULL) - start);
        if (elapsed >= RUN_SECONDS)
            break;

        iter++;
        rotate_logs();

        double avg, var;
        uint16_t crc;
        int samples = sensor_batch(&avg, &var, &crc);

        int internal_ok = 0;
        size_t n_internal = sizeof internal_hosts / sizeof internal_hosts[0];
        for (size_t i = 0; i < n_internal; i++) {
            const char *ip = internal_hosts[i];
            udp_telemetry(ip, avg, iter);
            if (tcp_probe(ip, 80) == 0)
                internal_ok++;

            struct sockaddr_in sa;
            if (make_addr(ip, 80, &sa) == 0 && http_get(&sa, ip) == 0)
                internal_ok++;
        }

        int external_ok = 0;
        size_t n_external = sizeof external_hosts / sizeof external_hosts[0];
        for (size_t i = 0; i < n_external; i++) {
            if (resolve_and_get(external_hosts[i]) == 0)
                external_ok++;
        }

        log_msg("iter=%ld samples=%d avg=%.2f var=%.4f crc=%04x internal_ok=%d external_ok=%d",
                iter, samples, avg, var, (unsigned)crc, internal_ok, external_ok);
        save_state(iter);

        long remaining = RUN_SECONDS - (long)(time(NULL) - start);
        if (remaining <= 0)
            break;
        sleep((unsigned)(remaining < LOOP_SLEEP_SEC ? remaining : LOOP_SLEEP_SEC));
    }

    save_state(iter);
    log_msg("done iter=%ld", iter);
    return 0;
}
