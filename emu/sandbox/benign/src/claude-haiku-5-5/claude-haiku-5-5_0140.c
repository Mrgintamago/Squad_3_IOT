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
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    2
#define NET_TIMEOUT_SEC   1
#define DEVICE_SEED       0xdc50bf38391bULL
#define DATA_DIR          "/tmp/iot_telemetry"
#define LOG_PATH          DATA_DIR "/readings.log"
#define LOG_ROTATED       DATA_DIR "/readings.log.1"
#define STATE_PATH        DATA_DIR "/state.dat"
#define LOG_ROTATE_BYTES  4096
#define WINDOW_SIZE       16
#define TELEMETRY_PORT    9000
#define TCP_PROBE_PORT    8080
#define HTTP_PORT         80

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
static const size_t n_internal = sizeof internal_hosts / sizeof internal_hosts[0];
static const size_t n_external = sizeof external_hosts / sizeof external_hosts[0];

static uint64_t rng_state = DEVICE_SEED;

static uint64_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static double rng_unit(void)
{
    return (double)(rng_next() % 10000u) / 10000.0;
}

typedef struct {
    double temp;
    double hum;
} reading_t;

/* Simulated sensors: temperature 18..30 C, humidity 35..75 % */
static reading_t read_sensors(void)
{
    reading_t r;
    r.temp = 18.0 + rng_unit() * 12.0;
    r.hum = 35.0 + rng_unit() * 40.0;
    return r;
}

static uint32_t crc32_update(const unsigned char *buf, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int k = 0; k < 8; k++) {
            if (crc & 1u)
                crc = (crc >> 1) ^ 0xEDB88320u;
            else
                crc >>= 1;
        }
    }
    return ~crc;
}

static void window_stats(const double *v, int n, double *mean, double *var)
{
    double sum = 0.0, sq = 0.0;
    for (int i = 0; i < n; i++)
        sum += v[i];
    *mean = sum / n;
    for (int i = 0; i < n; i++)
        sq += (v[i] - *mean) * (v[i] - *mean);
    *var = sq / n;
}

/* ---------- filesystem helpers (all paths under /tmp/iot_telemetry) ---------- */

static void ensure_dir(void)
{
    if (mkdir(DATA_DIR, 0700) < 0 && errno != EEXIST)
        return; /* not fatal: later file operations simply fail quietly */
}

static void append_log(const char *line)
{
    FILE *fp = fopen(LOG_PATH, "a");
    if (!fp)
        return;
    fputs(line, fp);
    fclose(fp);
}

static long file_size(const char *path)
{
    struct stat st;
    if (stat(path, &st) < 0)
        return -1;
    return (long)st.st_size;
}

static void rotate_if_needed(void)
{
    if (file_size(LOG_PATH) > LOG_ROTATE_BYTES) {
        unlink(LOG_ROTATED);
        rename(LOG_PATH, LOG_ROTATED);
    }
}

/* Read the log back and return the number of lines and a CRC of its contents */
static int read_back(unsigned long *crc_out)
{
    FILE *fp = fopen(LOG_PATH, "r");
    char buf[256];
    int lines = 0;
    uint32_t crc = 0;

    if (!fp)
        return -1;
    while (fgets(buf, sizeof buf, fp)) {
        lines++;
        crc ^= crc32_update((const unsigned char *)buf, strlen(buf));
    }
    fclose(fp);
    *crc_out = crc;
    return lines;
}

static void save_state(unsigned seq, unsigned long crc)
{
    FILE *fp = fopen(STATE_PATH, "w");
    if (!fp)
        return;
    fprintf(fp, "seq=%u crc=%08lx\n", seq, crc);
    fclose(fp);
}

static unsigned load_state(void)
{
    FILE *fp = fopen(STATE_PATH, "r");
    unsigned seq = 0;
    if (!fp)
        return 0;
    if (fscanf(fp, "seq=%u", &seq) != 1)
        seq = 0;
    fclose(fp);
    return seq;
}

/* ---------- network helpers (short timeouts, failures are silent) ---------- */

