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
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS          120
#define IO_TIMEOUT_SEC       2
#define CONNECT_TIMEOUT_SEC  2
#define HTTP_PORT            80
#define TELEMETRY_PORT       5140
#define BUF_SIZE             512
#define READINGS_PER_CYCLE   16
#define READINGS_MAX_LINES   200
#define LOG_ROTATE_BYTES     4096

#define CONFIG_PATH      "/tmp/telemetry_sync.conf"
#define CONFIG_TMP_PATH  "/tmp/telemetry_sync.conf.tmp"
#define LOG_PATH         "/tmp/telemetry.log"
#define LOG_ROTATED_PATH "/tmp/telemetry.log.1"
#define READINGS_PATH    "/tmp/telemetry_readings.dat"
#define STATE_PATH       "/tmp/telemetry_state.bin"

static const char *variation_seed = "ca309a9644fc";

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])

static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    char device_id[32];
    unsigned long sync_count;
    long last_sync;
    unsigned int sample_interval;
} device_cfg;

typedef struct {
    unsigned long cycle;
    uint32_t crc;
    double mean;
} sensor_state;

static uint32_t prng_state = 1;

static uint32_t prng_next(void)
{
    prng_state ^= prng_state << 13;
    prng_state ^= prng_state >> 17;
    prng_state ^= prng_state << 5;
    return prng_state;
}

static uint32_t hash_string(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    return h ? h : 1u;
}

static uint32_t crc32_buf(const unsigned char *data, size_t len)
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

/* ---------- logging and rotation (all paths under /tmp) ---------- */

static void append_log(const char *msg)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%ld %s\n", (long)time(NULL), msg);
    fclose(f);
}

static void rotate_log_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) != 0)
        return;
    if (st.st_size < LOG_ROTATE_BYTES)
        return;
    remove(LOG_ROTATED_PATH);
    if (rename(LOG_PATH, LOG_ROTATED_PATH) == 0)
        append_log("log rotated");
}

/* ---------- configuration sync ---------- */

static void cfg_defaults(device_cfg *c)
{
    snprintf(c->device_id, sizeof c->device_id, "dev-%s", variation_seed);
    c->sync_count = 0;
    c->last_sync = 0;
    c->sample_interval = 5;
}

static void cfg_load(device_cfg *c)
{
    char line[128];
    FILE *f;

    cfg_defaults(c);
    f = fopen(CONFIG_PATH, "r");
    if (!f)
        return;

    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        char *val;
        unsigned long v;

        if (!eq)
            continue;
        *eq = '\0';
        val = eq + 1;
        val[strcspn(val, "\r\n")] = '\0';

        if (strcmp(line, "device_id") == 0) {
            snprintf(c->device_id, sizeof c->device_id, "%s", val);
        } else if (strcmp(line, "sync_count") == 0) {
            c->sync_count = strtoul(val, NULL, 10);
        } else if (strcmp(line, "last_sync") == 0) {
            c->last_sync = strtol(val, NULL, 10);
        } else if (strcmp(line, "sample_interval") == 0) {
            v = strtoul(val, NULL, 10);
            if (v >= 1 && v <= 60)
                c->sample_interval = (unsigned int)v;
        }
    }
    fclose(f);
}

static int cfg_save(const device_cfg *c)
{
    FILE *f = fopen(CONFIG_TMP_PATH, "w");
    if (!f)
        return -1;
    fprintf(f, "device_id=%s\nsync_count=%lu\nlast_sync=%ld\nsample_interval=%u\n",
            c->device_id, c->sync_count, c->last_sync, c->sample_interval);
    if (fclose(f) != 0)
        return -1;
    return rename(CONFIG_TMP_PATH, CONFIG_PATH);
}

