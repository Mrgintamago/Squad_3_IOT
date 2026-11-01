#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    5
#define CONNECT_TIMEOUT   2
#define IO_TIMEOUT_SEC    2
#define CONFIG_PATH       "/tmp/iot_sync.conf"
#define LOG_DIR           "/tmp/iot_telemetry"
#define LOG_PATH          "/tmp/iot_telemetry/readings.log"
#define LOG_ROTATED_PATH  "/tmp/iot_telemetry/readings.log.1"
#define STATE_PATH        "/tmp/iot_telemetry/state.bin"
#define ROTATE_BYTES      65536L
#define READINGS_PER_RUN  64
#define SEED_HEX          "fb228c1f1e5c"

#define STATE_MAGIC       0x494F5431u  /* "IOT1" */

static const char *internal_ips[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    unsigned long sample_count;
    unsigned long sync_interval;
    char server[64];
    char last_sync[32];
} device_config;

typedef struct {
    uint32_t magic;
    uint32_t iteration;
    uint32_t last_crc;
    uint32_t last_http_status;
} device_state;

static uint64_t rng_state = 1;

static uint64_t xorshift64(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static double random_unit(void)
{
    return (double)(xorshift64() % 1000000ULL) / 1000000.0;
}

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int bit;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (bit = 0; bit < 8; bit++) {
            if (crc & 1u)
                crc = (crc >> 1) ^ 0xEDB88320u;
            else
                crc >>= 1;
        }
    }
    return ~crc;
}

static void ensure_log_dir(void)
{
    if (mkdir(LOG_DIR, 0755) < 0 && errno != EEXIST) {
        /* Not fatal: the rest of the work can still proceed. */
    }
}

/* ---------- configuration sync ---------- */

static void config_defaults(device_config *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->sample_count = 0;
    cfg->sync_interval = 30;
    strncpy(cfg->server, "172.50.0.1", sizeof(cfg->server) - 1);
    strncpy(cfg->last_sync, "never", sizeof(cfg->last_sync) - 1);
}

static void config_load(device_config *cfg)
{
    FILE *fp;
    char line[256];

    config_defaults(cfg);

    fp = fopen(CONFIG_PATH, "r");
    if (!fp)
        return;

    while (fgets(line, sizeof(line), fp)) {
        char *eq = strchr(line, '=');
        char *nl;

        if (!eq)
            continue;
        *eq = '\0';
        eq++;
        nl = strchr(eq, '\n');
        if (nl)
            *nl = '\0';

        if (strcmp(line, "sample_count") == 0)
            cfg->sample_count = strtoul(eq, NULL, 10);
        else if (strcmp(line, "sync_interval") == 0)
            cfg->sync_interval = strtoul(eq, NULL, 10);
        else if (strcmp(line, "server") == 0)
            strncpy(cfg->server, eq, sizeof(cfg->server) - 1);
        else if (strcmp(line, "last_sync") == 0)
            strncpy(cfg->last_sync, eq, sizeof(cfg->last_sync) - 1);
    }
    fclose(fp);
}

static void config_save(const device_config *cfg)
{
    char tmp_path[128];
    FILE *fp;

    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", CONFIG_PATH);
    fp = fopen(tmp_path, "w");
    if (!fp)
        return;

    fprintf(fp, "sample_count=%lu\n", cfg->sample_count);
    fprintf(fp, "sync_interval=%lu\n", cfg->sync_interval);
    fprintf(fp, "server=%s\n", cfg->server);
    fprintf(fp, "last_sync=%s\n", cfg->last_sync);
    fclose(fp);

    rename(tmp_path, CONFIG_PATH);
}

static void config_sync(device_config *cfg)
{
    time_t now = time(NULL);
    struct tm tm_now;

    cfg->sample_count++;
    if (cfg->sync_interval < 10)
        cfg->sync_interval = 10;

    gmtime_r(&now, &tm_now);
    strftime(cfg->last_sync, sizeof(cfg->last_sync), "%Y-%m-%dT%H:%M:%SZ", &tm_now);

    config_save(cfg);
}

/* ---------- network helpers ---------- */

static int connect_with_timeout(const struct sockaddr *sa, socklen_t salen, int timeout_sec)
{
    int fd, flags, rc, sel;
    fd_set wfds;
    struct timeval tv;
    int err = 0;
    socklen_t errlen = sizeof(err);

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, salen);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;

        sel = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (sel <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &errlen);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    /* Return to blocking mode with bounded I/O timeouts. */
    fcntl(fd, F_SETFL, flags);
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    return fd;
}

static int tcp_probe(const char *ip, int port)
{
    struct sockaddr_in sa;
    int fd;

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = connect_with_timeout((struct sockaddr *)&sa, sizeof(sa), CONNECT_TIMEOUT);
    if (fd < 0)
        return -1;
    close(fd);
    return 0;
}

static void udp_send_telemetry(const char *ip, int port, const char *payload)
{
    struct sockaddr_in sa;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof(sa));

    close(fd);
}