static int connect_timeout(const struct sockaddr *sa, socklen_t len, int type)
{
    int flags;
    int rc;
    int err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;
    struct timeval io;
    int fd = socket(sa->sa_family, type, 0);

    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = NET_TIMEOUT_SEC;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    io.tv_sec = NET_TIMEOUT_SEC;
    io.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
    return fd;
}

static void udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sin;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;
    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sin.sin_addr) == 1)
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sin, sizeof sin);
    close(fd);
}

static void tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sin;
    int fd;

    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sin.sin_addr) != 1)
        return;
    fd = connect_timeout((struct sockaddr *)&sin, sizeof sin, SOCK_STREAM);
    if (fd >= 0)
        close(fd);
}

/* Send a simple HTTP/1.0 GET over an already connected socket */
static void http_get_on(int fd, const char *host)
{
    char req[256];
    char resp[128];
    ssize_t n;

    snprintf(req, sizeof req,
             "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
             "Connection: close\r\n\r\n", host);
    if (send(fd, req, strlen(req), 0) < 0)
        return;
    n = recv(fd, resp, sizeof resp - 1, 0);
    if (n > 0) {
        resp[n] = '\0';
        /* Keep only the status line for the log; ignore the rest */
        char *eol = strpbrk(resp, "\r\n");
        if (eol)
            *eol = '\0';
    }
}

static void http_get_ip(const char *ip, int port)
{
    struct sockaddr_in sin;
    int fd;

    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sin.sin_addr) != 1)
        return;
    fd = connect_timeout((struct sockaddr *)&sin, sizeof sin, SOCK_STREAM);
    if (fd < 0)
        return;
    http_get_on(fd, ip);
    close(fd);
}

static void http_get_name(const char *name)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    int fd;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(name, "80", &hints, &res) != 0 || !res)
        return;
    fd = connect_timeout(res->ai_addr, res->ai_addrlen, SOCK_STREAM);
    if (fd >= 0) {
        http_get_on(fd, name);
        close(fd);
    }
    freeaddrinfo(res);
}

static void sleep_seconds(int sec)
{
    struct timespec ts;
    ts.tv_sec = sec;
    ts.tv_nsec = 0;
    nanosleep(&ts, NULL);
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    unsigned seq;
    double window[WINDOW_SIZE];
    int wcount = 0;
    int wpos = 0;
    unsigned iter = 0;

    ensure_dir();
    seq = load_state();

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        reading_t r = read_sensors();
        double mean, var;
        char payload[192];
        char line[256];
        uint32_t crc;
        int plen;

        window[wpos] = r.temp;
        wpos = (wpos + 1) % WINDOW_SIZE;
        if (wcount < WINDOW_SIZE)
            wcount++;
        window_stats(window, wcount, &mean, &var);

        plen = snprintf(payload, sizeof payload,
                        "dev=%013llx seq=%u t=%.2f h=%.2f tmean=%.2f tvar=%.4f",
                        (unsigned long long)DEVICE_SEED, seq, r.temp, r.hum, mean, var);
        crc = crc32_update((const unsigned char *)payload, (size_t)plen);
        snprintf(line, sizeof line, "%s crc=%08x\n", payload, crc);
        append_log(line);

        /* Internal endpoints: UDP telemetry, TCP probe, HTTP GET */
        for (size_t i = 0; i < n_internal; i++) {
            udp_telemetry(internal_hosts[i], payload);
            tcp_probe(internal_hosts[i], TCP_PROBE_PORT);
            http_get_ip(internal_hosts[i], HTTP_PORT);
        }

        /* External hosts: DNS resolution then HTTP GET, every third iteration */
        if (iter % 3 == 0) {
            for (size_t i = 0; i < n_external; i++)
                http_get_name(external_hosts[i]);
        }

        /* Read back the log and check its integrity */
        if (iter % 5 == 0) {
            unsigned long log_crc = 0;
            read_back(&log_crc);
        }

        rotate_if_needed();
        if (iter % 10 == 9)
            unlink(LOG_ROTATED);

        save_state(seq, (unsigned long)crc);

        seq++;
        iter++;
        sleep_seconds(LOOP_SLEEP_SEC);
    }

    return 0;
}
