#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define VARIATION_SEED       0xe8c455063d71UL
#define RUN_SECONDS          120
#define LOOP_SLEEP_SEC       3
#define IO_TIMEOUT_SEC       1
#define CONNECT_TIMEOUT_SEC  2
#define MAX_MISSED           5
#define HEARTBEAT_PORT       9999
#define TELEMETRY_PORT       9998
#define LOG_PATH             "/tmp/iot_telemetry.log"
#define LOG_ROTATE_PATH      "/tmp/iot_telemetry.log.1"
#define STATE_PATH           "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES     4096
#define HEARTBEAT_MAGIC      0x48425431u /* "HBT1" */

struct heartbeat {
    uint32_t magic;
    uint32_t seq;
    uint32_t uptime;
    uint32_t crc;
};

static const char *external_hosts[] = {
    "www.google.com",
    "www.bing.com",
    "example.com"
};
#define NUM_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

/* ---------- small helpers ---------- */

static uint32_t lcg_next(void) {
    static uint64_t state = VARIATION_SEED ^ 0x5DEECE66DULL;
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(state >> 33);
}

static uint32_t crc32_buf(const unsigned char *p, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

static void compute_stats(const double *v, size_t n, double *mean, double *var) {
    double sum = 0.0, sq = 0.0;
    if (n == 0) {
        *mean = 0.0;
        *var = 0.0;
        return;
    }
    for (size_t i = 0; i < n; i++)
        sum += v[i];
    *mean = sum / (double)n;
    for (size_t i = 0; i < n; i++) {
        double d = v[i] - *mean;
        sq += d * d;
    }
    *var = sq / (double)n;
}

static void set_sock_timeout(int fd, int sec) {
    struct timeval tv;
    tv.tv_sec = sec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* ---------- networking ---------- */

static int tcp_probe(const char *ip, uint16_t port) {
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_sock_timeout(fd, CONNECT_TIMEOUT_SEC);

    int rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return rc == 0 ? 0 : -1;
}

static int resolve_ipv4(const char *host, char *out, size_t outlen) {
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return -1;

    struct sockaddr_in *sin = (struct sockaddr_in *)res->ai_addr;
    if (inet_ntop(AF_INET, &sin->sin_addr, out, outlen) == NULL) {
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return 0;
}

static int http_get(const char *ip, const char *host, const char *path) {
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(80);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_sock_timeout(fd, CONNECT_TIMEOUT_SEC);

    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) != 0) {
        close(fd);
        return -1;
    }

    char req[512];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: iot-agent/1.0\r\nConnection: close\r\n\r\n",
                     path, host);
    if (n <= 0 || (size_t)n >= sizeof req) {
        close(fd);
        return -1;
    }
    if (send(fd, req, (size_t)n, 0) != n) {
        close(fd);
        return -1;
    }

    char resp[256];
    ssize_t got = recv(fd, resp, sizeof resp - 1, 0);
    close(fd);
    if (got <= 0)
        return -1;

    resp[got] = '\0';
    int status = -1;
    if (sscanf(resp, "HTTP/%*d.%*d %d", &status) != 1)
        return -1;
    return status;
}

static int send_heartbeat(int fd, const struct sockaddr_in *ctrl,
                          uint32_t seq, uint32_t uptime) {
    struct heartbeat hb;
    hb.magic = htonl(HEARTBEAT_MAGIC);
    hb.seq = htonl(seq);
    hb.uptime = htonl(uptime);
    hb.crc = 0;
    hb.crc = htonl(crc32_buf((const unsigned char *)&hb, sizeof hb));

    if (sendto(fd, &hb, sizeof hb, 0,
               (const struct sockaddr *)ctrl, sizeof *ctrl) != (ssize_t)sizeof hb)
        return -1;

    /* wait briefly for an echoed sequence number */
    uint32_t reply[2];
    ssize_t got = recvfrom(fd, reply, sizeof reply, 0, NULL, NULL);
    if (got < (ssize_t)sizeof reply)
        return -1;
    return ntohl(reply[0]) == seq ? 0 : -1;
}

/* ---------- disk ---------- */

static void append_telemetry(uint32_t seq, double mean_t, double mean_h, uint32_t crc) {
    FILE *f = fopen(LOG_PATH, "a");
    if (f == NULL)
        return;
    fprintf(f, "%lu,%u,%.2f,%.2f,%08lx\n",
            (unsigned long)time(NULL), seq, mean_t, mean_h, (unsigned long)crc);
    fclose(f);
}

static void rotate_log_if_big(void) {
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_ROTATE_PATH);
}

