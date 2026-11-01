#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS        120
#define LOOP_SLEEP_SEC     2
#define CONNECT_TIMEOUT_S  2
#define IO_TIMEOUT_S       2
#define MAX_MISSED         5
#define N_SAMPLES          16

#define CONTROLLER_IP      "172.50.0.1"
#define TELEMETRY_PORT     8883
#define BROKER_IP          "172.50.0.2"
#define BROKER_PORT        1883
#define GATEWAY_IP         "192.168.1.1"
#define HTTP_PORT          80

#define LOG_PATH           "/tmp/iot_telemetry.log"
#define LOG_ROLL_PATH      "/tmp/iot_telemetry.log.1"
#define STATE_PATH         "/tmp/iot_state.dat"
#define LOG_ROLL_BYTES     4096L

static const char *external_hosts[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

static uint32_t lcg_state = 1u;

/* ---------- CPU work: checksum, sensor simulation, parsing ---------- */

static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= buf[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
    }
    return ~crc;
}

static double lcg_next(void)
{
    lcg_state = lcg_state * 1103515245u + 12345u;
    return ((lcg_state >> 16) & 0x7FFFu) / 32767.0;
}

/* Fills csv with "index,value" lines. Returns number of samples written. */
static int make_readings(uint32_t seq, char *csv, size_t csvlen)
{
    size_t off = 0;
    int i;

    lcg_state ^= seq * 2654435761u;
    for (i = 0; i < N_SAMPLES; i++) {
        double v = 20.0 + 5.0 * lcg_next();
        int w = snprintf(csv + off, csvlen - off, "%d,%.3f\n", i, v);
        if (w < 0 || (size_t)w >= csvlen - off)
            break;
        off += (size_t)w;
    }
    csv[off] = '\0';
    return i;
}

/* Parses the CSV back and computes mean and variance. Returns sample count. */
static int parse_stats(const char *csv, double *mean, double *var)
{
    double sum = 0.0, sq = 0.0;
    int n = 0;
    const char *p = csv;

    while (*p) {
        char *end = NULL;
        const char *comma = strchr(p, ',');
        double v;

        if (!comma)
            break;
        v = strtod(comma + 1, &end);
        if (end == comma + 1)
            break;

        sum += v;
        sq += v * v;
        n++;

        p = strchr(end, '\n');
        if (!p)
            break;
        p++;
    }

    if (n == 0) {
        *mean = 0.0;
        *var = 0.0;
        return 0;
    }
    *mean = sum / n;
    *var = sq / n - (*mean) * (*mean);
    if (*var < 0.0)
        *var = 0.0;
    return n;
}

/* ---------- Disk: log append, rotation, readback, state file ---------- */

static void append_log(const char *line)
{
    struct stat st;
    FILE *fp;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROLL_BYTES) {
        remove(LOG_ROLL_PATH);
        rename(LOG_PATH, LOG_ROLL_PATH);
    }

    fp = fopen(LOG_PATH, "a");
    if (!fp)
        return;
    fprintf(fp, "%ld %s\n", (long)time(NULL), line);
    fclose(fp);
}

/* Reads the tail of the log back and returns its checksum. */
static uint32_t readback_log_crc(void)
{
    unsigned char buf[LOG_ROLL_BYTES];
    FILE *fp;
    long size, off;
    size_t n;

    fp = fopen(LOG_PATH, "r");
    if (!fp)
        return 0;

    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return 0;
    }
    size = ftell(fp);
    off = (size > LOG_ROLL_BYTES) ? size - LOG_ROLL_BYTES : 0;
    fseek(fp, off, SEEK_SET);

    n = fread(buf, 1, sizeof buf, fp);
    fclose(fp);
    return crc32_buf(buf, n);
}

static void save_state(uint32_t seq, int missed, uint32_t crc)
{
    FILE *fp = fopen(STATE_PATH, "w");

    if (!fp)
        return;
    fprintf(fp, "seq=%u\nmissed=%d\ncrc=%08x\n", seq, missed, crc);
    fclose(fp);
}

static void load_state(uint32_t *seq, int *missed)
{
    FILE *fp = fopen(STATE_PATH, "r");
    unsigned int s = 0;
    int m = 0;

    if (!fp)
        return;
    if (fscanf(fp, "seq=%u\nmissed=%d", &s, &m) == 2) {
        *seq = (uint32_t)s;
        *missed = m;
    }
    fclose(fp);
}

/* ---------- Network helpers (all with timeouts) ---------- */

