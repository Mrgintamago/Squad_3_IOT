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

#define RUN_SECONDS        120
#define MAX_SLEEP          5
#define CONNECT_TIMEOUT    2
#define IO_TIMEOUT         2
#define HTTP_MAX_BYTES     65536
#define ROTATE_BYTES       4096
#define READINGS_PER_ITER  16
#define CPU_ROUNDS         4000
#define SEED_VALUE         0xf68720760ca1ULL

#define LOG_PATH           "/tmp/iot_telemetry.log"
#define READINGS_PATH      "/tmp/iot_readings.dat"
#define STATE_PATH         "/tmp/iot_state.cfg"
#define MANIFEST_TMP       "/tmp/iot_fw_manifest.tmp"

#define TELEMETRY_PORT     "5514"
#define MQTT_PORT          "1883"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL ((int)(sizeof internal_hosts / sizeof internal_hosts[0]))
#define N_EXTERNAL ((int)(sizeof external_hosts / sizeof external_hosts[0]))

static const char *manifest_host = "example.com";
static const char *manifest_path = "/firmware/manifest.json";

static time_t g_deadline;
static uint32_t g_rng;

/* ---------- small PRNG (xorshift32) ---------- */

static uint32_t rng_next(void)
{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 17;
    g_rng ^= g_rng << 5;
    return g_rng;
}

/* ---------- CRC-32 (bitwise, no table) ---------- */

static uint32_t crc32_bytes(uint32_t crc, const unsigned char *p, size_t n)
{
    int k;
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
    }
    return ~crc;
}

/* ---------- logging ---------- */

static void log_line(const char *msg)
{
    char line[256];
    int n = snprintf(line, sizeof line, "%ld %s\n", (long)time(NULL), msg);
    int fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0600);

    if (fd < 0)
        return;
    if (n > 0) {
        ssize_t w = write(fd, line, (size_t)n);
        (void)w;
    }
    close(fd);
}

static void rotate_if_needed(const char *path)
{
    struct stat st;
    char rotated[128];

    if (stat(path, &st) != 0 || st.st_size < ROTATE_BYTES)
        return;
    snprintf(rotated, sizeof rotated, "%s.1", path);
    remove(rotated);
    rename(path, rotated);
}

/* ---------- networking helpers ---------- */

static void set_timeouts(int fd)
{
    struct timeval tv;

    tv.tv_sec = IO_TIMEOUT;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, len);
    if (rc < 0) {
        fd_set wfds;
        struct timeval tv;
        int err = 0;
        socklen_t el = sizeof err;

        if (errno != EINPROGRESS)
            return -1;

        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0)
            return -1;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err)
            return -1;
    }

    fcntl(fd, F_SETFL, flags);
    return 0;
}

/* Resolve host:port (IPv4) and connect with a bounded timeout. */
static int open_conn(const char *host, const char *port, int socktype)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = socktype;

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        set_timeouts(fd);
        if (connect_timeout(fd, ai->ai_addr, ai->ai_addrlen, CONNECT_TIMEOUT) == 0)
            break;
        close(fd);
        fd = -1;
    }

    freeaddrinfo(res);
    return fd;
}

static void resolve_log(const char *host)
{
    struct addrinfo hints, *res = NULL;
    char ip[INET_ADDRSTRLEN];
    char msg[256];

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res) {
        snprintf(msg, sizeof msg, "dns %s: no answer", host);
    } else {
        struct sockaddr_in *sin = (struct sockaddr_in *)res->ai_addr;
        inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof ip);
        snprintf(msg, sizeof msg, "dns %s -> %s", host, ip);
    }

    if (res)
        freeaddrinfo(res);
    log_line(msg);
}

static void udp_telemetry(const char *ip, unsigned long seq)
{
    char payload[64];
    int n = snprintf(payload, sizeof payload, "TLM seq=%lu dev=owrt-sensor\n", seq);
    int fd = open_conn(ip, TELEMETRY_PORT, SOCK_DGRAM);

    if (fd < 0)
        return;
    if (n > 0)
        send(fd, payload, (size_t)n, 0);
    close(fd);
}

static void tcp_probe(const char *ip)
{
    int fd = open_conn(ip, MQTT_PORT, SOCK_STREAM);

    if (fd >= 0)
        close(fd);
}

/* Simple HTTP/1.0 GET. Returns bytes received, or -1 on connection failure. */
static long http_get(const char *host, const char *path, const char *save_to)
{
    char req[256];
    char buf[1024];
    long total = 0;
    ssize_t r;
    int n, fd;
    FILE *out = NULL;

    fd = open_conn(host, "80", SOCK_STREAM);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: owrt-iot/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n <= 0 || send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    if (save_to)
        out = fopen(save_to, "wb");

    while (total < HTTP_MAX_BYTES && (r = recv(fd, buf, sizeof buf, 0)) > 0) {
        total += (long)r;
        if (out)
            fwrite(buf, 1, (size_t)r, out);
    }

    if (out)
        fclose(out);
    close(fd);
    return total;
}

