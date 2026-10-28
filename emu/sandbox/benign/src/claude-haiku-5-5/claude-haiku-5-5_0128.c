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
#define LOOP_SLEEP_SEC     3
#define NET_TIMEOUT_SEC    2
#define MAX_MISSED         3
#define SAMPLE_COUNT       64
#define READ_BUF_SIZE      512
#define LOG_ROTATE_BYTES   4096

#define CONTROLLER_IP      "172.50.0.1"
#define CONTROLLER_PORT    9000
#define LOG_PATH           "/tmp/iot_telemetry.log"
#define LOG_BACKUP_PATH    "/tmp/iot_telemetry.log.1"
#define STATE_PATH         "/tmp/iot_state.dat"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

typedef struct {
    long mean_milli;
    long stddev_milli;
    long median;
    uint32_t checksum;
} stats_t;

static uint32_t lcg_state = 1u;

/* ---------- small utilities ---------- */

static uint32_t lcg_next(void)
{
    lcg_state = lcg_state * 1103515245u + 12345u;
    return (lcg_state >> 16) & 0x7fffu;
}

static uint32_t fnv1a(const unsigned char *data, size_t len)
{
    uint32_t h = 2166136261u;
    size_t i;
    for (i = 0; i < len; i++) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h;
}

static double seconds_elapsed(time_t start)
{
    return difftime(time(NULL), start);
}

/* ---------- networking helpers ---------- */

static int set_nonblock(int fd, int enable)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) return -1;
    flags = enable ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK);
    return fcntl(fd, F_SETFL, flags);
}

static void set_io_timeout(int fd, int secs)
{
    struct timeval tv;
    tv.tv_sec = secs;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

/* Connect with a bounded wait. Returns 0 on success, -1 on failure. */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    fd_set wfds;
    struct timeval tv;
    int err = 0;
    socklen_t elen = sizeof(err);

    if (set_nonblock(fd, 1) < 0) return -1;

    if (connect(fd, sa, len) < 0) {
        if (errno != EINPROGRESS) {
            set_nonblock(fd, 0);
            return -1;
        }
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            set_nonblock(fd, 0);
            return -1;
        }
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0) {
            set_nonblock(fd, 0);
            return -1;
        }
    }

    set_nonblock(fd, 0);
    return 0;
}

/* Resolve host and connect to port with bounded timeouts. Returns fd or -1. */
static int tcp_connect_host(const char *host, const char *port, int secs)
{
    struct addrinfo hints, *res, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0) return -1;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) continue;
        set_io_timeout(fd, secs);
        if (connect_timeout(fd, ai->ai_addr, ai->ai_addrlen, secs) == 0) break;
        close(fd);
        fd = -1;
    }

    freeaddrinfo(res);
    return fd;
}

/* DNS lookup only. Returns 0 if the name resolved. */
static int resolve_host(const char *host)
{
    struct addrinfo hints, *res;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0) return -1;
    freeaddrinfo(res);
    return 0;
}

/* Simple HTTP GET on port 80. Returns 0 if a valid HTTP status line came back. */
static int http_get(const char *host, const char *path, int secs)
{
    char req[256];
    char buf[READ_BUF_SIZE];
    int fd, len, ok = 0;
    ssize_t n;

    fd = tcp_connect_host(host, "80", secs);
    if (fd < 0) return -1;

    len = snprintf(req, sizeof(req),
                   "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-agent/1.0\r\nConnection: close\r\n\r\n",
                   path, host);
    if (len > 0 && (size_t)len < sizeof(req) &&
        send(fd, req, (size_t)len, 0) == len) {
        n = recv(fd, buf, sizeof(buf) - 1, 0);
        if (n >= 5 && memcmp(buf, "HTTP/", 5) == 0) ok = 1;
    }

    close(fd);
    return ok ? 0 : -1;
}

