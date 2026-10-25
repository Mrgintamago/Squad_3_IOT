/* iot_sync_agent.c - configuration sync, telemetry and housekeeping task */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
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

#define RUN_SECONDS       120
#define LOOP_SLEEP_SEC    5
#define NET_TIMEOUT_SEC   2
#define LOG_ROTATE_BYTES  65536L
#define SAMPLE_COUNT      32
#define SEED_VALUE        0xb62c20e666e5ULL

#define CONF_PATH   "/tmp/iot_sync.conf"
#define CONF_TMP    "/tmp/iot_sync.conf.tmp"
#define LOG_PATH    "/tmp/iot_telemetry.log"
#define LOG_OLD     "/tmp/iot_telemetry.log.1"
#define CSV_PATH    "/tmp/iot_readings.csv"
#define CSV_PREV    "/tmp/iot_readings.prev.csv"
#define STATE_PATH  "/tmp/iot_state.bin"

struct agent_state {
    uint32_t iter;
    uint32_t digest;
    uint64_t seed;
};

static uint64_t rng_state = SEED_VALUE;

static uint64_t rng_next(void)
{
    uint64_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    rng_state = x;
    return x;
}

static double rng_unit(void)
{
    return (double)(rng_next() % 1000000ULL) / 1000000.0;
}

/* Incremental Adler-32; start with adler = 1. */
static uint32_t adler32_update(uint32_t adler, const unsigned char *data, size_t len)
{
    uint32_t a = adler & 0xffffu;
    uint32_t b = adler >> 16;
    size_t i;

    for (i = 0; i < len; i++) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

static int make_sockaddr(const char *ip, uint16_t port, struct sockaddr_in *sa)
{
    memset(sa, 0, sizeof(*sa));
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

static void set_io_timeout(int fd, int secs)
{
    struct timeval tv;

    tv.tv_sec = secs;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

/* Non-blocking connect bounded by a select() timeout; returns blocking fd or -1. */
static int connect_with_timeout(const struct sockaddr_in *sa, int secs)
{
    int fd, flags, rc, err = 0;
    socklen_t len = sizeof(err);
    fd_set wfds;
    struct timeval tv;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (const struct sockaddr *)sa, sizeof(*sa));
    if (rc < 0 && errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0)
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
        else
            err = -1;
    } else if (rc < 0) {
        err = errno;
    }

    if (err) {
        close(fd);
        return -1;
    }

    fcntl(fd, F_SETFL, flags);
    set_io_timeout(fd, secs);
    return fd;
}

static int tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sa;
    int fd;

    if (make_sockaddr(ip, port, &sa) < 0)
        return -1;
    fd = connect_with_timeout(&sa, NET_TIMEOUT_SEC);
    if (fd < 0)
        return -1;
    close(fd);
    return 0;
}

static int udp_send(const char *ip, uint16_t port, const void *data, size_t len)
{
    struct sockaddr_in sa;
    ssize_t n;
    int fd;

    if (make_sockaddr(ip, port, &sa) < 0)
        return -1;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    set_io_timeout(fd, NET_TIMEOUT_SEC);
    n = sendto(fd, data, len, 0, (struct sockaddr *)&sa, sizeof(sa));
    close(fd);
    return n < 0 ? -1 : 0;
}

/* Note: getaddrinfo is bounded by the system resolver's own timeouts. */
static int resolve_ipv4(const char *host, char *out, size_t outlen)
{
    struct addrinfo hints, *res = NULL;
    struct sockaddr_in *sin;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, NULL, &hints, &res) != 0 || res == NULL)
        return -1;

    sin = (struct sockaddr_in *)res->ai_addr;
    if (!inet_ntop(AF_INET, &sin->sin_addr, out, (socklen_t)outlen)) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

static long http_get(const char *ip, const char *host, const char *path, uint32_t *digest)
{
    struct sockaddr_in sa;
    char req[512];
    char buf[1024];
    long total = 0;
    int fd, n;

    if (make_sockaddr(ip, 80, &sa) < 0)
        return -1;
    fd = connect_with_timeout(&sa, NET_TIMEOUT_SEC);
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof(req),
                 "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: iot-sync/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n < 0 || (size_t)n >= sizeof(req) || send(fd, req, (size_t)n, 0) < 0) {
        close(fd);
        return -1;
    }

    for (;;) {
        ssize_t r = recv(fd, buf, sizeof(buf), 0);
        if (r <= 0)
            break;
        total += r;
        if (digest)
            *digest = adler32_update(*digest, (const unsigned char *)buf, (size_t)r);
        if (total > 65536L)
            break;
    }

    close(fd);
    return total;
}

