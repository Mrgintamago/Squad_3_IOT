#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS      120
#define LOOP_SLEEP_SEC   2
#define IO_TIMEOUT_MS    800
#define READINGS         32
#define LOG_MAX_BYTES    4096
#define LOG_PATH         "/tmp/iot_telemetry.log"
#define LOG_OLD          "/tmp/iot_telemetry.log.1"
#define STATE_PATH       "/tmp/iot_state.dat"
#define CONTROLLER_IP    "172.50.0.1"
#define CONTROLLER_PORT  5000
#define PEER_IP          "172.50.0.2"
#define PEER_PORT        8080
#define GATEWAY_IP       "192.168.1.1"
#define SEED             0x8a9eaca47ff0ULL

static const char *ext_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define NUM_EXT ((int)(sizeof(ext_hosts) / sizeof(ext_hosts[0])))

struct stats {
    unsigned long sent;
    unsigned long missed;
    unsigned long consecutive_missed;
};

static uint64_t lcg_state = SEED;

static int lcg_next(void) {
    lcg_state = lcg_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (int)((lcg_state >> 33) % 1024);
}

static uint32_t crc32_buf(const unsigned char *p, size_t n) {
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;
    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void set_nonblock(int fd, int on) {
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl < 0) return;
    fcntl(fd, F_SETFL, on ? (fl | O_NONBLOCK) : (fl & ~O_NONBLOCK));
}

static void set_timeouts(int fd, int ms) {
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* Connect with a bounded wait. Returns 0 on success, -1 on failure. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int ms) {
    int rc, err = 0;
    socklen_t el = sizeof err;
    fd_set wset;
    struct timeval tv;

    set_nonblock(fd, 1);
    rc = connect(fd, sa, len);
    if (rc != 0) {
        if (errno != EINPROGRESS) {
            set_nonblock(fd, 0);
            return -1;
        }
        FD_ZERO(&wset);
        FD_SET(fd, &wset);
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;
        rc = select(fd + 1, NULL, &wset, NULL, &tv);
        if (rc <= 0) {
            set_nonblock(fd, 0);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err != 0) {
            set_nonblock(fd, 0);
            return -1;
        }
    }
    set_nonblock(fd, 0);
    return 0;
}

static int make_inet_addr(const char *ip, uint16_t port, struct sockaddr_in *sa) {
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

/* UDP heartbeat to the controller; waits briefly for a reply. */
static int send_heartbeat(uint32_t seq, struct stats *st) {
    struct sockaddr_in sa;
    char msg[96], buf[128];
    ssize_t r = -1;
    int n, fd, ok;

    st->sent++;
    if (make_inet_addr(CONTROLLER_IP, CONTROLLER_PORT, &sa) == 0) {
        fd = socket(AF_INET, SOCK_DGRAM, 0);
        if (fd >= 0) {
            set_timeouts(fd, IO_TIMEOUT_MS);
            n = snprintf(msg, sizeof msg, "HB seq=%lu t=%ld\n",
                         (unsigned long)seq, (long)time(NULL));
            if (sendto(fd, msg, (size_t)n, 0, (struct sockaddr *)&sa, sizeof sa) >= 0)
                r = recvfrom(fd, buf, sizeof buf, 0, NULL, NULL);
            close(fd);
        }
    }
    ok = r > 0;
    if (ok) {
        st->consecutive_missed = 0;
    } else {
        st->missed++;
        st->consecutive_missed++;
    }
    return ok ? 0 : -1;
}

/* Short TCP connection attempt to a peer; sends a small probe if connected. */
static int tcp_probe(void) {
    struct sockaddr_in sa;
    int fd, ok = 0;

    if (make_inet_addr(PEER_IP, PEER_PORT, &sa) != 0) return -1;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    if (connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, IO_TIMEOUT_MS) == 0) {
        set_timeouts(fd, IO_TIMEOUT_MS);
        ok = send(fd, "PING\n", 5, 0) == 5;
    }
    close(fd);
    return ok ? 0 : -1;
}

/* Simple HTTP/1.0 GET; response bytes are folded into a CRC digest. */
static int http_fetch(const struct sockaddr *sa, socklen_t salen,
                      const char *host, const char *path, uint32_t *digest) {
    char req[256], resp[512];
    int n, fd, ok = 0;
    ssize_t r, total = 0;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    if (connect_timeout(fd, sa, salen, IO_TIMEOUT_MS) == 0) {
        set_timeouts(fd, IO_TIMEOUT_MS);
        n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/1.0\r\n"
                     "Connection: close\r\n\r\n", path, host);
        if (send(fd, req, (size_t)n, 0) == n) {
            while ((r = recv(fd, resp, sizeof resp, 0)) > 0) {
                total += r;
                *digest ^= crc32_buf((unsigned char *)resp, (size_t)r);
            }
            ok = total > 0;
        }
    }
    close(fd);
    return ok ? 0 : -1;
}

