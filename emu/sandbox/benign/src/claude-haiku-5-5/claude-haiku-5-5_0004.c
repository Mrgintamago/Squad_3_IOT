#define _POSIX_C_SOURCE 200809L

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

#define RUN_SECONDS          120
#define IO_TIMEOUT_SEC       2
#define CONNECT_TIMEOUT_SEC  2
#define COAP_PORT            5683
#define HTTP_PORT            80
#define TCP_PROBE_PORT       8080
#define NUM_CHILDREN         4
#define MAX_FILE_BYTES       8192
#define MAX_RESP_BYTES       4096
#define LINE_BYTES           128
#define STATE_PATH           "/tmp/gw_state.dat"
#define READINGS_PATH        "/tmp/gw_readings.csv"
#define READINGS_ROTATED     "/tmp/gw_readings.csv.1"
#define TELEMETRY_PATH       "/tmp/gw_telemetry.log"
#define TELEMETRY_ROTATED    "/tmp/gw_telemetry.log.1"
#define SEED_TAG             "d40454aceb68"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
#define NUM_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))

static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define NUM_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

static uint32_t rng_state;

static void rng_init(void) {
    uint32_t h = 2166136261u;
    const char *p;
    for (p = SEED_TAG; *p; ++p) {
        h ^= (unsigned char)*p;
        h *= 16777619u;
    }
    rng_state = h ? h : 1u;
}

static uint32_t rng_next(void) {
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static uint16_t crc16(const unsigned char *data, size_t len) {
    uint16_t crc = 0xFFFF;
    size_t i;
    int b;
    for (i = 0; i < len; ++i) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (b = 0; b < 8; ++b) {
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

static long file_size(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return 0;
    return (long)st.st_size;
}

static void rotate_if_large(const char *path, const char *rotated) {
    if (file_size(path) < MAX_FILE_BYTES) return;
    remove(rotated);
    rename(path, rotated);
}

static void append_line(const char *path, const char *line) {
    FILE *f = fopen(path, "a");
    if (!f) return;
    fputs(line, f);
    fclose(f);
}

static void log_msg(const char *tag, const char *detail) {
    char line[LINE_BYTES * 2];
    snprintf(line, sizeof(line), "%ld %s %s\n", (long)time(NULL), tag, detail);
    rotate_if_large(TELEMETRY_PATH, TELEMETRY_ROTATED);
    append_line(TELEMETRY_PATH, line);
}

static int set_nonblock(int fd, int on) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) return -1;
    flags = on ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK);
    return fcntl(fd, F_SETFL, flags);
}

static void set_io_timeout(int fd) {
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len) {
    fd_set wfds;
    struct timeval tv;
    int err = 0;
    socklen_t elen = sizeof(err);
    int rc;

    if (set_nonblock(fd, 1) != 0) return -1;
    rc = connect(fd, sa, len);
    if (rc != 0 && errno != EINPROGRESS) {
        set_nonblock(fd, 0);
        return -1;
    }
    if (rc != 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = CONNECT_TIMEOUT_SEC;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            set_nonblock(fd, 0);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err != 0) {
            set_nonblock(fd, 0);
            return -1;
        }
    }
    set_nonblock(fd, 0);
    return 0;
}

static int open_tcp(const char *host, int port) {
    struct addrinfo hints, *res = NULL, *ai;
    char portstr[16];
    int fd = -1;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(portstr, sizeof(portstr), "%d", port);

    if (getaddrinfo(host, portstr, &hints, &res) != 0 || res == NULL) return -1;
    for (ai = res; ai != NULL; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) continue;
        set_io_timeout(fd);
        if (connect_timeout(fd, ai->ai_addr, ai->ai_addrlen) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

static int dns_lookup(const char *host) {
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0 || res == NULL) return -1;
    freeaddrinfo(res);
    return 0;
}

static int tcp_probe(const char *host, int port) {
    int fd = open_tcp(host, port);
    if (fd < 0) return -1;
    close(fd);
    return 0;
}

static ssize_t udp_exchange(const char *host, int port, const void *req, size_t reqlen,
                            void *resp, size_t respmax) {
    struct addrinfo hints, *res = NULL;
    char portstr[16];
    ssize_t n = -1;
    int fd;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    snprintf(portstr, sizeof(portstr), "%d", port);
    if (getaddrinfo(host, portstr, &hints, &res) != 0 || res == NULL) return -1;

    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0) {
        set_io_timeout(fd);
        if (sendto(fd, req, reqlen, 0, res->ai_addr, res->ai_addrlen) == (ssize_t)reqlen) {
            if (resp == NULL) {
                n = 0;
            } else {
                n = recv(fd, resp, respmax, 0);
            }
        }
        close(fd);
    }
    freeaddrinfo(res);
    return n;
}

static size_t build_coap_get(unsigned char *buf, uint16_t msgid) {
    static const char path[] = "status";
    buf[0] = 0x40;                              /* ver=1, CON, TKL=0 */
    buf[1] = 0x01;                              /* GET */
    buf[2] = (unsigned char)(msgid >> 8);
    buf[3] = (unsigned char)(msgid & 0xFF);
    buf[4] = (unsigned char)((11 << 4) | (sizeof(path) - 1));   /* Uri-Path option */
    memcpy(buf + 5, path, sizeof(path) - 1);
    return 5 + (sizeof(path) - 1);
}

static int coap_poll(const char *host, uint16_t msgid, uint16_t *value) {
    unsigned char req[32];
    unsigned char resp[64];
    size_t reqlen = build_coap_get(req, msgid);
    ssize_t n = udp_exchange(host, COAP_PORT, req, reqlen, resp, sizeof(resp));

    if (n < 6 || (resp[0] >> 6) != 1) return -1;
    *value = (uint16_t)(((unsigned int)resp[n - 2] << 8) | resp[n - 1]);
    return 0;
}

