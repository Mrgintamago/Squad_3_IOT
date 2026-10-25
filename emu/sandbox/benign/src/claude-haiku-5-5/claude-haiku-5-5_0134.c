/*
 * gateway_poll.c - CoAP-style status gateway for OpenWrt child devices.
 * Polls child devices, collects simple telemetry, and keeps a rotating
 * log and a small state file under /tmp. Runs for about RUN_SECONDS.
 */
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
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS        120
#define ITER_SLEEP_SEC     5
#define IO_TIMEOUT_SEC     2
#define CONNECT_TIMEOUT    2
#define COAP_PORT          5683
#define HTTP_PORT          80
#define LOG_PATH           "/tmp/gw_telemetry.log"
#define LOG_ROTATED_PATH   "/tmp/gw_telemetry.log.1"
#define STATE_PATH         "/tmp/gw_state.dat"
#define LOG_ROTATE_BYTES   4096
#define READINGS_PER_ITER  16
#define HTTP_BUF_SIZE      512
#define SEED               0x641d61fd8774ULL

static const char *child_devices[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
#define NUM_CHILDREN (sizeof(child_devices) / sizeof(child_devices[0]))

static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define NUM_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

/* ---------- CPU helpers ---------- */

static uint32_t crc32_update(uint32_t crc, const unsigned char *p, size_t n)
{
    size_t i;
    int k;

    crc = ~crc;
    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
    }
    return ~crc;
}

static uint64_t lcg_next(uint64_t *state)
{
    *state = *state * 6364136223846793005ULL + 1442695040888963407ULL;
    return *state >> 33;
}

static void compute_stats(const double *v, size_t n, double *mean, double *var)
{
    double sum = 0.0, acc = 0.0;
    size_t i;

    for (i = 0; i < n; i++)
        sum += v[i];
    *mean = sum / (double)n;

    for (i = 0; i < n; i++) {
        double d = v[i] - *mean;
        acc += d * d;
    }
    *var = acc / (double)n;
}

/* ---------- network helpers ---------- */

/* Non-blocking connect with a bounded wait. Returns 0 on success, -1 otherwise. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int err = 0;
    int rc;
    socklen_t elen = sizeof(err);
    fd_set wfds;
    struct timeval tv;

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc > 0) {
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
            rc = (err == 0) ? 0 : -1;
        } else {
            rc = -1;
        }
    } else if (rc < 0) {
        rc = -1;
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

/* Sends a CoAP-like CON GET with Uri-Path "status" and waits for a reply. */
static int coap_status_poll(const char *ip, uint16_t msgid,
                            unsigned char *reply, size_t rcap)
{
    unsigned char req[11];
    struct sockaddr_in sa;
    struct timeval tv;
    fd_set rfds;
    int fd;
    int n = -1;
    ssize_t got;

    req[0] = 0x40;                       /* ver 1, CON, TKL 0 */
    req[1] = 0x01;                       /* GET */
    req[2] = (unsigned char)(msgid >> 8);
    req[3] = (unsigned char)(msgid & 0xFF);
    req[4] = 0xB6;                       /* option delta 11 (Uri-Path), length 6 */
    memcpy(req + 5, "status", 6);

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(COAP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;

    sendto(fd, req, sizeof req, 0, (struct sockaddr *)&sa, sizeof sa);

    FD_ZERO(&rfds);
    FD_SET(fd, &rfds);
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    if (select(fd + 1, &rfds, NULL, NULL, &tv) > 0) {
        got = recvfrom(fd, reply, rcap, 0, NULL, NULL);
        if (got > 0)
            n = (int)got;
    }

    close(fd);
    return n;
}

static int tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sa;
    int fd, rc;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    rc = connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT);
    close(fd);
    return rc;
}

/* Resolves host (name or literal IP), sends a simple HTTP/1.0 GET, reads a reply. */
static long http_fetch(const char *host, char *out, size_t outcap)
{
    struct addrinfo hints, *res = NULL, *ai;
    char req[256];
    long total = 0;
    int fd = -1;
    ssize_t n;

    if (outcap == 0)
        return -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return -1;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        if (connect_timeout(fd, ai->ai_addr, ai->ai_addrlen, CONNECT_TIMEOUT) == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0)
        return -1;

    snprintf(req, sizeof req,
             "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: gw-poll/1.0\r\n"
             "Connection: close\r\n\r\n", host);
    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    while (total < (long)outcap - 1) {
        fd_set rfds;
        struct timeval tv;

        FD_ZERO(&rfds);
        FD_SET(fd, &rfds);
        tv.tv_sec = IO_TIMEOUT_SEC;
        tv.tv_usec = 0;
        if (select(fd + 1, &rfds, NULL, NULL, &tv) <= 0)
            break;

        n = recv(fd, out + total, outcap - 1 - (size_t)total, 0);
        if (n <= 0)
            break;
        total += (long)n;
    }

    out[total] = '\0';
    close(fd);
    return total;
}

