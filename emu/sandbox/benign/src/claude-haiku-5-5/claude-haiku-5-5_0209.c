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
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS          120
#define DEFAULT_INTERVAL     5
#define CONNECT_TIMEOUT_SEC  2
#define IO_TIMEOUT_SEC       2
#define DEFAULT_DEVICE_ID    "dev-0001"
#define SEED_HEX             "2728066b71eb"

#define CONFIG_PATH          "/tmp/iot_sync.conf"
#define CONFIG_TMP_PATH      "/tmp/iot_sync.conf.tmp"
#define LOG_PATH             "/tmp/iot_telemetry.log"
#define LOG_ROTATED_PATH     "/tmp/iot_telemetry.log.1"
#define READINGS_PATH        "/tmp/iot_readings.csv"
#define STATE_PATH           "/tmp/iot_state.dat"

#define LOG_ROTATE_BYTES     4096
#define READINGS_KEEP        64
#define STATE_MAGIC          0x10AD5EEDu

#define TELEMETRY_IP         "172.50.0.1"
#define TELEMETRY_PORT       5005
#define PROBE_IP             "172.50.0.2"
#define PROBE_PORT           8080
#define LOCAL_GATEWAY_IP     "192.168.1.1"
#define LOCAL_HTTP_PORT      80

static const char *external_hosts[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define EXTERNAL_COUNT (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    char device_id[64];
    int interval;
    long sync_count;
    time_t last_sync;
} device_cfg;

typedef struct {
    uint32_t magic;
    long iteration;
    uint32_t last_crc;
} state_rec;

static uint64_t rng_state;

static uint32_t rng_next(void) {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state >> 11);
}

static uint32_t crc32_buf(const void *data, size_t len) {
    const unsigned char *p = data;
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
    }
    return ~crc;
}

static void log_append(const char *fmt, ...) {
    va_list ap;
    FILE *f = fopen(LOG_PATH, "a");

    if (!f) return;
    fprintf(f, "[%ld] ", (long)time(NULL));
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static void log_rotate_if_needed(void) {
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_ROTATED_PATH);
}

/* ---------- configuration file ---------- */

static void config_load(device_cfg *c) {
    FILE *f = fopen(CONFIG_PATH, "r");
    char line[256];

    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        char key[64], val[128];

        if (sscanf(line, "%63[^=]=%127[^\r\n]", key, val) != 2)
            continue;
        if (strcmp(key, "device_id") == 0)
            snprintf(c->device_id, sizeof c->device_id, "%s", val);
        else if (strcmp(key, "interval") == 0)
            c->interval = atoi(val);
        else if (strcmp(key, "sync_count") == 0)
            c->sync_count = atol(val);
    }
    fclose(f);

    if (c->interval < 2 || c->interval > 60)
        c->interval = DEFAULT_INTERVAL;
}

static void config_save(const device_cfg *c) {
    FILE *f = fopen(CONFIG_TMP_PATH, "w");

    if (!f) return;
    fprintf(f, "device_id=%s\ninterval=%d\nsync_count=%ld\nlast_sync=%ld\n",
            c->device_id, c->interval, c->sync_count, (long)c->last_sync);
    fclose(f);
    rename(CONFIG_TMP_PATH, CONFIG_PATH);
}

/* ---------- networking helpers ---------- */