/* UDP heartbeat to the controller. Returns 0 if an ACK came back in time. */
static int udp_heartbeat(uint32_t seq, long load_milli)
{
    struct sockaddr_in dst;
    char msg[96], reply[64];
    int fd, len, ok = 0;
    ssize_t r;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    set_io_timeout(fd, NET_TIMEOUT_SEC);

    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(CONTROLLER_PORT);
    inet_pton(AF_INET, CONTROLLER_IP, &dst.sin_addr);

    len = snprintf(msg, sizeof(msg), "HB seq=%u load=%ld\n", (unsigned)seq, load_milli);
    if (len > 0 && sendto(fd, msg, (size_t)len, 0,
                          (struct sockaddr *)&dst, sizeof(dst)) == len) {
        r = recv(fd, reply, sizeof(reply) - 1, 0);
        if (r >= 3 && memcmp(reply, "ACK", 3) == 0) ok = 1;
    }

    close(fd);
    return ok ? 0 : -1;
}

/* TCP connection attempts to each internal address. */
static int probe_internal_tcp(void)
{
    size_t i;
    int reachable = 0;

    for (i = 0; i < N_INTERNAL; i++) {
        int fd = tcp_connect_host(internal_hosts[i], "80", NET_TIMEOUT_SEC);
        if (fd >= 0) {
            reachable++;
            close(fd);
        }
    }
    return reachable;
}

/* ---------- telemetry and file handling (all under /tmp) ---------- */

static void rotate_log_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size >= LOG_ROTATE_BYTES) {
        rename(LOG_PATH, LOG_BACKUP_PATH);
    }
}

static void append_log(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f) return;
    fputs(line, f);
    fclose(f);
}

static long count_log_lines(void)
{
    FILE *f = fopen(LOG_PATH, "r");
    long lines = 0;
    int c;
    if (!f) return 0;
    while ((c = fgetc(f)) != EOF) {
        if (c == '\n') lines++;
    }
    fclose(f);
    return lines;
}

static int write_state(uint32_t seq, int missed, long ts)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f) return -1;
    fprintf(f, "seq=%u missed=%d last=%ld\n", (unsigned)seq, missed, ts);
    fclose(f);
    return 0;
}

/* Reads state back. Returns 0 if the file was parsed. */
static int read_state(uint32_t *seq, int *missed)
{
    FILE *f = fopen(STATE_PATH, "r");
    unsigned int s = 0;
    int m = 0;
    long last = 0;
    int n;
    if (!f) return -1;
    n = fscanf(f, "seq=%u missed=%d last=%ld", &s, &m, &last);
    fclose(f);
    if (n != 3) return -1;
    *seq = (uint32_t)s;
    *missed = m;
    return 0;
}

static void delete_old_backup(void)
{
    unlink(LOG_BACKUP_PATH);
}

/* ---------- simulated readings and CPU work ---------- */

static void compute_stats(uint32_t seq, stats_t *out)
{
    int samples[SAMPLE_COUNT];
    unsigned char raw[SAMPLE_COUNT];
    double mean = 0.0, m2 = 0.0, var;
    int i, j;

    for (i = 0; i < SAMPLE_COUNT; i++) {
        samples[i] = (int)(lcg_next() % 1000u) + (int)(seq % 7u);
        raw[i] = (unsigned char)(samples[i] & 0xff);
    }

    /* Welford's online mean and variance */
    for (i = 0; i < SAMPLE_COUNT; i++) {
        double delta = samples[i] - mean;
        mean += delta / (double)(i + 1);
        m2 += delta * (samples[i] - mean);
    }
    var = (SAMPLE_COUNT > 1) ? m2 / (double)(SAMPLE_COUNT - 1) : 0.0;

    /* Insertion sort to get the median */
    for (i = 1; i < SAMPLE_COUNT; i++) {
        int key = samples[i];
        j = i - 1;
        while (j >= 0 && samples[j] > key) {
            samples[j + 1] = samples[j];
            j--;
        }
        samples[j + 1] = key;
    }

    out->mean_milli = (long)(mean * 1000.0);
    out->stddev_milli = (long)(((var > 0.0) ? __builtin_sqrt(var) : 0.0) * 1000.0);
    out->median = samples[SAMPLE_COUNT / 2];
    out->checksum = fnv1a(raw, sizeof(raw));
}