/* Resolve host (numeric or name), connect, send a GET, return HTTP status code or -1. */
static int http_get(const char *host, const char *path)
{
    struct addrinfo hints, *res = NULL, *ai;
    char request[256];
    char reply[512];
    int fd = -1;
    int status = -1;
    ssize_t n;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return -1;

    for (ai = res; ai != NULL && fd < 0; ai = ai->ai_next)
        fd = connect_with_timeout(ai->ai_addr, ai->ai_addrlen, CONNECT_TIMEOUT);

    freeaddrinfo(res);
    if (fd < 0)
        return -1;

    snprintf(request, sizeof(request),
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-sync/1.0\r\nConnection: close\r\n\r\n",
             path, host);

    if (send(fd, request, strlen(request), 0) > 0) {
        n = recv(fd, reply, sizeof(reply) - 1, 0);
        if (n > 0) {
            reply[n] = '\0';
            if (strncmp(reply, "HTTP/", 5) == 0) {
                char *sp = strchr(reply, ' ');
                if (sp)
                    status = atoi(sp + 1);
            }
        }
    }

    close(fd);
    return status;
}

/* ---------- disk activity ---------- */

static void rotate_log_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && (long)st.st_size >= ROTATE_BYTES) {
        unlink(LOG_ROTATED_PATH);
        rename(LOG_PATH, LOG_ROTATED_PATH);
    }
}

static void append_readings_log(uint32_t iteration, const double *values, int count,
                                double mean, double stddev, uint32_t crc)
{
    FILE *fp = fopen(LOG_PATH, "a");
    int i;

    if (!fp)
        return;

    fprintf(fp, "iter=%lu n=%d mean=%.4f stddev=%.4f crc=%08lx\n",
            (unsigned long)iteration, count, mean, stddev, (unsigned long)crc);
    for (i = 0; i < count; i++)
        fprintf(fp, "  r%02d=%.4f\n", i, values[i]);
    fclose(fp);
}

static long count_log_lines(void)
{
    FILE *fp = fopen(LOG_PATH, "r");
    long lines = 0;
    int ch;

    if (!fp)
        return 0;
    while ((ch = fgetc(fp)) != EOF)
        if (ch == '\n')
            lines++;
    fclose(fp);
    return lines;
}

static uint32_t load_state(device_state *st)
{
    FILE *fp = fopen(STATE_PATH, "rb");

    memset(st, 0, sizeof(*st));
    st->magic = STATE_MAGIC;

    if (fp) {
        device_state tmp;
        if (fread(&tmp, sizeof(tmp), 1, fp) == 1 && tmp.magic == STATE_MAGIC)
            *st = tmp;
        fclose(fp);
    }
    return st->iteration;
}

static void save_state(const device_state *st)
{
    FILE *fp = fopen(STATE_PATH, "wb");

    if (!fp)
        return;
    fwrite(st, sizeof(*st), 1, fp);
    fclose(fp);
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    device_config cfg;
    device_state state;
    uint32_t iteration;
    double readings[READINGS_PER_RUN];
    char payload[256];
    char path[64];
    int i;

    rng_state = strtoull(SEED_HEX, NULL, 16);
    if (rng_state == 0)
        rng_state = 1;

    ensure_log_dir();
    config_load(&cfg);
    iteration = load_state(&state);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        double sum = 0.0, sq = 0.0, mean, var;
        uint32_t crc;
        unsigned char raw[READINGS_PER_RUN * sizeof(double)];
        int http_status = -1;
        time_t elapsed;
        unsigned int sleep_for;

        iteration++;

        /* Simulated sensor readings and simple statistics */
        for (i = 0; i < READINGS_PER_RUN; i++) {
            readings[i] = 20.0 + 5.0 * random_unit();
            sum += readings[i];
            sq += readings[i] * readings[i];
        }
        mean = sum / READINGS_PER_RUN;
        var = sq / READINGS_PER_RUN - mean * mean;
        if (var < 0.0)
            var = 0.0;

        memcpy(raw, readings, sizeof(readings));
        crc = crc32_buf(raw, sizeof(readings));

        rotate_log_if_needed();
        append_readings_log(iteration, readings, READINGS_PER_RUN, mean, var, crc);

        /* Configuration sync: read, modify, write back */
        config_sync(&cfg);

        /* UDP telemetry to internal collectors */
        snprintf(payload, sizeof(payload),
                 "{\"dev\":\"gw-%s\",\"seq\":%lu,\"mean\":%.3f,\"crc\":\"%08lx\"}",
                 SEED_HEX, (unsigned long)iteration, mean, (unsigned long)crc);
        udp_send_telemetry("172.50.0.1", 9999, payload);
        udp_send_telemetry("172.50.0.2", 9999, payload);

        /* TCP connection attempts and HTTP requests to internal addresses */
        for (i = 0; i < 3; i++) {
            tcp_probe(internal_ips[i], 8080);
        }
        http_status = http_get("192.168.1.1", "/status");

        /* DNS lookup and HTTP GET to external hosts; failures are ignored */
        for (i = 0; i < 3; i++) {
            snprintf(path, sizeof(path), "/");
            {
                int code = http_get(external_hosts[i], path);
                if (code > 0)
                    http_status = code;
            }
        }

        /* Read back the log to verify what was written */
        (void)count_log_lines();

        state.iteration = iteration;
        state.last_crc = crc;
        state.last_http_status = (uint32_t)(http_status < 0 ? 0 : http_status);
        save_state(&state);

        elapsed = time(NULL) - start;
        if (elapsed >= RUN_SECONDS)
            break;
        sleep_for = (unsigned int)(RUN_SECONDS - elapsed);
        if (sleep_for > LOOP_SLEEP_SEC)
            sleep_for = LOOP_SLEEP_SEC;
        sleep(sleep_for);
    }

    return 0;
}
