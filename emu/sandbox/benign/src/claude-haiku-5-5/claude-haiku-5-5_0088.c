#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS       120
#define IO_TIMEOUT_SEC    2
#define MAX_MISSED        5
#define HEARTBEAT_PORT    8883
#define TELEMETRY_PORT    5683
#define HTTP_PORT         80
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define STATE_PATH       "/tmp/iot_state.dat"
#define READINGS_PATH    "/tmp/iot_readings.csv"
#define LOG_ROTATE_BYTES  4096
#define READINGS_PER_ITER 32

struct device_state {
    int iterations;
    int missed;
    int ext_ok;
    int ext_fail;
};

static const char *internal_ctrl_ip   = "172.50.0.1";
static const char *internal_telem_ip  = "172.50.0.2";
static const char *internal_gateway   = "192.168.1.1";
static const char *external_hosts[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define NUM_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

/* Deterministic PRNG seeded from the variation seed. */
static uint64_t rng_state = 0x8f9c813bbddaULL;

static uint32_t rng_next(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static uint32_t fnv1a(const void *data, size_t len)
{
    const unsigned char *p = data;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static void stats(const double *v, size_t n, double *mean, double *var)
{
    double sum = 0.0, sq = 0.0;
    for (size_t i = 0; i < n; i++) {
        sum += v[i];
        sq  += v[i] * v[i];
    }
    *mean = sum / (double)n;
    *var  = sq / (double)n - (*mean) * (*mean);
}

static void set_timeout(int fd, int opt, int seconds)
{
    struct timeval tv;
    tv.tv_sec = seconds;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, opt, &tv, sizeof tv);
}

/* Non-blocking connect bounded by a select() timeout. */
static int connect_timeout(int fd, const struct sockaddr *addr, socklen_t alen, int timeout_s)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    int rc = connect(fd, addr, alen);
    if (rc != 0) {
        if (errno != EINPROGRESS)
            return -1;

        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv;
        tv.tv_sec = timeout_s;
        tv.tv_usec = 0;

        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0)
            return -1;

        int err = 0;
        socklen_t elen = sizeof err;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) != 0 || err != 0)
            return -1;
    }

    fcntl(fd, F_SETFL, flags);
    return 0;
}

static int tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int ok = connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, IO_TIMEOUT_SEC) == 0;
    close(fd);
    return ok ? 0 : -1;
}

static int udp_exchange(const char *ip, uint16_t port,
                        const char *msg, size_t mlen,
                        char *reply, size_t rlen)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;

    set_timeout(fd, SO_RCVTIMEO, IO_TIMEOUT_SEC);
    set_timeout(fd, SO_SNDTIMEO, IO_TIMEOUT_SEC);

    int rc = -1;
    if (sendto(fd, msg, mlen, 0, (struct sockaddr *)&sa, sizeof sa) == (ssize_t)mlen) {
        if (reply && rlen > 0) {
            ssize_t n = recvfrom(fd, reply, rlen, 0, NULL, NULL);
            rc = (n > 0) ? 0 : -1;
        } else {
            rc = 0;
        }
    }

    close(fd);
    return rc;
}

/* Resolves a name to an IPv4 address on port 80. The libc resolver applies its own timeouts. */
static int resolve_host(const char *name, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    int rc = getaddrinfo(name, "80", &hints, &res);
    if (rc != 0 || res == NULL) {
        if (res)
            freeaddrinfo(res);
        return -1;
    }

    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

static int http_get(const struct sockaddr_in *dst, const char *host, const char *path,
                    size_t *bytes_read)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    struct sockaddr_in sa = *dst;
    if (connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, IO_TIMEOUT_SEC) != 0) {
        close(fd);
        return -1;
    }

    set_timeout(fd, SO_RCVTIMEO, IO_TIMEOUT_SEC);
    set_timeout(fd, SO_SNDTIMEO, IO_TIMEOUT_SEC);

    char req[512];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\n"
                     "Host: %s\r\n"
                     "User-Agent: iot-sensor/1.0\r\n"
                     "Connection: close\r\n\r\n",
                     path, host);
    if (n < 0 || (size_t)n >= sizeof req) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    char buf[1024];
    size_t total = 0;
    ssize_t r;
    while ((r = recv(fd, buf, sizeof buf, 0)) > 0) {
        total += (size_t)r;
        if (total > 65536)
            break;
    }

    close(fd);
    if (bytes_read)
        *bytes_read = total;
    return total > 0 ? 0 : -1;
}

static void append_log(const char *fmt, ...)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;

    va_list ap;
    va_start(ap, fmt);
    fprintf(f, "[%ld] ", (long)time(NULL));
    vfprintf(f, fmt, ap);
    fputc('\n', f);
    va_end(ap);

    fclose(f);
}

static void rotate_log_if_needed(void)
{
    struct stat sb;
    if (stat(LOG_PATH, &sb) == 0 && sb.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_PATH ".1");
}

static void load_state(struct device_state *st)
{
    memset(st, 0, sizeof *st);
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return;

    if (fscanf(f, "iterations=%d\nmissed=%d\next_ok=%d\next_fail=%d\n",
               &st->iterations, &st->missed, &st->ext_ok, &st->ext_fail) != 4)
        memset(st, 0, sizeof *st);

    fclose(f);
}

static void save_state(const struct device_state *st)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;

    fprintf(f, "iterations=%d\nmissed=%d\next_ok=%d\next_fail=%d\n",
            st->iterations, st->missed, st->ext_ok, st->ext_fail);
    fclose(f);
}