static int fill_ipv4(const char *ip, int port, struct sockaddr_in *sa) {
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons((uint16_t)port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static int resolve_ipv4(const char *host, int port, struct sockaddr_in *sa) {
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, NULL, &hints, &res);
    if (rc != 0 || res == NULL || (size_t)res->ai_addrlen < sizeof *sa) {
        if (res) freeaddrinfo(res);
        return -1;
    }
    memcpy(sa, res->ai_addr, sizeof *sa);
    sa->sin_port = htons((uint16_t)port);
    freeaddrinfo(res);
    return 0;
}

static void set_io_timeout(int fd, int sec) {
    struct timeval tv;

    tv.tv_sec = sec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_with_timeout(const struct sockaddr_in *sa, int sec) {
    int fd, flags, rc, err;
    socklen_t len;
    fd_set wset;
    struct timeval tv;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)sa, sizeof *sa);
    if (rc < 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        FD_ZERO(&wset);
        FD_SET(fd, &wset);
        tv.tv_sec = sec;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wset, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        err = 0;
        len = sizeof err;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0 || err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return fd;
}

static int tcp_probe(const char *ip, int port) {
    struct sockaddr_in sa;
    int fd;

    if (fill_ipv4(ip, port, &sa) < 0) return -1;
    fd = connect_with_timeout(&sa, CONNECT_TIMEOUT_SEC);
    if (fd < 0) return -1;
    close(fd);
    return 0;
}

static int udp_send(const char *ip, int port, const char *payload) {
    struct sockaddr_in sa;
    ssize_t n;
    int fd;

    if (fill_ipv4(ip, port, &sa) < 0) return -1;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;

    set_io_timeout(fd, IO_TIMEOUT_SEC);
    n = sendto(fd, payload, strlen(payload), 0,
               (const struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return n < 0 ? -1 : 0;
}

static int http_get(const struct sockaddr_in *sa, const char *host,
                    const char *path, char *out, size_t cap) {
    char req[512];
    size_t total = 0;
    int fd, n;
    ssize_t r;

    fd = connect_with_timeout(sa, CONNECT_TIMEOUT_SEC);
    if (fd < 0) return -1;
    set_io_timeout(fd, IO_TIMEOUT_SEC);

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-sync/1.2\r\n"
                 "Connection: close\r\n\r\n", path, host);
    if (n <= 0 || (size_t)n >= sizeof req ||
        send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    while (total + 1 < cap) {
        r = recv(fd, out + total, cap - 1 - total, 0);
        if (r <= 0) break;
        total += (size_t)r;
    }
    out[total] = '\0';
    close(fd);
    return (int)total;
}

/* ---------- sync and probing ---------- */

static void sync_from_gateway(device_cfg *c) {
    struct sockaddr_in sa;
    char body[512];
    const char *p;
    int n;

    if (fill_ipv4(LOCAL_GATEWAY_IP, LOCAL_HTTP_PORT, &sa) < 0) return;

    n = http_get(&sa, LOCAL_GATEWAY_IP, "/config/iot_sync.conf", body, sizeof body);
    if (n <= 0) {
        log_append("gateway sync unavailable");
        return;
    }

    p = strstr(body, "interval=");
    if (p) {
        int v = atoi(p + 9);
        if (v >= 2 && v <= 60)
            c->interval = v;
    }
    log_append("gateway sync ok bytes=%d", n);
}

static void probe_external(void) {
    size_t i;

    for (i = 0; i < EXTERNAL_COUNT; i++) {
        struct sockaddr_in sa;
        char body[1024];
        int n;

        if (resolve_ipv4(external_hosts[i], 80, &sa) < 0) {
            log_append("dns miss %s", external_hosts[i]);
            continue;
        }
        n = http_get(&sa, external_hosts[i], "/", body, sizeof body);
        log_append("http %s bytes=%d", external_hosts[i], n);
    }
}

/* ---------- readings file ---------- */

static uint32_t readings_append(long ts, int centi) {
    char canon[64];
    uint32_t crc;
    FILE *f;

    snprintf(canon, sizeof canon, "%ld,%d", ts, centi);
    crc = crc32_buf(canon, strlen(canon));

    f = fopen(READINGS_PATH, "a");
    if (f) {
        fprintf(f, "%s,%08x\n", canon, (unsigned int)crc);
        fclose(f);
    }
    return crc;
}

static int readings_load(double *out, int cap) {
    FILE *f = fopen(READINGS_PATH, "r");
    char line[128];
    int n = 0;

    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        long ts;
        int centi;
        unsigned int crc;
        char canon[64];

        if (sscanf(line, "%ld,%d,%x", &ts, &centi, &crc) != 3)
            continue;
        snprintf(canon, sizeof canon, "%ld,%d", ts, centi);
        if (crc32_buf(canon, strlen(canon)) != (uint32_t)crc)
            continue;

        if (n < cap) {
            out[n++] = centi / 100.0;
        } else {
            memmove(out, out + 1, (size_t)(cap - 1) * sizeof *out);
            out[cap - 1] = centi / 100.0;
        }
    }
    fclose(f);
    return n;
}

static void stats(const double *v, int n, double *mean, double *var) {
    double sum = 0.0, sq = 0.0, d;
    int i;

    if (n == 0) {
        *mean = 0.0;
        *var = 0.0;
        return;
    }
    for (i = 0; i < n; i++)
        sum += v[i];
    *mean = sum / n;
    for (i = 0; i < n; i++) {
        d = v[i] - *mean;
        sq += d * d;
    }
    *var = sq / n;
}

/* ---------- state file ---------- */

static long state_restore(void) {
    FILE *f = fopen(STATE_PATH, "rb");
    state_rec st;
    long it = 0;

    if (!f) return 0;
    if (fread(&st, sizeof st, 1, f) == 1 && st.magic == STATE_MAGIC)
        it = st.iteration;
    fclose(f);
    return it;
}

static void state_save(long iteration, uint32_t crc) {
    state_rec st;
    FILE *f = fopen(STATE_PATH, "wb");

    if (!f) return;
    st.magic = STATE_MAGIC;
    st.iteration = iteration;
    st.last_crc = crc;
    fwrite(&st, sizeof st, 1, f);
    fclose(f);
}

/* ---------- main ---------- */

int main(void) {
    device_cfg cfg;
    time_t start = time(NULL);
    long iteration;
    double readings[READINGS_KEEP];
    int nread, centi, remaining, wait;
    uint32_t crc, work_crc;
    uint32_t last_crc = 0;
    double mean, var;

    rng_state = strtoull(SEED_HEX, NULL, 16) | 1ULL;

    memset(&cfg, 0, sizeof cfg);
    snprintf(cfg.device_id, sizeof cfg.device_id, "%s", DEFAULT_DEVICE_ID);
    cfg.interval = DEFAULT_INTERVAL;
    iteration = state_restore();

    log_append("agent start device=%s resume_iter=%ld", cfg.device_id, iteration);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        char payload[128];

        iteration++;

        /* configuration sync (local file) */
        config_load(&cfg);
        cfg.sync_count++;
        cfg.last_sync = time(NULL);
        config_save(&cfg);

        /* sensor sample, written to disk and read back */
        centi = 1500 + (int)(rng_next() % 1000);
        crc = readings_append((long)time(NULL), centi);
        last_crc = crc;

        nread = readings_load(readings, READINGS_KEEP);
        stats(readings, nread, &mean, &var);

        /* checksum over the sample window */
        work_crc = crc32_buf(readings, (size_t)nread * sizeof readings[0]);

        /* telemetry and connectivity */
        snprintf(payload, sizeof payload, "id=%s seq=%ld centi=%d crc=%08x",
                 cfg.device_id, iteration, centi, (unsigned int)crc);
        udp_send(TELEMETRY_IP, TELEMETRY_PORT, payload);
        tcp_probe(PROBE_IP, PROBE_PORT);

        sync_from_gateway(&cfg);
        config_save(&cfg);

        probe_external();

        log_append("iter=%ld n=%d mean=%.2f var=%.4f work_crc=%08x",
                   iteration, nread, mean, var, (unsigned int)work_crc);

        /* disk maintenance */
        log_rotate_if_needed();
        if (iteration % 10 == 0) {
            unlink(LOG_ROTATED_PATH);
            unlink(READINGS_PATH);
        }
        state_save(iteration, last_crc);

        /* sleep until next iteration, without overrunning the run window */
        remaining = RUN_SECONDS - (int)difftime(time(NULL), start);
        wait = cfg.interval < remaining ? cfg.interval : remaining;
        if (wait > 0)
            sleep((unsigned int)wait);
    }

    log_append("agent stop iter=%ld", iteration);
    return 0;
}
