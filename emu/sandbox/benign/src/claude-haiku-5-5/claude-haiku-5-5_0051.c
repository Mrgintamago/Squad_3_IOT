#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>

#define RUN_SECONDS      120
#define LOOP_SLEEP_SEC   2
#define RING_SIZE        32
#define BATCH_SIZE       16
#define LOG_PATH         "/tmp/iotdev_events.log"
#define LOG_PATH_OLD     "/tmp/iotdev_events.log.1"
#define READINGS_PATH    "/tmp/iotdev_readings.csv"
#define STATE_PATH      "/tmp/iotdev_state.dat"
#define ROTATE_LIMIT     4096L
#define TELEMETRY_PORT   9999
#define HTTP_PORT        80
#define CONNECT_TIMEOUT  3
#define IO_TIMEOUT       3
#define DEVICE_SEED      0xd0dbe9916d83ULL

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static uint64_t rng_state = DEVICE_SEED;

static uint32_t rng_next(void) {
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng_state >> 33);
}

static void log_event(const char *tag, const char *msg) {
    FILE *f = fopen(LOG_PATH, "a");
    if (!f) return;
    fprintf(f, "%ld [%s] %s\n", (long)time(NULL), tag, msg);
    fclose(f);
}

static void rotate_log_if_needed(void) {
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > ROTATE_LIMIT) {
        rename(LOG_PATH, LOG_PATH_OLD);
        log_event("ROTATE", "event log rotated");
    }
}

static uint32_t adler32(const unsigned char *data, size_t len) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < len; i++) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

typedef struct {
    double mean;
    double variance;
} stats_t;

static stats_t compute_stats(const double *v, size_t n) {
    stats_t s = { 0.0, 0.0 };
    if (n == 0) return s;
    double sum = 0.0;
    for (size_t i = 0; i < n; i++) sum += v[i];
    s.mean = sum / (double)n;
    double acc = 0.0;
    for (size_t i = 0; i < n; i++) {
        double d = v[i] - s.mean;
        acc += d * d;
    }
    s.variance = acc / (double)n;
    return s;
}

static int connect_with_timeout(const struct addrinfo *ai, int timeout_sec) {
    int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (fd < 0) return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        return -1;
    }

    int rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = { timeout_sec, 0 };
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t len = sizeof(err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0 || err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);

    struct timeval io = { IO_TIMEOUT, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof(io));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof(io));
    return fd;
}

static int tcp_probe(const char *host, int port) {
    struct addrinfo hints, *res = NULL;
    char port_str[8];
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(port_str, sizeof(port_str), "%d", port);

    if (getaddrinfo(host, port_str, &hints, &res) != 0) return -1;

    int fd = -1;
    for (struct addrinfo *ai = res; ai && fd < 0; ai = ai->ai_next) {
        fd = connect_with_timeout(ai, CONNECT_TIMEOUT);
    }
    freeaddrinfo(res);

    if (fd < 0) return -1;
    close(fd);
    return 0;
}

static int dns_lookup(const char *host) {
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    int rc = getaddrinfo(host, NULL, &hints, &res);
    if (res) freeaddrinfo(res);
    return rc == 0 ? 0 : -1;
}

static int http_get(const char *host, const char *path) {
    struct addrinfo hints, *res = NULL;
    char port_str[8];
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(port_str, sizeof(port_str), "%d", HTTP_PORT);

    if (getaddrinfo(host, port_str, &hints, &res) != 0) return -1;

    int fd = -1;
    for (struct addrinfo *ai = res; ai && fd < 0; ai = ai->ai_next) {
        fd = connect_with_timeout(ai, CONNECT_TIMEOUT);
    }
    freeaddrinfo(res);
    if (fd < 0) return -1;

    char req[512];
    int n = snprintf(req, sizeof(req),
                     "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iotdev/1.0\r\n"
                     "Connection: close\r\n\r\n", path, host);
    if (n <= 0 || (size_t)n >= sizeof(req)) {
        close(fd);
        return -1;
    }

    if (send(fd, req, (size_t)n, 0) < 0) {
        close(fd);
        return -1;
    }

    char buf[256];
    ssize_t got = recv(fd, buf, sizeof(buf), 0);
    close(fd);
    return got > 0 ? (int)got : -1;
}

static int udp_telemetry(const char *ip, const unsigned char *payload, size_t len) {
    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &dst.sin_addr) != 1) return -1;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;

    struct timeval io = { IO_TIMEOUT, 0 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof(io));

    ssize_t sent = sendto(fd, payload, len, 0, (struct sockaddr *)&dst, sizeof(dst));
    close(fd);
    return sent > 0 ? 0 : -1;
}