/* Writes a small scratch file under /tmp, reads it back, checksums it, and sometimes deletes it. */
static void scratch_cycle(int iter)
{
    char path[64];
    snprintf(path, sizeof path, "/tmp/iot_scratch_%d.bin", iter % 4);

    unsigned char buf[512];
    for (size_t i = 0; i < sizeof buf; i++)
        buf[i] = (unsigned char)(rng_next() & 0xff);

    FILE *f = fopen(path, "wb");
    if (!f)
        return;
    fwrite(buf, 1, sizeof buf, f);
    fclose(f);

    f = fopen(path, "rb");
    if (f) {
        unsigned char back[512];
        size_t n = fread(back, 1, sizeof back, f);
        fclose(f);
        append_log("scratch %s bytes=%lu cs=%08x",
                   path, (unsigned long)n, (unsigned)fnv1a(back, n));
    }

    if (iter % 3 == 2)
        remove(path);
}

/* Appends one CSV line of readings, parses the file back to count lines, and clears it periodically. */
static void readings_file_cycle(const double *readings, int iter)
{
    FILE *f = fopen(READINGS_PATH, "a");
    if (f) {
        for (int i = 0; i < READINGS_PER_ITER; i++)
            fprintf(f, "%s%.2f", i ? "," : "", readings[i]);
        fputc('\n', f);
        fclose(f);
    }

    f = fopen(READINGS_PATH, "r");
    if (f) {
        int lines = 0;
        int c;
        while ((c = fgetc(f)) != EOF)
            if (c == '\n')
                lines++;
        fclose(f);
        append_log("readings file lines=%d", lines);
    }

    if (iter % 5 == 4)
        remove(READINGS_PATH);
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);

    time_t start = time(NULL);
    struct device_state st;
    load_state(&st);

    while (1) {
        time_t now = time(NULL);
        if ((long)(now - start) >= RUN_SECONDS)
            break;

        int iter = ++st.iterations;

        /* Heartbeat to controller; track consecutive missed replies. */
        char hb[64];
        int hl = snprintf(hb, sizeof hb, "HB seq=%d t=%ld", iter, (long)now);
        char reply[64];
        if (udp_exchange(internal_ctrl_ip, HEARTBEAT_PORT, hb, (size_t)hl,
                         reply, sizeof reply) == 0) {
            st.missed = 0;
        } else {
            st.missed++;
            append_log("heartbeat missed seq=%d consecutive=%d", iter, st.missed);
            if (st.missed >= MAX_MISSED)
                append_log("controller unreachable after %d misses", st.missed);
        }

        /* Sensor readings, statistics, checksum, and telemetry. */
        double readings[READINGS_PER_ITER];
        for (int i = 0; i < READINGS_PER_ITER; i++)
            readings[i] = 20.0 + (double)(rng_next() % 1000) / 100.0;

        double mean, var;
        stats(readings, READINGS_PER_ITER, &mean, &var);
        uint32_t cs = fnv1a(readings, sizeof readings);

        char tel[160];
        int tl = snprintf(tel, sizeof tel,
                          "TEL seq=%d mean=%.2f var=%.4f cs=%08x",
                          iter, mean, var, (unsigned)cs);
        udp_exchange(internal_telem_ip, TELEMETRY_PORT, tel, (size_t)tl, NULL, 0);

        readings_file_cycle(readings, iter);

        /* TCP connection attempts and a simple HTTP request to internal addresses. */
        if (tcp_probe(internal_ctrl_ip, HTTP_PORT) != 0)
            append_log("tcp %s:%d unreachable", internal_ctrl_ip, HTTP_PORT);
        if (tcp_probe(internal_telem_ip, HTTP_PORT) != 0)
            append_log("tcp %s:%d unreachable", internal_telem_ip, HTTP_PORT);
        if (tcp_probe(internal_gateway, HTTP_PORT) != 0)
            append_log("tcp %s:%d unreachable", internal_gateway, HTTP_PORT);

        {
            struct sockaddr_in gw;
            memset(&gw, 0, sizeof gw);
            gw.sin_family = AF_INET;
            gw.sin_port = htons(HTTP_PORT);
            if (inet_pton(AF_INET, internal_gateway, &gw.sin_addr) == 1) {
                size_t n = 0;
                if (http_get(&gw, internal_gateway, "/status", &n) != 0)
                    append_log("http %s failed", internal_gateway);
                else
                    append_log("http %s bytes=%lu", internal_gateway, (unsigned long)n);
            }
        }

        /* DNS lookup followed by an HTTP GET on port 80 for each external host. */
        for (size_t i = 0; i < NUM_EXTERNAL; i++) {
            struct sockaddr_in dst;
            size_t n = 0;
            if (resolve_host(external_hosts[i], &dst) == 0 &&
                http_get(&dst, external_hosts[i], "/", &n) == 0) {
                st.ext_ok++;
            } else {
                st.ext_fail++;
                append_log("external %s unavailable", external_hosts[i]);
            }
        }

        /* Scratch files and log rotation. */
        scratch_cycle(iter);
        rotate_log_if_needed();

        save_state(&st);

        /* Sleep between iterations without running past the total run time. */
        long remaining = RUN_SECONDS - (long)(time(NULL) - start);
        if (remaining > 0) {
            unsigned int pause = remaining < 5 ? (unsigned int)remaining : 5u;
            sleep(pause);
        }
    }

    save_state(&st);
    append_log("run complete iterations=%d ext_ok=%d ext_fail=%d",
               st.iterations, st.ext_ok, st.ext_fail);
    return 0;
}