static void do_config_sync(device_cfg *c)
{
    device_cfg disk;

    /* Read the current file, merge local state, write back atomically. */
    cfg_load(&disk);
    if (disk.sync_count > c->sync_count)
        c->sync_count = disk.sync_count;

    c->sync_count++;
    c->last_sync = (long)time(NULL);

    if (cfg_save(c) != 0)
        append_log("config save failed");
    else
        append_log("config synced");
}

/* ---------- networking (short timeouts, failures are quiet) ---------- */

static void set_fd_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int tcp_connect_timeout(const struct sockaddr *sa, socklen_t salen)
{
    int fd, flags, rc, err;
    socklen_t errlen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, salen);
    if (rc != 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = CONNECT_TIMEOUT_SEC;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }
        err = 0;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &errlen);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    set_fd_timeouts(fd);
    return fd;
}

static int tcp_probe_ipv4(const char *ip)
{
    struct sockaddr_in sin;
    int fd;

    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = htons(HTTP_PORT);
    if (inet_pton(AF_INET, ip, &sin.sin_addr) != 1)
        return -1;

    fd = tcp_connect_timeout((struct sockaddr *)&sin, sizeof sin);
    if (fd < 0)
        return -1;
    close(fd);
    return 0;
}

static int udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sin;
    int fd;
    ssize_t n;

    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sin.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    set_fd_timeouts(fd);

    n = sendto(fd, payload, strlen(payload), 0,
               (struct sockaddr *)&sin, sizeof sin);
    close(fd);
    return n < 0 ? -1 : 0;
}

static int resolve_ipv4(const char *host, struct in_addr *out)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    /* Resolver timeouts from resolv.conf bound this call. */
    rc = getaddrinfo(host, NULL, &hints, &res);
    if (rc != 0 || !res)
        return -1;

    *out = ((struct sockaddr_in *)res->ai_addr)->sin_addr;
    freeaddrinfo(res);
    return 0;
}

/* Returns the HTTP status code, or -1 on any failure. */
static int http_get(const char *host_header, struct in_addr addr)
{
    struct sockaddr_in sin;
    char req[256], resp[BUF_SIZE];
    int fd, n, status = 0;
    ssize_t got;

    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = htons(HTTP_PORT);
    sin.sin_addr = addr;

    fd = tcp_connect_timeout((struct sockaddr *)&sin, sizeof sin);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET / HTTP/1.0\r\nHost: %s\r\n"
                 "User-Agent: telemetry-sync/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 host_header);
    if (n <= 0 || (size_t)n >= sizeof req) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)n, 0) < 0) {
        close(fd);
        return -1;
    }

    got = recv(fd, resp, sizeof resp - 1, 0);
    close(fd);
    if (got <= 0)
        return -1;

    resp[got] = '\0';
    if (sscanf(resp, "HTTP/%*s %d", &status) != 1)
        return -1;
    return status;
}

static void do_network_cycle(const device_cfg *c, unsigned long cycle)
{
    char payload[BUF_SIZE], msg[128];
    struct in_addr addr;
    size_t i;
    int status;

    /* UDP telemetry and TCP attempts to internal endpoints. */
    for (i = 0; i < N_INTERNAL; i++) {
        snprintf(payload, sizeof payload, "dev=%s seq=%lu t=%ld val=%u\n",
                 c->device_id, cycle, (long)time(NULL),
                 (unsigned int)(prng_next() % 1000));
        udp_telemetry(internal_hosts[i], payload);
        tcp_probe_ipv4(internal_hosts[i]);
    }

    /* One simple HTTP request to an internal endpoint, rotating each cycle. */
    if (inet_pton(AF_INET, internal_hosts[cycle % N_INTERNAL], &addr) == 1) {
        status = http_get(internal_hosts[cycle % N_INTERNAL], addr);
        snprintf(msg, sizeof msg, "internal http %s status=%d",
                 internal_hosts[cycle % N_INTERNAL], status);
        append_log(msg);
    }

    /* DNS lookup then HTTP GET for one external host per cycle. */
    {
        const char *host = external_hosts[cycle % N_EXTERNAL];
        if (resolve_ipv4(host, &addr) == 0) {
            status = http_get(host, addr);
            snprintf(msg, sizeof msg, "external http %s status=%d", host, status);
        } else {
            snprintf(msg, sizeof msg, "dns lookup failed for %s", host);
        }
        append_log(msg);
    }
}