static void sync_config(unsigned iter)
{
    char device_id[64] = "dev-b62c20e6";
    unsigned long sync_count = 0;
    char line[256];
    FILE *f;

    f = fopen(CONF_PATH, "r");
    if (f) {
        while (fgets(line, sizeof(line), f)) {
            unsigned long v;
            if (sscanf(line, "sync_count=%lu", &v) == 1) {
                sync_count = v;
            } else if (strncmp(line, "device_id=", 10) == 0) {
                strncpy(device_id, line + 10, sizeof(device_id) - 1);
                device_id[sizeof(device_id) - 1] = '\0';
                device_id[strcspn(device_id, "\r\n")] = '\0';
            }
        }
        fclose(f);
    }

    sync_count++;

    f = fopen(CONF_TMP, "w");
    if (!f)
        return;
    fprintf(f,
            "device_id=%s\nserver=172.50.0.1\nsync_count=%lu\n"
            "last_sync=%ld\nsample_rate=%u\n",
            device_id, sync_count, (long)time(NULL), 5u + (iter % 3u));
    fclose(f);
    rename(CONF_TMP, CONF_PATH);
}

static void append_log(const char *msg)
{
    struct stat st;
    FILE *f;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        unlink(LOG_OLD);
        rename(LOG_PATH, LOG_OLD);
    }

    f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%ld %s\n", (long)time(NULL), msg);
    fclose(f);
}

static long count_log_lines(void)
{
    char buf[256];
    long n = 0;
    FILE *f = fopen(LOG_PATH, "r");

    if (!f)
        return 0;
    while (fgets(buf, sizeof(buf), f))
        n++;
    fclose(f);
    return n;
}

static void write_readings(unsigned iter, const double *vals, size_t n)
{
    FILE *f;
    size_t i;

    if (iter % 5u == 0u)
        rename(CSV_PATH, CSV_PREV);

    f = fopen(CSV_PATH, "a");
    if (!f)
        return;
    for (i = 0; i < n; i++)
        fprintf(f, "%u,%zu,%.4f\n", iter, i, vals[i]);
    fclose(f);
}

static void save_state(const struct agent_state *s)
{
    FILE *f = fopen(STATE_PATH, "wb");

    if (!f)
        return;
    fwrite(s, sizeof(*s), 1, f);
    fclose(f);
}

static int load_state(struct agent_state *s)
{
    FILE *f = fopen(STATE_PATH, "rb");
    size_t n;

    if (!f)
        return -1;
    n = fread(s, sizeof(*s), 1, f);
    fclose(f);
    return n == 1 ? 0 : -1;
}

static uint32_t network_round(unsigned iter)
{
    static const char *internal_hosts[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
    static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};
    uint32_t digest = 1;
    char payload[128];
    char ip[INET_ADDRSTRLEN];
    size_t i;

    for (i = 0; i < 3; i++) {
        int plen = snprintf(payload, sizeof(payload),
                            "telemetry seq=%u node=%zu t=%.3f\n",
                            iter, i, rng_unit() * 100.0);
        if (plen > 0)
            udp_send(internal_hosts[i], 8125, payload, (size_t)plen);
        tcp_probe(internal_hosts[i], 80);
    }

    http_get("192.168.1.1", "192.168.1.1", "/status", &digest);

    for (i = 0; i < 3; i++) {
        if (resolve_ipv4(external_hosts[i], ip, sizeof(ip)) == 0)
            http_get(ip, external_hosts[i], "/", &digest);
    }

    return digest;
}

static void housekeeping(unsigned iter)
{
    if (iter % 10u == 9u)
        unlink(CSV_PREV);
}

int main(void)
{
    struct agent_state st;
    time_t start;
    unsigned iter;

    st.iter = 0;
    st.digest = 1;
    st.seed = SEED_VALUE;
    load_state(&st);
    iter = st.iter;

    signal(SIGPIPE, SIG_IGN);
    start = time(NULL);

    for (;;) {
        long elapsed = (long)(time(NULL) - start);
        double vals[SAMPLE_COUNT];
        double sum = 0.0, sq = 0.0, mean, var;
        char line[160];
        uint32_t net_digest;
        long lines;
        size_t i;
        long remaining;

        if (elapsed >= RUN_SECONDS)
            break;

        sync_config(iter);

        for (i = 0; i < SAMPLE_COUNT; i++) {
            vals[i] = 20.0 + rng_unit() * 15.0;
            sum += vals[i];
        }
        mean = sum / SAMPLE_COUNT;
        for (i = 0; i < SAMPLE_COUNT; i++)
            sq += (vals[i] - mean) * (vals[i] - mean);
        var = sq / SAMPLE_COUNT;

        write_readings(iter, vals, SAMPLE_COUNT);

        snprintf(line, sizeof(line), "iter=%u mean=%.3f var=%.3f", iter, mean, var);
        append_log(line);
        lines = count_log_lines();

        net_digest = network_round(iter);

        st.digest = adler32_update(st.digest, (const unsigned char *)line, strlen(line));
        st.digest ^= net_digest ^ (uint32_t)lines;
        st.iter = ++iter;
        save_state(&st);

        housekeeping(iter);

        elapsed = (long)(time(NULL) - start);
        remaining = RUN_SECONDS - elapsed;
        if (remaining <= 0)
            break;
        sleep((unsigned)(remaining < LOOP_SLEEP_SEC ? remaining : LOOP_SLEEP_SEC));
    }

    return 0;
}