static long http_get(const char *host, const char *path, uint16_t *crc_out) {
    char req[256];
    unsigned char resp[MAX_RESP_BYTES];
    size_t total = 0;
    ssize_t n;
    int fd;
    int len;

    fd = open_tcp(host, HTTP_PORT);
    if (fd < 0) return -1;

    len = snprintf(req, sizeof(req),
                   "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: gw-poller/1.0\r\n"
                   "Connection: close\r\n\r\n",
                   path, host);
    if (len <= 0 || (size_t)len >= sizeof(req) ||
        send(fd, req, (size_t)len, 0) != (ssize_t)len) {
        close(fd);
        return -1;
    }

    while (total < sizeof(resp)) {
        n = recv(fd, resp + total, sizeof(resp) - total, 0);
        if (n <= 0) break;
        total += (size_t)n;
    }
    close(fd);

    *crc_out = crc16(resp, total);
    return (long)total;
}

static void record_reading(unsigned int child, time_t ts, uint16_t value) {
    char line[LINE_BYTES];
    int n = snprintf(line, sizeof(line), "%u,%ld,%u", child, (long)ts, (unsigned int)value);
    uint16_t c = crc16((const unsigned char *)line, (size_t)n);
    snprintf(line + n, sizeof(line) - (size_t)n, ",%04x\n", (unsigned int)c);
    append_line(READINGS_PATH, line);
}

static void analyze_readings(void) {
    FILE *f = fopen(READINGS_PATH, "r");
    char line[LINE_BYTES];
    char detail[LINE_BYTES * 2];
    unsigned int child = 0, value = 0, crc = 0;
    long ts = 0;
    double sum = 0.0, sumsq = 0.0, mean, var;
    long count = 0, bad = 0;
    char *last;

    if (!f) return;
    while (fgets(line, sizeof(line), f) != NULL) {
        if (sscanf(line, "%u,%ld,%u,%x", &child, &ts, &value, &crc) != 4) {
            ++bad;
            continue;
        }
        last = strrchr(line, ',');
        if (last == NULL ||
            crc16((const unsigned char *)line, (size_t)(last - line)) != (uint16_t)crc) {
            ++bad;
            continue;
        }
        sum += value;
        sumsq += (double)value * (double)value;
        ++count;
    }
    fclose(f);

    if (count > 0) {
        mean = sum / (double)count;
        var = sumsq / (double)count - mean * mean;
        snprintf(detail, sizeof(detail), "n=%ld bad=%ld mean=%.2f var=%.2f",
                 count, bad, mean, var);
        log_msg("stats", detail);
    }
}

static unsigned long load_iteration(void) {
    FILE *f = fopen(STATE_PATH, "r");
    unsigned long it = 0;
    if (!f) return 0;
    if (fscanf(f, "%lu", &it) != 1) it = 0;
    fclose(f);
    return it;
}

static void save_state(unsigned long iter, uint16_t msgid) {
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) return;
    fprintf(f, "%lu %u\n", iter, (unsigned int)msgid);
    fclose(f);
}

int main(void) {
    time_t start = time(NULL);
    unsigned long iter;
    uint16_t msgid = 1;
    uint16_t value = 0;
    uint16_t body_crc = 0;
    long got;
    size_t i;
    char detail[LINE_BYTES * 2];

    rng_init();
    iter = load_iteration() + 1;

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        time_t now = time(NULL);

        /* poll child devices over CoAP-like UDP */
        for (i = 0; i < NUM_CHILDREN; ++i) {
            if (coap_poll(internal_hosts[i % NUM_INTERNAL], msgid, &value) != 0) {
                value = (uint16_t)(rng_next() & 0x0FFFu);   /* child silent: local estimate */
            }
            ++msgid;
            record_reading((unsigned int)i, now, value);
        }

        /* UDP telemetry to internal peers */
        snprintf(detail, sizeof(detail), "iter=%lu msg=%u", iter, (unsigned int)msgid);
        for (i = 0; i < NUM_INTERNAL; ++i) {
            udp_exchange(internal_hosts[i], COAP_PORT, detail, strlen(detail), NULL, 0);
        }

        /* TCP connection attempts to internal peers */
        for (i = 0; i < NUM_INTERNAL; ++i) {
            if (tcp_probe(internal_hosts[i], TCP_PROBE_PORT) != 0) {
                snprintf(detail, sizeof(detail), "%s:%d unreachable",
                         internal_hosts[i], TCP_PROBE_PORT);
                log_msg("tcp", detail);
            }
        }

        /* simple HTTP status request to the gateway */
        got = http_get("192.168.1.1", "/status", &body_crc);
        snprintf(detail, sizeof(detail), "192.168.1.1 bytes=%ld crc=%04x",
                 got, (unsigned int)body_crc);
        log_msg("http", detail);

        /* external DNS lookup followed by HTTP GET on port 80 */
        for (i = 0; i < NUM_EXTERNAL; ++i) {
            if (dns_lookup(external_hosts[i]) != 0) {
                snprintf(detail, sizeof(detail), "%s dns failed", external_hosts[i]);
                log_msg("dns", detail);
                continue;
            }
            got = http_get(external_hosts[i], "/", &body_crc);
            snprintf(detail, sizeof(detail), "%s bytes=%ld crc=%04x",
                     external_hosts[i], got, (unsigned int)body_crc);
            log_msg("http", detail);
        }

        /* CPU work and local file maintenance (all under /tmp) */
        analyze_readings();
        rotate_if_large(READINGS_PATH, READINGS_ROTATED);
        save_state(iter, msgid);

        ++iter;
        sleep(2u + (rng_next() % 3u));
    }

    log_msg("end", "run complete");
    return 0;
}