/* ---------- sensor readings, disk work and CPU work ---------- */

/* Reads readings back and returns the sample count; computes mean and variance. */
static size_t readings_stats(double *mean, double *var)
{
    FILE *f;
    char line[64];
    long ts;
    double v, sum = 0.0, sumsq = 0.0;
    size_t n = 0;

    *mean = 0.0;
    *var = 0.0;

    f = fopen(READINGS_PATH, "r");
    if (!f)
        return 0;

    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "%ld %lf", &ts, &v) == 2) {
            sum += v;
            sumsq += v * v;
            n++;
        }
    }
    fclose(f);

    if (n > 0) {
        *mean = sum / (double)n;
        *var = sumsq / (double)n - (*mean) * (*mean);
        if (*var < 0.0)
            *var = 0.0;
    }
    return n;
}

static void do_sensor_cycle(unsigned long cycle)
{
    unsigned char buf[BUF_SIZE];
    double vals[READINGS_PER_CYCLE];
    double mean, var;
    size_t count, i;
    uint32_t crc;
    sensor_state st, check;
    FILE *f;
    char msg[160];

    /* Synthetic sensor data and checksum work. */
    for (i = 0; i < sizeof buf; i++)
        buf[i] = (unsigned char)(prng_next() & 0xFFu);
    for (i = 0; i < READINGS_PER_CYCLE; i++)
        vals[i] = 20.0 + (double)(prng_next() % 1000u) / 100.0;
    crc = crc32_buf(buf, sizeof buf);

    /* Append readings to /tmp. */
    f = fopen(READINGS_PATH, "a");
    if (f) {
        for (i = 0; i < READINGS_PER_CYCLE; i++)
            fprintf(f, "%ld %.2f\n", (long)time(NULL), vals[i]);
        fclose(f);
    }

    count = readings_stats(&mean, &var);
    if (count > READINGS_MAX_LINES)
        remove(READINGS_PATH);

    /* Write a small state file and read it back to verify it. */
    st.cycle = cycle;
    st.crc = crc;
    st.mean = mean;
    f = fopen(STATE_PATH, "wb");
    if (f) {
        fwrite(&st, sizeof st, 1, f);
        fclose(f);
    }
    f = fopen(STATE_PATH, "rb");
    if (f) {
        if (fread(&check, sizeof check, 1, f) == 1 && check.cycle == cycle)
            ;
        fclose(f);
    }

    snprintf(msg, sizeof msg, "cycle=%lu crc=%08lx count=%lu mean=%.2f var=%.4f",
             cycle, (unsigned long)crc, (unsigned long)count, mean, var);
    append_log(msg);
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    device_cfg cfg;
    unsigned long cycle = 0;
    long elapsed, remaining;
    unsigned int nap;

    signal(SIGPIPE, SIG_IGN);
    prng_state = hash_string(variation_seed);

    cfg_load(&cfg);
    append_log("telemetry sync start");

    for (;;) {
        elapsed = (long)(time(NULL) - start);
        if (elapsed >= RUN_SECONDS)
            break;

        cycle++;
        do_sensor_cycle(cycle);
        do_network_cycle(&cfg, cycle);
        do_config_sync(&cfg);
        rotate_log_if_needed();

        remaining = RUN_SECONDS - (long)(time(NULL) - start);
        if (remaining <= 0)
            break;

        nap = cfg.sample_interval;
        if ((long)nap > remaining)
            nap = (unsigned int)remaining;
        sleep(nap);
    }

    append_log("telemetry sync stop");
    return 0;
}
