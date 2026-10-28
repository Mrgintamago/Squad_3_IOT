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

#define VARIATION_SEED "912b98eb2487"
#define RUN_SECONDS 120
#define CONTROLLER_IP "172.50.0.1"
#define TELEMETRY_PORT 9000
#define HEARTBEAT_MAX_MISSED 5
#define IO_TIMEOUT_MS 800
#define LOG_PATH "/tmp/device_telemetry.log"
#define LOG_PATH_OLD "/tmp/device_telemetry.log.1"
#define STATE_PATH "/tmp/device_state.dat"
#define LOG_ROTATE_BYTES 4096

static const char *internal_hosts[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};
static const size_t internal_count = sizeof(internal_hosts) / sizeof(internal_hosts[0]);
static const size_t external_count = sizeof(external_hosts) / sizeof(external_hosts[0]);

static uint64_t rng_state = 1;
static int rotations = 0;
static double last_mean = 0.0;
static double last_var = 0.0;
static int crc_mismatches = 0;

static uint64_t rng_next(void) {
    /* xorshift64* */
    uint64_t x = rng_state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng_state = x;
    return x * 2685821657736338717ULL;
}

static uint32_t crc32_buf(const unsigned char *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int k = 0; k < 8; k++) {
            if (crc & 1u)
                crc = (crc >> 1) ^ 0xEDB88320u;
            else
                crc >>= 1;
        }
    }
    return ~crc;
}

static void set_timeouts(int fd, int ms) {
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static int make_addr(const char *ip, uint16_t port, struct sockaddr_in *out) {
    memset(out, 0, sizeof(*out));
    out->sin_family = AF_INET;
    out->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &out->sin_addr) == 1 ? 0 : -1;
}

static int connect_with_timeout(int fd, const struct sockaddr *sa, socklen_t len, int ms) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    int rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS)
        return -1;

    if (rc < 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv;
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0)
            return -1;
        int err = 0;
        socklen_t el = sizeof(err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) < 0 || err != 0)
            return -1;
    }

    fcntl(fd, F_SETFL, flags);
    return 0;
}

static int http_get(const struct sockaddr_in *dst, const char *host, int ms) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    if (connect_with_timeout(fd, (const struct sockaddr *)dst, sizeof(*dst), ms) < 0) {
        close(fd);
        return -1;
    }

    set_timeouts(fd, ms);

    char req[256];
    int n = snprintf(req, sizeof(req),
                     "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: sensor-node/1.2\r\nConnection: close\r\n\r\n",
                     host);
    if (n <= 0 || (size_t)n >= sizeof(req) || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    char buf[512];
    ssize_t r = recv(fd, buf, sizeof(buf) - 1, 0);
    close(fd);
    if (r <= 0)
        return -1;

    buf[r] = '\0';
    if (strncmp(buf, "HTTP/", 5) == 0)
        return 0;
    return 1;
}

static int resolve_ipv4(const char *host, struct sockaddr_in *out) {
    struct addrinfo hints;
    struct addrinfo *res = NULL;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return -1;

    if (res->ai_addrlen < sizeof(*out)) {
        freeaddrinfo(res);
        return -1;
    }

    memcpy(out, res->ai_addr, sizeof(*out));
    freeaddrinfo(res);
    return 0;
}

static int heartbeat(int sock, const struct sockaddr_in *ctrl, unsigned long seq) {
    char msg[64];
    char reply[64];

    int n = snprintf(msg, sizeof(msg), "HB seq=%lu\n", seq);
    if (n <= 0 || (size_t)n >= sizeof(msg))
        return -1;

    if (sendto(sock, msg, (size_t)n, 0, (const struct sockaddr *)ctrl, sizeof(*ctrl)) != n)
        return 0;

    ssize_t r = recvfrom(sock, reply, sizeof(reply) - 1, 0, NULL, NULL);
    return r < 0 ? 0 : 1;
}

static void log_readings(unsigned long seq, double temp, double hum, uint32_t crc) {
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%lu %.2f %.2f %08lx\n", seq, temp, hum, (unsigned long)crc);
    fclose(f);
}

