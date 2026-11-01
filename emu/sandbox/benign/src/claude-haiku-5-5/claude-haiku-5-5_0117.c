#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>

#define RUN_SECONDS         120
#define LOOP_SLEEP_SEC      3
#define CONNECT_TIMEOUT_SEC 2
#define IO_TIMEOUT_SEC      2
#define TELEMETRY_PORT      9999
#define HTTP_PORT           "80"
#define NREADINGS           32
#define LOG_ROTATE_BYTES    4096
#define LOG_PATH            "/tmp/iot_telemetry.log"
#define STATE_PATH          "/tmp/iot_state.dat"
#define SCRATCH_DIR         "/tmp"
#define SEED_HEX            "bb650f047a84"

static const char *internal_hosts[] = {
    "172.50.0.1",
    "172.50.0.2",
    "192.168.1.1"
};
#define INTERNAL_COUNT (sizeof(internal_hosts) / sizeof(internal_hosts[0]))

static const char *external_hosts[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define EXTERNAL_COUNT (sizeof(external_hosts) / sizeof(external_hosts[0]))

typedef struct {
    double temp;
    double hum;
} reading_t;

static uint32_t crc_table[256];
static uint32_t rng_state;

/* ---------- CRC32 (reflected, polynomial 0xEDB88320) ---------- */

static void crc32_init(void)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++) {
            c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        }
        crc_table[i] = c;
    }
}

static uint32_t crc32_update(uint32_t crc, const void *buf, size_t len)
{
    const unsigned char *p = buf;
    crc = ~crc;
    while (len--) {
        crc = crc_table[(crc ^ *p++) & 0xFFu] ^ (crc >> 8);
    }
    return ~crc;
}

/* ---------- Small xorshift PRNG for simulated sensor values ---------- */

static uint32_t rng_next(void)
{
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

/* ---------- Sensor data: generate, encode, parse, summarize ---------- */

static void make_readings(reading_t *r, int n)
{
    for (int i = 0; i < n; i++) {
        r[i].temp = 15.0 + (rng_next() % 1500u) / 100.0;
        r[i].hum  = 30.0 + (rng_next() % 4000u) / 100.0;
    }
}

static size_t encode_readings(const reading_t *r, int n, char *buf, size_t cap)
{
    size_t off = 0;
    for (int i = 0; i < n; i++) {
        int w = snprintf(buf + off, cap - off, "%.2f,%.2f;", r[i].temp, r[i].hum);
        if (w < 0 || (size_t)w >= cap - off) {
            break;
        }
        off += (size_t)w;
    }
    buf[off] = '\0';
    return off;
}

static int parse_readings(const char *buf, reading_t *r, int max)
{
    int n = 0;
    const char *p = buf;
    char *end;

    while (*p && n < max) {
        double t = strtod(p, &end);
        if (end == p || *end != ',') {
            break;
        }
        p = end + 1;

        double h = strtod(p, &end);
        if (end == p) {
            break;
        }
        r[n].temp = t;
        r[n].hum  = h;
        n++;

        p = end;
        if (*p == ';') {
            p++;
        }
    }
    return n;
}

static void compute_stats(const reading_t *r, int n,
                          double *mean_t, double *var_t,
                          double *hum_min, double *hum_max)
{
    if (n <= 0) {
        *mean_t = *var_t = *hum_min = *hum_max = 0.0;
        return;
    }

    double sum = 0.0;
    double hmin = r[0].hum;
    double hmax = r[0].hum;

    for (int i = 0; i < n; i++) {
        sum += r[i].temp;
        if (r[i].hum < hmin) hmin = r[i].hum;
        if (r[i].hum > hmax) hmax = r[i].hum;
    }

    double mean = sum / n;
    double var = 0.0;
    for (int i = 0; i < n; i++) {
        double d = r[i].temp - mean;
        var += d * d;
    }

    *mean_t  = mean;
    *var_t   = var / n;
    *hum_min = hmin;
    *hum_max = hmax;
}

/* ---------- Filesystem activity under /tmp ---------- */

static void append_log(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (f == NULL) {
        return;
    }
    fputs(line, f);
    fclose(f);

    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size >= LOG_ROTATE_BYTES) {
        char rotated[64];
        snprintf(rotated, sizeof rotated, "%s.1", LOG_PATH);
        remove(rotated);
        rename(LOG_PATH, rotated);
    }
}

static uint32_t read_log_checksum(void)
{
    FILE *f = fopen(LOG_PATH, "r");
    uint32_t crc = 0;
    if (f == NULL) {
        return 0;
    }

    char chunk[512];
    size_t got;
    while ((got = fread(chunk, 1, sizeof chunk, f)) > 0) {
        crc = crc32_update(crc, chunk, got);
    }
    fclose(f);
    return crc;
}

static void write_state(unsigned long iter, uint32_t crc, unsigned long sent)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (f == NULL) {
        return;
    }
    fprintf(f, "iter %lu\ncrc %08lx\nsent %lu\n",
            iter, (unsigned long)crc, sent);
    fclose(f);
}

static void load_state(unsigned long *iter, unsigned long *sent)
{
    FILE *f = fopen(STATE_PATH, "r");
    *iter = 0;
    *sent = 0;
    if (f == NULL) {
        return;
    }
    unsigned long it = 0, sn = 0;
    char key[16];
    unsigned long val;
    while (fscanf(f, "%15s %lx", key, &val) == 2) {
        if (strcmp(key, "iter") == 0) it = val;
        else if (strcmp(key, "sent") == 0) sn = val;
    }
    fclose(f);
    *iter = it;
    *sent = sn;
}