static void append_reading(time_t ts, double temp, double hum) {
    FILE *f = fopen(READINGS_PATH, "a");
    if (!f) return;
    fprintf(f, "%ld,%.2f,%.2f\n", (long)ts, temp, hum);
    fclose(f);
}

static int write_state(unsigned long iter, uint32_t checksum) {
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) return -1;
    fprintf(f, "iter=%lu\nchecksum=%08lx\n", iter, (unsigned long)checksum);
    fclose(f);
    return 0;
}

static int read_state(unsigned long *iter_out) {
    FILE *f = fopen(STATE_PATH, "r");
    if (!f) return -1;
    unsigned long it = 0;
    int matched = fscanf(f, "iter=%lu", &it);
    fclose(f);
    if (matched != 1) return -1;
    *iter_out = it;
    return 0;
}

int main(void) {
    time_t start = time(NULL);
    unsigned long iter = 0;
    double temp_ring[RING_SIZE];
    double hum_ring[RING_SIZE];
    size_t ring_count = 0;
    size_t ring_pos = 0;

    log_event("BOOT", "iotdev telemetry agent starting");

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        iter++;
        time_t now = time(NULL);

        double temp = 18.0 + (double)(rng_next() % 1500) / 100.0;
        double hum  = 30.0 + (double)(rng_next() % 4000) / 100.0;

        temp_ring[ring_pos] = temp;
        hum_ring[ring_pos]  = hum;
        ring_pos = (ring_pos + 1) % RING_SIZE;
        if (ring_count < RING_SIZE) ring_count++;

        append_reading(now, temp, hum);

        char batch[BATCH_SIZE * 40];
        size_t off = 0;
        size_t take = ring_count < BATCH_SIZE ? ring_count : BATCH_SIZE;
        for (size_t i = 0; i < take; i++) {
            size_t idx = (ring_pos + RING_SIZE - 1 - i) % RING_SIZE;
            int w = snprintf(batch + off, sizeof(batch) - off,
                             "%.2f;%.2f|", temp_ring[idx], hum_ring[idx]);
            if (w < 0 || (size_t)w >= sizeof(batch) - off) break;
            off += (size_t)w;
        }
        uint32_t checksum = adler32((const unsigned char *)batch, off);
        stats_t ts = compute_stats(temp_ring, ring_count);
        stats_t hs = compute_stats(hum_ring, ring_count);

        char msg[160];
        snprintf(msg, sizeof(msg),
                 "iter=%lu temp_mean=%.2f temp_var=%.3f hum_mean=%.2f csum=%08lx",
                 iter, ts.mean, ts.variance, hs.mean, (unsigned long)checksum);
        log_event("SENSOR", msg);

        if (iter % 3 == 0) {
            unsigned char payload[256];
            int plen = snprintf((char *)payload, sizeof(payload),
                                "{\"seq\":%lu,\"ts\":%ld,\"csum\":\"%08lx\",\"t\":%.2f,\"h\":%.2f}",
                                iter, (long)now, (unsigned long)checksum, temp, hum);
            if (plen > 0 && (size_t)plen < sizeof(payload)) {
                for (size_t i = 0; i < sizeof(internal_hosts) / sizeof(internal_hosts[0]); i++) {
                    if (udp_telemetry(internal_hosts[i], payload, (size_t)plen) != 0) {
                        log_event("NET", "udp telemetry send failed");
                    }
                    if (tcp_probe(internal_hosts[i], HTTP_PORT) != 0) {
                        log_event("NET", "tcp probe failed");
                    }
                }
            }
        }

        if (iter % 5 == 0) {
            for (size_t i = 0; i < sizeof(external_hosts) / sizeof(external_hosts[0]); i++) {
                if (dns_lookup(external_hosts[i]) != 0) {
                    log_event("DNS", "lookup failed");
                    continue;
                }
                int got = http_get(external_hosts[i], "/");
                if (got < 0) {
                    log_event("HTTP", "get failed");
                } else {
                    log_event("HTTP", "get ok");
                }
            }
        }

        if (iter % 4 == 0) {
            if (write_state(iter, checksum) != 0) {
                log_event("STATE", "state write failed");
            } else {
                unsigned long readback = 0;
                if (read_state(&readback) == 0 && readback == iter) {
                    log_event("STATE", "state verified");
                } else {
                    log_event("STATE", "state readback mismatch");
                }
            }
        }

        if (iter % 20 == 0) {
            rotate_log_if_needed();
            remove(LOG_PATH_OLD);
        }

        sleep(LOOP_SLEEP_SEC);
    }

    log_event("EXIT", "iotdev telemetry agent finished");
    return 0;
}