static void set_io_timeout(int fd, int secs)
{
    struct timeval tv;

    tv.tv_sec = secs;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Non-blocking TCP connect bounded by CONNECT_TIMEOUT_S. Returns fd or -1. */
static int tcp_connect_ip(const char *ip, int port)
{
    struct sockaddr_in sa;
    fd_set wfds;
    struct timeval tv;
    socklen_t elen = sizeof(int);
    int fd, flags, rc, err = 0;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((unsigned short)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = CONNECT_TIMEOUT_S;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    set_io_timeout(fd, IO_TIMEOUT_S);
    return fd;
}

/* Sends a UDP heartbeat and waits briefly for a reply. Returns 1 if replied. */
static int udp_exchange(const char *ip, int port, const char *msg,
                        char *reply, size_t rlen)
{
    struct sockaddr_in sa;
    ssize_t n;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return 0;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((unsigned short)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return 0;
    }

    set_io_timeout(fd, IO_TIMEOUT_S);

    if (sendto(fd, msg, strlen(msg), 0,
               (struct sockaddr *)&sa, sizeof sa) < 0) {
        close(fd);
        return 0;
    }

    n = recvfrom(fd, reply, rlen - 1, 0, NULL, NULL);
    close(fd);
    if (n <= 0)
        return 0;

    reply[n] = '\0';
    return 1;
}

/* Minimal HTTP/1.1 GET. Returns status code, or -1 on failure. */
static int http_get(const char *ip, int port, const char *host, const char *path)
{
    char req[256], buf[256];
    size_t total = 0;
    ssize_t n;
    int fd, len, status = -1;

    fd = tcp_connect_ip(ip, port);
    if (fd < 0)
        return -1;

    len = snprintf(req, sizeof req,
                   "GET %s HTTP/1.1\r\nHost: %s\r\n"
                   "User-Agent: iot-telemetry/1.0\r\n"
                   "Connection: close\r\n\r\n",
                   path, host);
    if (len < 0 || (size_t)len >= sizeof req) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)len, 0) != len) {
        close(fd);
        return -1;
    }

    while (total < sizeof buf - 1) {
        n = recv(fd, buf + total, sizeof buf - 1 - total, 0);
        if (n <= 0)
            break;
        total += (size_t)n;
    }
    close(fd);

    if (total > 0) {
        buf[total] = '\0';
        if (sscanf(buf, "HTTP/%*d.%*d %d", &status) != 1)
            status = -1;
    }
    return status;
}

/* Resolves an IPv4 address. getaddrinfo is bounded by the libc resolver timeout. */
static int resolve_ipv4(const char *name, char *ip, size_t iplen)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(name, NULL, &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;

    sin = (struct sockaddr_in *)res->ai_addr;
    if (!inet_ntop(AF_INET, &sin->sin_addr, ip, (socklen_t)iplen)) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

/* ---------- Main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    uint32_t seq = 0, crc = 0;
    int missed = 0, ext_idx = 0;
    int nsamples, status, fd, hb_ok;
    double mean = 0.0, var = 0.0;
    char csv[512], line[256], reply[64], payload[256];
    char ext_ip[INET_ADDRSTRLEN];

    signal(SIGPIPE, SIG_IGN);
    load_state(&seq, &missed);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        seq++;

        /* CPU work: readings, parsing, checksum */
        make_readings(seq, csv, sizeof csv);
        nsamples = parse_stats(csv, &mean, &var);
        crc = crc32_buf((const unsigned char *)csv, strlen(csv));

        /* Heartbeat to controller; track missed replies */
        snprintf(payload, sizeof payload,
                 "HB seq=%u crc=%08x missed=%d", seq, crc, missed);
        hb_ok = udp_exchange(CONTROLLER_IP, TELEMETRY_PORT,
                             payload, reply, sizeof reply);
        if (hb_ok)
            missed = 0;
        else
            missed++;

        if (missed >= MAX_MISSED)
            append_log("controller unresponsive, telemetry throttled");

        /* Internal TCP connection attempt to broker */
        fd = tcp_connect_ip(BROKER_IP, BROKER_PORT);
        if (fd >= 0)
            close(fd);

        /* Internal HTTP status request to gateway */
        status = http_get(GATEWAY_IP, HTTP_PORT, GATEWAY_IP, "/status");

        /* External: resolve and fetch one host per iteration, round-robin */
        if (resolve_ipv4(external_hosts[ext_idx], ext_ip, sizeof ext_ip) == 0)
            http_get(ext_ip, HTTP_PORT, external_hosts[ext_idx], "/");
        ext_idx = (ext_idx + 1) % (int)N_EXTERNAL;

        /* Disk: log entry, readback, state file */
        snprintf(line, sizeof line,
                 "seq=%u n=%d mean=%.3f var=%.4f crc=%08x hb=%d gw=%d",
                 seq, nsamples, mean, var, crc, hb_ok, status);
        append_log(line);
        crc = readback_log_crc();
        save_state(seq, missed, crc);

        sleep(LOOP_SLEEP_SEC);
    }

    /* Cleanup: only files this program created in /tmp */
    remove(LOG_ROLL_PATH);
    remove(LOG_PATH);
    return 0;
}