static void save_state(uint32_t seq, uint32_t missed) {
    const char *tmp = STATE_PATH ".tmp";
    FILE *f = fopen(tmp, "w");
    if (f == NULL)
        return;
    fprintf(f, "seq=%u\nmissed=%u\n", seq, missed);
    fclose(f);
    rename(tmp, STATE_PATH);
}

static int load_state(uint32_t *seq, uint32_t *missed) {
    FILE *f = fopen(STATE_PATH, "r");
    if (f == NULL)
        return -1;
    int r = fscanf(f, "seq=%u\nmissed=%u", seq, missed);
    fclose(f);
    return r == 2 ? 0 : -1;
}

/* ---------- main ---------- */

int main(void) {
    time_t start = time(NULL);
    uint32_t seq = 0, missed = 0;
    size_t site_idx = 0;

    if (load_state(&seq, &missed) != 0) {
        seq = 0;
        missed = 0;
    }

    int hb_fd = socket(AF_INET, SOCK_DGRAM, 0);
    int tel_fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (hb_fd >= 0)
        set_sock_timeout(hb_fd, IO_TIMEOUT_SEC);

    struct sockaddr_in ctrl, tel;
    memset(&ctrl, 0, sizeof ctrl);
    memset(&tel, 0, sizeof tel);
    ctrl.sin_family = AF_INET;
    ctrl.sin_port = htons(HEARTBEAT_PORT);
    inet_pton(AF_INET, "172.50.0.1", &ctrl.sin_addr);
    tel.sin_family = AF_INET;
    tel.sin_port = htons(TELEMETRY_PORT);
    inet_pton(AF_INET, "172.50.0.2", &tel.sin_addr);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        seq++;

        /* sample readings and compute simple statistics */
        double temps[16], hums[16];
        for (int i = 0; i < 16; i++) {
            temps[i] = 18.0 + (double)(lcg_next() % 1200) / 100.0;
            hums[i] = 30.0 + (double)(lcg_next() % 4000) / 100.0;
        }
        double mean_t, var_t, mean_h, var_h;
        compute_stats(temps, 16, &mean_t, &var_t);
        compute_stats(hums, 16, &mean_h, &var_h);

        char payload[256];
        int plen = snprintf(payload, sizeof payload,
                            "seq=%u t=%.2f h=%.2f vt=%.3f vh=%.3f",
                            seq, mean_t, mean_h, var_t, var_h);
        if (plen < 0 || (size_t)plen >= sizeof payload)
            plen = 0;
        uint32_t crc = crc32_buf((const unsigned char *)payload, (size_t)plen);

        /* disk: append, rotate, persist state, read it back */
        append_telemetry(seq, mean_t, mean_h, crc);
        rotate_log_if_big();
        if (seq % 7 == 0)
            remove(LOG_ROTATE_PATH);
        save_state(seq, missed);

        uint32_t rb_seq = 0, rb_missed = 0;
        if (load_state(&rb_seq, &rb_missed) == 0 && rb_seq != seq)
            fprintf(stderr, "state mismatch: %u vs %u\n", rb_seq, seq);

        /* heartbeat to controller, track missed replies */
        if (hb_fd >= 0 && send_heartbeat(hb_fd, &ctrl, seq,
                                         (uint32_t)difftime(time(NULL), start)) == 0) {
            missed = 0;
        } else {
            missed++;
        }

        /* UDP telemetry to internal collector */
        if (tel_fd >= 0 && plen > 0)
            sendto(tel_fd, payload, (size_t)plen, 0,
                   (const struct sockaddr *)&tel, sizeof tel);

        /* internal TCP probes and a simple HTTP request */
        tcp_probe("172.50.0.1", 8080);
        tcp_probe("172.50.0.2", 8080);
        tcp_probe("192.168.1.1", 80);
        http_get("192.168.1.1", "192.168.1.1", "/");

        /* external: DNS lookup, then HTTP GET on port 80, one host per cycle */
        const char *host = external_hosts[site_idx % NUM_EXTERNAL];
        site_idx++;
        char ip[INET_ADDRSTRLEN];
        if (resolve_ipv4(host, ip, sizeof ip) == 0)
            http_get(ip, host, "/");

        /* back off a little while the controller is silent */
        unsigned int nap = (missed >= MAX_MISSED) ? LOOP_SLEEP_SEC * 2 : LOOP_SLEEP_SEC;
        double remaining = RUN_SECONDS - difftime(time(NULL), start);
        if (remaining <= 0)
            break;
        if ((double)nap > remaining)
            nap = (unsigned int)remaining;
        if (nap > 0)
            sleep(nap);
    }

    if (hb_fd >= 0)
        close(hb_fd);
    if (tel_fd >= 0)
        close(tel_fd);
    return 0;
}
