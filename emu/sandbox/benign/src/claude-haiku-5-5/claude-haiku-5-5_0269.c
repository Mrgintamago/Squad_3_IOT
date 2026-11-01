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

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    5
#define NET_TIMEOUT_SEC   2
#define MAX_RESP          1024
#define STATE_DIR         "/tmp/iotsync"
#define CONF_PATH         STATE_DIR "/device.conf"
#define CONF_TMP_PATH     STATE_DIR "/device.conf.tmp"
#define LOG_PATH          STATE_DIR "/telemetry.log"
#define LOG_OLD_PATH      STATE_DIR "/telemetry.log.old"
#define LOG_ROTATE_BYTES  4096
#define SYNC_PORT         8080
#define TELEMETRY_PORT    9999
#define SAMPLE_COUNT      512
#define MAX_CONF_ENTRIES  16
#define DEVICE_ID         "node-01"

static const char *internal_ips[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};
#define N_INTERNAL (sizeof internal_ips / sizeof internal_ips[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

static uint32_t crc_table[256];
static uint64_t rng_state;

typedef struct {
    char key[32];
    char value[64];
} conf_entry;

typedef struct {
    conf_entry items[MAX_CONF_ENTRIES];
    int count;
} config_t;

static uint32_t rng_next(void) {
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static void crc_init(void) {
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crc_table[i] = c;
    }
}

static uint32_t crc32_buf(const unsigned char *p, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++)
        c = crc_table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

/* ---------- configuration file handling ---------- */

static void config_set(config_t *cfg, const char *key, const char *value) {
    for (int i = 0; i < cfg->count; i++) {
        if (strcmp(cfg->items[i].key, key) == 0) {
            snprintf(cfg->items[i].value, sizeof cfg->items[i].value, "%s", value);
            return;
        }
    }
    if (cfg->count < MAX_CONF_ENTRIES) {
        snprintf(cfg->items[cfg->count].key, sizeof cfg->items[cfg->count].key, "%s", key);
        snprintf(cfg->items[cfg->count].value, sizeof cfg->items[cfg->count].value, "%s", value);
        cfg->count++;
    }
}

static const char *config_get(const config_t *cfg, const char *key) {
    for (int i = 0; i < cfg->count; i++)
        if (strcmp(cfg->items[i].key, key) == 0)
            return cfg->items[i].value;
    return NULL;
}

static void config_parse_line(config_t *cfg, char *line) {
    char *eq = strchr(line, '=');
    if (!eq)
        return;
    *eq = '\0';
    char *val = eq + 1;
    val[strcspn(val, "\r\n")] = '\0';
    if (line[0] == '\0')
        return;
    config_set(cfg, line, val);
}

static void config_load(config_t *cfg) {
    char line[128];
    FILE *f;

    cfg->count = 0;
    f = fopen(CONF_PATH, "r");
    if (!f)
        return;
    while (fgets(line, sizeof line, f))
        config_parse_line(cfg, line);
    fclose(f);
}

static int config_save(const config_t *cfg) {
    FILE *f = fopen(CONF_TMP_PATH, "w");
    if (!f)
        return -1;
    for (int i = 0; i < cfg->count; i++)
        fprintf(f, "%s=%s\n", cfg->items[i].key, cfg->items[i].value);
    if (fclose(f) != 0)
        return -1;
    return rename(CONF_TMP_PATH, CONF_PATH);
}

/* ---------- networking helpers ---------- */

static int connect_timeout(const struct sockaddr *sa, socklen_t len) {
    struct timeval tv;
    fd_set wfds;
    int err = 0;
    socklen_t elen = sizeof err;
    int flags, rc, fd;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc != 0) {
        if (errno != EINPROGRESS)
            goto fail;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = NET_TIMEOUT_SEC;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0)
            goto fail;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err != 0)
            goto fail;
    }

    fcntl(fd, F_SETFL, flags);
    return fd;

fail:
    close(fd);
    return -1;
}

static int tcp_connect_ip(const char *ip, int port) {
    struct sockaddr_in sa;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;
    return connect_timeout((const struct sockaddr *)&sa, sizeof sa);
}