/* Resolve an external host by name, then fetch "/" on port 80. */
static int resolve_and_fetch(const char *host, uint32_t *digest) {
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return -1;
    rc = http_fetch(res->ai_addr, res->ai_addrlen, host, "/", digest);
    freeaddrinfo(res);
    return rc;
}

static void append_log(const char *line) {
    size_t len = strlen(line);
    int fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) return;
    (void)write(fd, line, len);
    close(fd);
}

/* Rotate the log inside /tmp once it grows past the size limit. */
static void rotate_log_if_needed(void) {
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_MAX_BYTES)
        rename(LOG_PATH, LOG_OLD);
}

/* Read the log back and return a checksum of its contents. */
static uint32_t verify_log(void) {
    static unsigned char buf[LOG_MAX_BYTES * 2];
    ssize_t r;
    int fd = open(LOG_PATH, O_RDONLY);
    if (fd < 0) return 0;
    r = read(fd, buf, sizeof buf);
    close(fd);
    return r > 0 ? crc32_buf(buf, (size_t)r) : 0;
}

static void write_state(uint32_t seq, const struct stats *st, uint32_t log_crc) {
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) return;
    fprintf(f, "seq=%lu sent=%lu missed=%lu streak=%lu log_crc=%08lx\n",
            (unsigned long)seq, st->sent, st->missed, st->consecutive_missed,
            (unsigned long)log_crc);
    fclose(f);
}

static int read_state_seq(uint32_t *seq) {
    unsigned long s = 0;
    FILE *f = fopen(STATE_PATH, "r");
    int ok;
    if (!f) return -1;
    ok = fscanf(f, "seq=%lu", &s) == 1;
    fclose(f);
    if (ok) *seq = (uint32_t)s;
    return ok ? 0 : -1;
}

/* Generate simulated sensor readings and compute simple statistics. */
static void sample_and_summarize(int *mean_out, long *var_out) {
    int v[READINGS];
    long sum = 0, var = 0, mean, d;
    int i;

    for (i = 0; i < READINGS; i++) {
        v[i] = 200 + lcg_next() % 100;
        sum += v[i];
    }
    mean = sum / READINGS;
    for (i = 0; i < READINGS; i++) {
        d = v[i] - mean;
        var += d * d;
    }
    *mean_out = (int)mean;
    *var_out = var / READINGS;
}

int main(void) {
    time_t start = time(NULL);
    struct stats st = { 0, 0, 0 };
    uint32_t seq = 0, digest;
    unsigned long iter = 0;
    uint32_t log_crc;
    int mean, rem, i;
    long var;
    double elapsed;
    char line[160];
    struct sockaddr_in sa;

    (void)read_state_seq(&seq);

    for (;;) {
        elapsed = difftime(time(NULL), start);
        if (elapsed >= RUN_SECONDS)
            break;

        iter++;
        seq++;

        /* CPU work and disk logging */
        sample_and_summarize(&mean, &var);
        rotate_log_if_needed();
        snprintf(line, sizeof line, "t=%ld seq=%lu mean=%d var=%ld\n",
                 (long)time(NULL), (unsigned long)seq, mean, var);
        append_log(line);
        log_crc = verify_log();

        /* Controller heartbeat */
        (void)send_heartbeat(seq, &st);

        /* Internal peer probes */
        (void)tcp_probe();

        digest = 0;
        if (make_inet_addr(CONTROLLER_IP, 80, &sa) == 0)
            (void)http_fetch((struct sockaddr *)&sa, sizeof sa, CONTROLLER_IP, "/status", &digest);

        digest = 0;
        if (make_inet_addr(GATEWAY_IP, 80, &sa) == 0)
            (void)http_fetch((struct sockaddr *)&sa, sizeof sa, GATEWAY_IP, "/", &digest);

        /* External lookups every third iteration */
        if (iter % 3 == 0) {
            for (i = 0; i < NUM_EXT; i++) {
                digest = 0;
                (void)resolve_and_fetch(ext_hosts[i], &digest);
            }
        }

        /* Persist state, prune old rotated log occasionally */
        write_state(seq, &st, log_crc);
        if (iter % 10 == 0)
            unlink(LOG_OLD);

        /* Sleep, but never past the total run window */
        elapsed = difftime(time(NULL), start);
        rem = (int)(RUN_SECONDS - elapsed);
        if (rem > 0)
            sleep(rem < LOOP_SLEEP_SEC ? (unsigned)rem : LOOP_SLEEP_SEC);
    }

    return 0;
}