/* ---------- main loop ---------- */

int main(void)
{
    time_t start = time(NULL);
    uint32_t seq = 0;
    int missed = 0;
    int i;
    char line[160];

    signal(SIGPIPE, SIG_IGN);
    lcg_state = (uint32_t)start ^ 0x5eedu;

    /* Resume sequence and miss counter from a previous state file if present */
    if (read_state(&seq, &missed) != 0) {
        seq = 0;
        missed = 0;
    }

    while (seconds_elapsed(start) < RUN_SECONDS) {
        stats_t st;
        long ts = (long)time(NULL);
        int ext_resolved = 0, ext_fetched = 0;
        int int_reachable = 0;
        int heartbeat_ok;
        double left;

        seq++;

        /* Local CPU work and telemetry logging */
        compute_stats(seq, &st);
        snprintf(line, sizeof(line),
                 "%ld,%u,mean=%ld,sd=%ld,median=%ld,crc=%08lx\n",
                 ts, (unsigned)seq, st.mean_milli, st.stddev_milli,
                 st.median, (unsigned long)st.checksum);
        rotate_log_if_needed();
        append_log(line);

        if (seq % 10 == 0) {
            delete_old_backup();
        }

        /* Heartbeat to controller and miss tracking */
        heartbeat_ok = (udp_heartbeat(seq, st.mean_milli) == 0);
        if (heartbeat_ok) {
            missed = 0;
        } else {
            missed++;
            if (missed >= MAX_MISSED) {
                snprintf(line, sizeof(line), "%ld,%u,controller_missed=%d\n",
                         ts, (unsigned)seq, missed);
                append_log(line);
            }
        }

        left = RUN_SECONDS - seconds_elapsed(start);

        /* Internal network activity */
        if (left > 10.0) {
            int_reachable = probe_internal_tcp();
            http_get(internal_hosts[1], "/status", NET_TIMEOUT_SEC);
            http_get(internal_hosts[2], "/", NET_TIMEOUT_SEC);
        }

        /* External DNS lookup then HTTP GET on port 80 */
        left = RUN_SECONDS - seconds_elapsed(start);
        if (left > 10.0) {
            for (i = 0; i < (int)N_EXTERNAL; i++) {
                if (resolve_host(external_hosts[i]) == 0) {
                    ext_resolved++;
                    if (http_get(external_hosts[i], "/", NET_TIMEOUT_SEC) == 0) {
                        ext_fetched++;
                    }
                }
            }
        }

        /* Persist state and read it back to verify */
        write_state(seq, missed, ts);
        {
            uint32_t rseq = 0;
            int rmissed = 0;
            if (read_state(&rseq, &rmissed) == 0 &&
                (rseq != seq || rmissed != missed)) {
                /* State mismatch: rewrite once */
                write_state(seq, missed, ts);
            }
        }

        snprintf(line, sizeof(line),
                 "%ld,%u,hb=%d,missed=%d,int_tcp=%d,ext_dns=%d,ext_http=%d,lines=%ld\n",
                 ts, (unsigned)seq, heartbeat_ok ? 1 : 0, missed,
                 int_reachable, ext_resolved, ext_fetched, count_log_lines());
        append_log(line);

        /* Sleep, but never past the run budget */
        left = RUN_SECONDS - seconds_elapsed(start);
        if (left <= 0.0) break;
        sleep((unsigned int)((left < LOOP_SLEEP_SEC) ? (left + 0.5) : LOOP_SLEEP_SEC));
    }

    return 0;
}