static ssize_t exchange_fd(int fd, const char *req, char *resp, size_t cap) {
    size_t rl = strlen(req);
    size_t total = 0;
    ssize_t n;

    if (send(fd, req, rl, 0) != (ssize_t)rl)
        return -1;
    while (total + 1 < cap) {
        n = recv(fd, resp + total, cap - 1 - total, 0);
        if (n <= 0)
            break;
        total += (size_t)n;
    }
    resp[total] = '\0';
    return (ssize_t)total;
}

/* Pull "key=value" lines from the response body and merge them into the config. */
static void sync_config(config_t *cfg, uint32_t iter) {
    char req[256];
    char resp[MAX_RESP];
    char iter_buf[16];
    const char *server = config_get(cfg, "server");
    const char *rev = config_get(cfg, "sync_rev");
    unsigned long rev_num;
    int fd;

    if (!server)
        server = "172.50.0.1";
    if (!rev)
        rev = "0";

    snprintf(req, sizeof req,
             "GET /api/config?dev=%s&rev=%s HTTP/1.0\r\nHost: %s\r\n\r\n",
             DEVICE_ID, rev, server);

    fd = tcp_connect_ip(server, SYNC_PORT);
    if (fd >= 0) {
        ssize_t n = exchange_fd(fd, req, resp, sizeof resp);
        close(fd);
        if (n > 0) {
            char *body = strstr(resp, "\r\n\r\n");
            if (body) {
                char *save = NULL;
                char *line;

                body += 4;
                line = strtok_r(body, "\n", &save);
                while (line) {
                    config_parse_line(cfg, line);
                    line = strtok_r(NULL, "\n", &save);
                }
            }
        }
    }

    rev = config_get(cfg, "sync_rev");
    rev_num = rev ? strtoul(rev, NULL, 10) : 0;
    snprintf(iter_buf, sizeof iter_buf, "%lu", rev_num + 1);
    config_set(cfg, "sync_rev", iter_buf);
    snprintf(iter_buf, sizeof iter_buf, "%u", (unsigned)iter);
    config_set(cfg, "sync_attempts", iter_buf);
    config_save(cfg);
}

static void probe_internal_tcp(void) {
    size_t i;
    int fd;

    for (i = 0; i < N_INTERNAL; i++) {
        fd = tcp_connect_ip(internal_ips[i], SYNC_PORT);
        if (fd >= 0)
            close(fd);
    }
}

static void report_udp(const char *payload) {
    struct timeval tv;
    struct sockaddr_in sa;
    size_t i;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;
    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    for (i = 0; i < N_INTERNAL; i++) {
        memset(&sa, 0, sizeof sa);
        sa.sin_family = AF_INET;
        sa.sin_port = htons(TELEMETRY_PORT);
        if (inet_pton(AF_INET, internal_ips[i], &sa.sin_addr) != 1)
            continue;
        sendto(fd, payload, strlen(payload), 0,
               (const struct sockaddr *)&sa, sizeof sa);
    }
    close(fd);
}

static ssize_t http_get(const char *host, char *resp, size_t cap) {
    struct addrinfo hints, *res = NULL, *ai;
    char req[256];
    int fd = -1;
    ssize_t n;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;

    for (ai = res; ai && fd < 0; ai = ai->ai_next)
        fd = connect_timeout(ai->ai_addr, ai->ai_addrlen);
    freeaddrinfo(res);
    if (fd < 0)
        return -1;

    snprintf(req, sizeof req,
             "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: iotsync/1.0\r\nConnection: close\r\n\r\n",
             host);
    n = exchange_fd(fd, req, resp, cap);
    close(fd);
    return n;
}

static void fetch_all_http(void) {
    char resp[MAX_RESP];
    size_t i;

    http_get("192.168.1.1", resp, sizeof resp);
    for (i = 0; i < N_EXTERNAL; i++)
        http_get(external_hosts[i], resp, sizeof resp);
}

/* ---------- local file handling under /tmp ---------- */

static void ensure_state_dir(void) {
    mkdir(STATE_DIR, 0755);
}

static void rotate_log_if_needed(void) {
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_OLD_PATH);
}

static void append_log(const char *line) {
    FILE *f = fopen(LOG_PATH, "a");

    if (!f)
        return;
    fputs(line, f);
    fputc('\n', f);
    fclose(f);
}