static void summarize_log(void) {
    FILE *f = fopen(LOG_PATH, "r");
    if (!f)
        return;

    char line[128];
    double sum = 0.0;
    double sumsq = 0.0;
    int n = 0;

    crc_mismatches = 0;
    while (fgets(line, sizeof(line), f)) {
        unsigned long seq = 0;
        unsigned long crc = 0;
        double t = 0.0;
        double h = 0.0;

        if (sscanf(line, "%lu %lf %lf %lx", &seq, &t, &h, &crc) != 4)
            continue;

        char body[96];
        int blen = snprintf(body, sizeof(body), "%lu %.2f %.2f", seq, t, h);
        if (blen > 0 && crc32_buf((const unsigned char *)body, (size_t)blen) != (uint32_t)crc)
            crc_mismatches++;

        sum += t;
        sumsq += t * t;
        n++;
    }
    fclose(f);

    if (n > 0) {
        last_mean = sum / n;
        last_var = sumsq / n - last_mean * last_mean;
    }
}

static void maybe_rotate(void) {
    struct stat st;
    if (stat(LOG_PATH, &st) != 0 || st.st_size < LOG_ROTATE_BYTES)
        return;

    rotations++;
    rename(LOG_PATH, LOG_PATH_OLD);
    if (rotations % 3 == 0)
        unlink(LOG_PATH_OLD);
}

static void load_state(unsigned long *seq, int *missed) {
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return;

    unsigned long s = 0;
    int m = 0;
    int r = 0;
    if (fscanf(f, "%lu %d %d", &s, &m, &r) == 3) {
        *seq = s;
        *missed = m;
        rotations = r;
    }
    fclose(f);
}

static void save_state(unsigned long seq, int missed) {
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "%lu %d %d\n", seq, missed, rotations);
    fclose(f);
}

int main(void) {
    rng_state = strtoull(VARIATION_SEED, NULL, 16);
    if (rng_state == 0)
        rng_state = 1;

    unsigned long seq = 0;
    int missed = 0;
    load_state(&seq, &missed);

    int usock = socket(AF_INET, SOCK_DGRAM, 0);
    if (usock < 0)
        return 0;
    set_timeouts(usock, IO_TIMEOUT_MS);

    struct sockaddr_in ctrl;
    if (make_addr(CONTROLLER_IP, TELEMETRY_PORT, &ctrl) < 0) {
        close(usock);
        return 0;
    }

    time_t start = time(NULL);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        seq++;

        /* Heartbeat to controller and missed-reply tracking */
        int hb = heartbeat(usock, &ctrl, seq);
        if (hb == 1)
            missed = 0;
        else if (hb == 0)
            missed++;

        /* Sensor readings and checksum */
        double temp = 20.0 + (double)(rng_next() % 1000) / 100.0;
        double hum = 30.0 + (double)(rng_next() % 5000) / 100.0;

        char body[96];
        int blen = snprintf(body, sizeof(body), "%lu %.2f %.2f", seq, temp, hum);
        uint32_t crc = crc32_buf((const unsigned char *)body, (size_t)blen);
        log_readings(seq, temp, hum, crc);

        /* Read back the log for statistics */
        summarize_log();

        /* UDP telemetry and TCP/HTTP probes to internal addresses */
        for (size_t i = 0; i < internal_count; i++) {
            struct sockaddr_in dst;
            if (make_addr(internal_hosts[i], TELEMETRY_PORT, &dst) == 0) {
                char msg[160];
                int n = snprintf(msg, sizeof(msg),
                                 "TLM|dev=912b98eb|seq=%lu|t=%.2f|h=%.2f|crc=%08lx|mean=%.2f|var=%.2f|bad=%d",
                                 seq, temp, hum, (unsigned long)crc, last_mean, last_var, crc_mismatches);
                if (n > 0 && (size_t)n < sizeof(msg))
                    sendto(usock, msg, (size_t)n, 0, (const struct sockaddr *)&dst, sizeof(dst));
            }

            struct sockaddr_in http_dst;
            if (make_addr(internal_hosts[i], 80, &http_dst) == 0)
                http_get(&http_dst, internal_hosts[i], IO_TIMEOUT_MS);
        }

        /* DNS lookup and HTTP GET to external hosts */
        for (size_t i = 0; i < external_count; i++) {
            struct sockaddr_in dst;
            if (resolve_ipv4(external_hosts[i], &dst) == 0)
                http_get(&dst, external_hosts[i], IO_TIMEOUT_MS);
        }

        maybe_rotate();
        save_state(seq, missed);

        /* Sleep with jitter, backing off when the controller is unreachable */
        time_t now = time(NULL);
        double left = RUN_SECONDS - difftime(now, start);
        if (left <= 0)
            break;

        unsigned int pause = 2 + (unsigned int)(rng_next() % 4);
        if (missed >= HEARTBEAT_MAX_MISSED)
            pause += 2;
        if (pause > left)
            pause = (unsigned int)left;
        sleep(pause);
    }

    save_state(seq, missed);
    close(usock);
    return 0;
}