/* ---------- disk helpers (all paths under /tmp) ---------- */

static void log_append(const char *line)
{
    struct stat st;
    FILE *f;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        remove(LOG_ROTATED_PATH);
        rename(LOG_PATH, LOG_ROTATED_PATH);
    }

    f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fputs(line, f);
    fclose(f);
}

static void state_save(int iter, uint32_t crc, unsigned int ok)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "iter=%d crc=%08lx ok=%u\n", iter, (unsigned long)crc, ok);
    fclose(f);
}

static int state_load(int *iter, uint32_t *crc, unsigned int *ok)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned long c = 0;
    int matched;

    if (!f)
        return -1;
    matched = fscanf(f, "iter=%d crc=%lx ok=%u", iter, &c, ok);
    fclose(f);

    if (matched != 3)
        return -1;
    *crc = (uint32_t)c;
    return 0;
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    int iter = 0;

    for (;;) {
        time_t now = time(NULL);
        long elapsed = (long)(now - start);
        long remain;
        double readings[READINGS_PER_ITER];
        double mean, var;
        char text[512];
        char line[384];
        unsigned char reply[64];
        char body[HTTP_BUF_SIZE];
        uint64_t rng;
        uint32_t crc;
        unsigned int ok = 0;
        unsigned int ext_ok = 0;
        int udp_ok = 0;
        int tcp_ok = 0;
        long http_bytes;
        size_t tlen = 0;
        size_t i;
        int chk_iter = 0;
        uint32_t chk_crc = 0;
        unsigned int chk_ok = 0;

        if (elapsed >= RUN_SECONDS)
            break;

        iter++;

        /* 1. Sample readings and compute statistics (CPU work). */
        rng = SEED ^ (uint64_t)iter;
        for (i = 0; i < READINGS_PER_ITER; i++)
            readings[i] = 20.0 + (double)(lcg_next(&rng) % 1000) / 100.0;

        compute_stats(readings, READINGS_PER_ITER, &mean, &var);

        for (i = 0; i < READINGS_PER_ITER; i++) {
            int w = snprintf(text + tlen, sizeof text - tlen, "%.2f;", readings[i]);
            if (w > 0 && (size_t)w < sizeof text - tlen)
                tlen += (size_t)w;
        }
        crc = crc32_update(0, (const unsigned char *)text, tlen);

        /* 2. Poll child devices over CoAP-style UDP. */
        for (i = 0; i < NUM_CHILDREN; i++) {
            uint16_t msgid = (uint16_t)(iter * 8 + (int)i);
            if (coap_status_poll(child_devices[i], msgid, reply, sizeof reply) > 0) {
                ok++;
                udp_ok = 1;
            }
        }

        /* 3. TCP connection attempt to the gateway's management port. */
        tcp_ok = (tcp_probe(child_devices[0], HTTP_PORT) == 0);

        /* 4. Simple HTTP request to an internal device. */
        http_bytes = http_fetch(child_devices[2], body, sizeof body);

        /* 5. DNS lookup plus HTTP GET for external hosts. */
        for (i = 0; i < NUM_EXTERNAL; i++) {
            if (http_fetch(external_hosts[i], body, sizeof body) > 0)
                ext_ok++;
        }

        /* 6. Persist the iteration summary. */
        snprintf(line, sizeof line,
                 "t=%ld iter=%d mean=%.2f var=%.4f crc=%08lx "
                 "udp_ok=%d tcp_ok=%d http_bytes=%ld ext_ok=%u\n",
                 (long)now, iter, mean, var, (unsigned long)crc,
                 udp_ok, tcp_ok, http_bytes, ext_ok);
        log_append(line);

        state_save(iter, crc, ok);

        /* 7. Read the state back and verify it. */
        if (state_load(&chk_iter, &chk_crc, &chk_ok) == 0) {
            if (chk_iter != iter || chk_crc != crc || chk_ok != ok)
                log_append("state mismatch\n");
        }

        /* 8. Periodically drop the rotated log. */
        if (iter % 6 == 0)
            remove(LOG_ROTATED_PATH);

        /* 9. Sleep until the next iteration or the end of the run. */
        elapsed = (long)(time(NULL) - start);
        remain = RUN_SECONDS - elapsed;
        if (remain <= 0)
            break;
        sleep(remain < ITER_SLEEP_SEC ? (unsigned int)remain : ITER_SLEEP_SEC);
    }

    return 0;
}