static size_t read_back_log(char *last, size_t cap) {
    FILE *f = fopen(LOG_PATH, "r");
    size_t lines = 0;

    last[0] = '\0';
    if (!f)
        return 0;
    while (fgets(last, (int)cap, f))
        lines++;
    fclose(f);
    return lines;
}

/* ---------- CPU work: sampling, statistics, checksum ---------- */

static int cmp_double(const void *a, const void *b) {
    double x = *(const double *)a;
    double y = *(const double *)b;
    return (x > y) - (x < y);
}

static void compute_samples(double *out, size_t n) {
    for (size_t i = 0; i < n; i++)
        out[i] = 20.0 + (double)(rng_next() % 1000) / 100.0;
}

int main(void) {
    time_t start = time(NULL);
    uint32_t iter = 0;
    config_t cfg;
    char last_line[160];
    char payload[200];
    char tmp[32];
    double samples[SAMPLE_COUNT];
    double sorted[SAMPLE_COUNT];
    unsigned char raw[SAMPLE_COUNT * 2];
    double sum, sq, mean, var, median;
    size_t i, lines;
    uint32_t crc;
    long left;
    char resp[MAX_RESP];

    rng_state = 0xc4c077392e1dULL ^ (uint64_t)start;
    crc_init();
    ensure_state_dir();

    memset(&cfg, 0, sizeof cfg);
    config_load(&cfg);
    if (cfg.count == 0) {
        config_set(&cfg, "device_id", DEVICE_ID);
        config_set(&cfg, "server", "172.50.0.1");
        config_set(&cfg, "sync_rev", "0");
        config_set(&cfg, "report_interval", "5");
        config_save(&cfg);
    }

    for (;;) {
        if (difftime(time(NULL), start) >= RUN_SECONDS)
            break;
        iter++;

        /* network: config synchronisation and connection probes */
        sync_config(&cfg, iter);
        probe_internal_tcp();

        /* CPU: generate readings, compute statistics and checksum */
        compute_samples(samples, SAMPLE_COUNT);
        memcpy(sorted, samples, sizeof sorted);
        qsort(sorted, SAMPLE_COUNT, sizeof sorted[0], cmp_double);
        median = sorted[SAMPLE_COUNT / 2];

        sum = 0.0;
        for (i = 0; i < SAMPLE_COUNT; i++)
            sum += samples[i];
        mean = sum / SAMPLE_COUNT;

        sq = 0.0;
        for (i = 0; i < SAMPLE_COUNT; i++)
            sq += (samples[i] - mean) * (samples[i] - mean);
        var = sq / SAMPLE_COUNT;

        for (i = 0; i < SAMPLE_COUNT; i++) {
            unsigned q = (unsigned)(samples[i] * 100.0);
            raw[2 * i] = (unsigned char)(q & 0xFF);
            raw[2 * i + 1] = (unsigned char)((q >> 8) & 0xFF);
        }
        crc = crc32_buf(raw, sizeof raw);

        /* network: telemetry datagram and HTTP requests */
        snprintf(payload, sizeof payload,
                 "dev=%s seq=%u mean=%.2f median=%.2f var=%.3f crc=%08x",
                 DEVICE_ID, (unsigned)iter, mean, median, var, (unsigned)crc);
        report_udp(payload);
        fetch_all_http();

        /* disk: rotate, append, read back, occasionally delete */
        rotate_log_if_needed();
        append_log(payload);
        lines = read_back_log(last_line, sizeof last_line);
        if (iter % 6 == 0)
            remove(LOG_OLD_PATH);

        snprintf(tmp, sizeof tmp, "%lu", (unsigned long)lines);
        config_set(&cfg, "log_lines", tmp);
        snprintf(tmp, sizeof tmp, "%u", (unsigned)iter);
        config_set(&cfg, "last_seq", tmp);
        config_save(&cfg);

        /* wait before the next iteration, without going past the run time */
        left = RUN_SECONDS - (long)difftime(time(NULL), start);
        if (left <= 0)
            break;
        sleep((unsigned int)(left < LOOP_SLEEP_SEC ? left : LOOP_SLEEP_SEC));
    }

    (void)resp;
    return 0;
}