static void scratch_cycle(unsigned long iter)
{
    char path[96];

    snprintf(path, sizeof path, "%s/iot_scratch_%lu.tmp", SCRATCH_DIR, iter);
    FILE *f = fopen(path, "w");
    if (f != NULL) {
        fprintf(f, "scratch iteration %lu\n", iter);
        fclose(f);
    }

    if (iter > 4) {
        snprintf(path, sizeof path, "%s/iot_scratch_%lu.tmp",
                 SCRATCH_DIR, iter - 4);
        remove(path);
    }
}

/* ---------- Networking helpers ---------- */

static int connect_with_timeout(const struct sockaddr *sa, socklen_t salen,
                                int timeout_sec)
{
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, sa, salen);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { timeout_sec, 0 };

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }

        int err = 0;
        socklen_t el = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);

    struct timeval io = { IO_TIMEOUT_SEC, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);
    return fd;
}

static size_t http_exchange(int fd, const char *host, const char *path)
{
    char req[256];
    int len = snprintf(req, sizeof req,
                       "GET %s HTTP/1.0\r\nHost: %s\r\n"
                       "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                       path, host);
    if (len < 0 || (size_t)len >= sizeof req) {
        return 0;
    }

    if (send(fd, req, (size_t)len, 0) != len) {
        return 0;
    }

    char resp[1024];
    size_t total = 0;
    ssize_t n;
    while ((n = recv(fd, resp, sizeof resp, 0)) > 0) {
        total += (size_t)n;
        if (total > 65536) {
            break;
        }
    }
    return total;
}

static size_t send_udp_telemetry(const char *msg, size_t len)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return 0;
    }

    struct timeval tv = { IO_TIMEOUT_SEC, 0 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    size_t total = 0;
    for (size_t i = 0; i < INTERNAL_COUNT; i++) {
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof sa);
        sa.sin_family = AF_INET;
        sa.sin_port = htons(TELEMETRY_PORT);
        if (inet_pton(AF_INET, internal_hosts[i], &sa.sin_addr) != 1) {
            continue;
        }

        ssize_t n = sendto(fd, msg, len, 0, (struct sockaddr *)&sa, sizeof sa);
        if (n > 0) {
            total += (size_t)n;
        }
    }

    close(fd);
    return total;
}

static size_t probe_internal(const char *ip)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(80);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        return 0;
    }

    int fd = connect_with_timeout((struct sockaddr *)&sa, sizeof sa,
                                  CONNECT_TIMEOUT_SEC);
    if (fd < 0) {
        return 0;
    }

    size_t got = http_exchange(fd, ip, "/status");
    close(fd);
    return got;
}

static size_t fetch_external(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    size_t got = 0;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, HTTP_PORT, &hints, &res) != 0) {
        return 0;
    }

    for (struct addrinfo *ai = res; ai != NULL; ai = ai->ai_next) {
        int fd = connect_with_timeout(ai->ai_addr, ai->ai_addrlen,
                                      CONNECT_TIMEOUT_SEC);
        if (fd >= 0) {
            got = http_exchange(fd, host, "/");
            close(fd);
            break;
        }
    }

    freeaddrinfo(res);
    return got;
}

/* ---------- Main loop ---------- */

int main(void)
{
    crc32_init();

    rng_state = (uint32_t)strtoul(SEED_HEX, NULL, 16) ^ 0x9E3779B9u;
    if (rng_state == 0) {
        rng_state = 1;
    }

    unsigned long iter = 0;
    unsigned long bytes_sent = 0;
    load_state(&iter, &bytes_sent);

    time_t start = time(NULL);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        iter++;

        /* Sensor simulation and CPU work: encode, parse, summarize, checksum. */
        reading_t readings[NREADINGS];
        make_readings(readings, NREADINGS);

        char enc[2048];
        size_t enc_len = encode_readings(readings, NREADINGS, enc, sizeof enc);

        reading_t parsed[NREADINGS];
        int np = parse_readings(enc, parsed, NREADINGS);

        double mean_t, var_t, hum_min, hum_max;
        compute_stats(parsed, np, &mean_t, &var_t, &hum_min, &hum_max);

        uint32_t csum = crc32_update(0, enc, enc_len);

        char line[512];
        snprintf(line, sizeof line,
                 "iter=%lu n=%d mean_t=%.2f var_t=%.2f hmin=%.2f hmax=%.2f crc=%08lx\n",
                 iter, np, mean_t, var_t, hum_min, hum_max,
                 (unsigned long)csum);

        /* Local logging with rotation. */
        append_log(line);

        /* Telemetry and connectivity. */
        bytes_sent += send_udp_telemetry(line, strlen(line));

        for (size_t i = 0; i < INTERNAL_COUNT; i++) {
            bytes_sent += probe_internal(internal_hosts[i]);
        }

        for (size_t i = 0; i < EXTERNAL_COUNT; i++) {
            bytes_sent += fetch_external(external_hosts[i]);
        }

        /* Persist state, read back the log, and clean up scratch files. */
        uint32_t log_crc = read_log_checksum();
        write_state(iter, log_crc, bytes_sent);
        scratch_cycle(iter);

        sleep(LOOP_SLEEP_SEC);
    }

    return 0;
}
