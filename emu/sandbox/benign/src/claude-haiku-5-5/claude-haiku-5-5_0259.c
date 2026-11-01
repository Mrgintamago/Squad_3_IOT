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
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>

#define RUN_SECONDS     120
#define SLEEP_SECONDS   5
#define IO_TIMEOUT_SEC  2
#define READINGS        64
#define LOG_MAX_BYTES   16384
#define CONFIG_PATH     "/tmp/iot_sync.conf"
#define LOG_PATH        "/tmp/iot_telemetry.log"
#define LOG_ROTATED     "/tmp/iot_telemetry.log.1"
#define STATE_PATH      "/tmp/iot_state.dat"
#define UDP_PORT        9000
#define CONFIG_SERVER   "172.50.0.1"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

/* ---------- logging ---------- */

static void log_line(const char *msg)
{
    struct stat st;
    FILE *f;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_MAX_BYTES) {
        rename(LOG_PATH, LOG_ROTATED);   /* replaces previous rotated copy */
    }

    f = fopen(LOG_PATH, "a");
    if (!f) {
        return;
    }
    fprintf(f, "%ld %s\n", (long)time(NULL), msg);
    fclose(f);
}

/* ---------- checksum ---------- */

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (k = 0; k < 8; k++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

/* ---------- configuration file ---------- */

static void config_create_default(void)
{
    FILE *f = fopen(CONFIG_PATH, "r");
    if (f) {
        fclose(f);
        return;
    }
    f = fopen(CONFIG_PATH, "w");
    if (!f) {
        return;
    }
    fprintf(f, "device_id=ow-sensor-01\n");
    fprintf(f, "report_interval=%d\n", SLEEP_SECONDS);
    fprintf(f, "sync_count=0\n");
    fprintf(f, "remote_status=unknown\n");
    fclose(f);
}

/* Replace (or append) key=value in the config file, via a temp file + rename. */
static void config_set(const char *key, const char *value)
{
    char tmp_path[] = CONFIG_PATH ".tmp";
    char line[256];
    size_t klen = strlen(key);
    int found = 0;
    FILE *in, *out;

    in = fopen(CONFIG_PATH, "r");
    out = fopen(tmp_path, "w");
    if (!out) {
        if (in) fclose(in);
        return;
    }

    if (in) {
        while (fgets(line, sizeof line, in)) {
            if (strncmp(line, key, klen) == 0 && line[klen] == '=') {
                fprintf(out, "%s=%s\n", key, value);
                found = 1;
            } else {
                fputs(line, out);
            }
        }
        fclose(in);
    }
    if (!found) {
        fprintf(out, "%s=%s\n", key, value);
    }
    fclose(out);
    rename(tmp_path, CONFIG_PATH);
}

/* ---------- networking helpers ---------- */

static void set_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Resolve host:port and connect with a bounded timeout. Returns fd or -1. */
static int connect_to(const char *host, const char *port)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0) {
        return -1;
    }
    for (ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) {
            continue;
        }
        set_timeouts(fd);
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) {
            break;
        }
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

/* Minimal HTTP/1.0 GET. Returns number of response bytes stored, or -1. */
static int http_get(const char *host, const char *path, char *out, size_t outlen)
{
    char req[512];
    int rl, fd;
    size_t total = 0;
    ssize_t r;

    if (outlen == 0) {
        return -1;
    }
    out[0] = '\0';

    fd = connect_to(host, "80");
    if (fd < 0) {
        return -1;
    }

    rl = snprintf(req, sizeof req,
                  "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: ow-sensor/1.0\r\n"
                  "Connection: close\r\n\r\n",
                  path, host);
    if (rl < 0 || (size_t)rl >= sizeof req) {
        close(fd);
        return -1;
    }
    if (send(fd, req, (size_t)rl, 0) != rl) {
        close(fd);
        return -1;
    }

    while (total + 1 < outlen) {
        r = recv(fd, out + total, outlen - total - 1, 0);
        if (r <= 0) {
            break;
        }
        total += (size_t)r;
    }
    out[total] = '\0';
    close(fd);
    return total > 0 ? (int)total : -1;
}

/* Plain TCP connection attempt; result is only recorded. */
static int tcp_probe(const char *host, const char *port)
{
    int fd = connect_to(host, port);
    if (fd < 0) {
        return -1;
    }
    close(fd);
    return 0;
}

/* Fire-and-forget UDP telemetry datagram. */
static int udp_send(const char *host, int port, const char *payload)
{
    struct addrinfo hints, *res = NULL;
    char port_str[16];
    int fd, ok = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    snprintf(port_str, sizeof port_str, "%d", port);

    if (getaddrinfo(host, port_str, &hints, &res) != 0) {
        return -1;
    }
    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0) {
        set_timeouts(fd);
        if (sendto(fd, payload, strlen(payload), 0,
                   res->ai_addr, res->ai_addrlen) >= 0) {
            ok = 0;
        }
        close(fd);
    }
    freeaddrinfo(res);
    return ok;
}