/* Downloads only the manifest into a temporary file; never touches firmware. */
static void check_firmware_manifest(void)
{
    char body[1024];
    char msg[160];
    const char *p;
    size_t n;
    FILE *f;
    long got = http_get(manifest_host, manifest_path, MANIFEST_TMP);

    if (got <= 0) {
        log_line("fw manifest: unavailable");
        remove(MANIFEST_TMP);
        return;
    }

    f = fopen(MANIFEST_TMP, "rb");
    if (!f)
        return;
    n = fread(body, 1, sizeof body - 1, f);
    fclose(f);
    body[n] = '\0';

    p = strstr(body, "\"version\"");
    if (p)
        snprintf(msg, sizeof msg, "fw manifest: version field present (%.40s)", p);
    else
        snprintf(msg, sizeof msg, "fw manifest: no version field");
    log_line(msg);

    remove(MANIFEST_TMP);
}

/* ---------- readings file: write, read back, statistics ---------- */

static void write_readings(void)
{
    FILE *f = fopen(READINGS_PATH, "a");
    int i;

    if (!f)
        return;
    for (i = 0; i < READINGS_PER_ITER; i++) {
        double v = 20.0 + (double)(rng_next() % 2000U) / 100.0;
        fprintf(f, "%ld,%.3f\n", (long)time(NULL), v);
    }
    fclose(f);
}

static uint32_t analyze_readings(double *mean_out, double *var_out, int *count_out)
{
    FILE *f = fopen(READINGS_PATH, "r");
    char line[64];
    double sum = 0.0, sumsq = 0.0;
    int count = 0;
    uint32_t crc = 0;

    *mean_out = 0.0;
    *var_out = 0.0;
    *count_out = 0;
    if (!f)
        return 0;

    while (fgets(line, sizeof line, f)) {
        char *comma = strchr(line, ',');
        double v;

        if (!comma)
            continue;
        v = strtod(comma + 1, NULL);
        sum += v;
        sumsq += v * v;
        count++;
        crc = crc32_bytes(crc, (const unsigned char *)line, strlen(line));
    }
    fclose(f);

    if (count > 0) {
        *mean_out = sum / count;
        *var_out = sumsq / count - (*mean_out) * (*mean_out);
    }
    *count_out = count;
    return crc;
}

/* ---------- CPU work ---------- */

static uint32_t cpu_work(uint32_t seed)
{
    unsigned char buf[256];
    uint32_t acc = seed;
    int round, i;

    for (i = 0; i < (int)sizeof buf; i++)
        buf[i] = (unsigned char)rng_next();

    for (round = 0; round < CPU_ROUNDS; round++) {
        acc = crc32_bytes(acc, buf, sizeof buf);
        buf[(unsigned)round % sizeof buf] ^= (unsigned char)acc;
    }
    return acc;
}

/* ---------- state file ---------- */

static unsigned int load_state(void)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned int it = 0;

    if (!f)
        return 0;
    if (fscanf(f, "iter=%u", &it) != 1)
        it = 0;
    fclose(f);
    return it;
}

static void save_state(unsigned int iter, uint32_t crc)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "iter=%u crc=%08lx\n", iter, (unsigned long)crc);
    fclose(f);
}

/* ---------- main loop ---------- */

static void run_iteration(unsigned int iter)
{
    uint32_t crc, work;
    double mean = 0.0, var = 0.0;
    int count = 0, i;
    char msg[200];

    rotate_if_needed(LOG_PATH);
    rotate_if_needed(READINGS_PATH);

    if (iter % 4U == 1U)
        check_firmware_manifest();

    for (i = 0; i < N_INTERNAL && time(NULL) < g_deadline; i++) {
        udp_telemetry(internal_hosts[i], (unsigned long)iter);
        tcp_probe(internal_hosts[i]);
        http_get(internal_hosts[i], "/", NULL);
    }

    for (i = 0; i < N_EXTERNAL && time(NULL) < g_deadline; i++) {
        resolve_log(external_hosts[i]);
        http_get(external_hosts[i], "/", NULL);
    }

    write_readings();
    crc = analyze_readings(&mean, &var, &count);
    snprintf(msg, sizeof msg, "iter %u readings n=%d mean=%.3f var=%.4f crc=%08lx",
             iter, count, mean, var, (unsigned long)crc);
    log_line(msg);

    if (iter % 3U == 0U)
        remove(READINGS_PATH);

    work = cpu_work(crc ^ iter);
    save_state(iter, work);
}

int main(void)
{
    unsigned int iter;

    g_deadline = time(NULL) + RUN_SECONDS;
    g_rng = (uint32_t)(SEED_VALUE ^ (SEED_VALUE >> 32)) ^ (uint32_t)time(NULL);
    if (g_rng == 0)
        g_rng = 0x9e3779b9U;

    iter = load_state();
    log_line("session start");

    while (time(NULL) < g_deadline) {
        time_t left;

        iter++;
        run_iteration(iter);

        left = g_deadline - time(NULL);
        if (left <= 0)
            break;
        sleep((unsigned int)(left < MAX_SLEEP ? left : MAX_SLEEP));
    }

    log_line("session end");
    return 0;
}