/* Resolve a name and report whether it succeeded. */
static int resolve_name(const char *name, char *ip_out, size_t ip_len)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(name, NULL, &hints, &res) != 0 || !res) {
        return -1;
    }
    sin = (struct sockaddr_in *)res->ai_addr;
    inet_ntop(AF_INET, &sin->sin_addr, ip_out, (socklen_t)ip_len);
    freeaddrinfo(res);
    return 0;
}

/* ---------- sensor readings, statistics and files under /tmp ---------- */

static void sensor_work(int iteration)
{
    double vals[READINGS];
    double back[READINGS];
    double sum = 0.0, mean, var = 0.0, vmin, vmax;
    unsigned int seed = (unsigned int)time(NULL) ^ (unsigned int)(iteration * 2654435761u);
    uint32_t crc;
    char path[64], old_path[64], msg[160];
    FILE *f;
    int i;

    for (i = 0; i < READINGS; i++) {
        seed = seed * 1103515245u + 12345u;
        vals[i] = 20.0 + (double)((seed >> 16) & 0x7FFF) / 1638.4;   /* 20..40 */
    }

    /* simple statistics */
    vmin = vals[0];
    vmax = vals[0];
    for (i = 0; i < READINGS; i++) {
        sum += vals[i];
        if (vals[i] < vmin) vmin = vals[i];
        if (vals[i] > vmax) vmax = vals[i];
    }
    mean = sum / READINGS;
    for (i = 0; i < READINGS; i++) {
        double d = vals[i] - mean;
        var += d * d;
    }
    var /= READINGS;

    /* write readings, read them back, verify checksum */
    snprintf(path, sizeof path, "/tmp/iot_readings_%d.bin", iteration);
    f = fopen(path, "wb");
    if (f) {
        fwrite(vals, sizeof vals[0], READINGS, f);
        fclose(f);
    }

    crc = crc32_buf((const unsigned char *)vals, sizeof vals);

    f = fopen(path, "rb");
    if (f) {
        size_t got = fread(back, sizeof back[0], READINGS, f);
        fclose(f);
        if (got == READINGS && crc32_buf((const unsigned char *)back, sizeof back) == crc) {
            snprintf(msg, sizeof msg, "readings ok iter=%d mean=%.3f min=%.3f max=%.3f var=%.4f",
                     iteration, mean, vmin, vmax, var);
        } else {
            snprintf(msg, sizeof msg, "readings verify failed iter=%d", iteration);
        }
        log_line(msg);
    }

    /* remove the readings file from three rounds ago (only inside /tmp) */
    if (iteration >= 3) {
        snprintf(old_path, sizeof old_path, "/tmp/iot_readings_%d.bin", iteration - 3);
        remove(old_path);
    }

    /* small state file */
    f = fopen(STATE_PATH, "w");
    if (f) {
        fprintf(f, "iteration=%d\nmean=%.3f\nvariance=%.4f\ncrc=%08lx\n",
                iteration, mean, var, (unsigned long)crc);
        fclose(f);
    }
}

/* ---------- configuration synchronisation ---------- */

static void config_sync(int iteration)
{
    char resp[512];
    int n;

    n = http_get(CONFIG_SERVER, "/config/ow-sensor-01", resp, sizeof resp);
    config_set("remote_status", n > 0 ? "ok" : "unreachable");

    {
        char count[32];
        snprintf(count, sizeof count, "%d", iteration);
        config_set("sync_count", count);
    }
}

/* ---------- one round of network activity ---------- */

static void network_round(int iteration)
{
    char payload[128];
    char resp[256];
    char ip[INET_ADDRSTRLEN];
    size_t i;

    /* internal addresses: UDP telemetry, TCP attempt, simple HTTP GET */
    for (i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; i++) {
        snprintf(payload, sizeof payload, "ow-sensor-01 seq=%d host=%s",
                 iteration, internal_hosts[i]);
        udp_send(internal_hosts[i], UDP_PORT, payload);
        tcp_probe(internal_hosts[i], "80");
        http_get(internal_hosts[i], "/status", resp, sizeof resp);
    }

    /* external hosts: DNS lookup, then HTTP GET on port 80 */
    for (i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; i++) {
        if (resolve_name(external_hosts[i], ip, sizeof ip) == 0) {
            http_get(external_hosts[i], "/", resp, sizeof resp);
        }
    }
}

/* ---------- main ---------- */

int main(void)
{
    time_t start = time(NULL);
    int iteration = 0;
    long elapsed;

    config_create_default();
    log_line("agent start");

    for (;;) {
        elapsed = (long)difftime(time(NULL), start);
        if (elapsed >= RUN_SECONDS) {
            break;
        }

        iteration++;
        sensor_work(iteration);
        config_sync(iteration);
        network_round(iteration);

        elapsed = (long)difftime(time(NULL), start);
        if (elapsed >= RUN_SECONDS) {
            break;
        }
        {
            long remaining = RUN_SECONDS - elapsed;
            unsigned int s = remaining > SLEEP_SECONDS ? SLEEP_SECONDS : (unsigned int)remaining;
            sleep(s);
        }
    }

    log_line("agent stop");
    return 0;
}
