/*
 * iot_telemetry.c
 * Periodic telemetry agent for an OpenWrt-based sensor node.
 *
 * Runs for about 120 seconds. Each cycle sends a UDP heartbeat to the
 * controller and tracks missed replies, probes internal hosts over TCP and
 * HTTP, resolves and fetches external hosts, appends a sensor reading to a
 * log under /tmp, rotates the log when it grows, reads back a window of
 * readings for a checksum and simple statistics, and persists a small state
 * file. Exits with status 0.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS          120
#define LOOP_SLEEP_SEC       5
#define IO_TIMEOUT_SEC       1
#define CONNECT_TIMEOUT_SEC  2
#define MAX_MISSED_REPLIES   3
#define HEARTBEAT_PORT       5683
#define HTTP_PORT            80
#define DEVICE_ID            "sensor-node-01"
#define LOG_PATH             "/tmp/iot_readings.log"
#define LOG_BACKUP_PATH      "/tmp/iot_readings.log.1"
#define STATE_PATH           "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES     4096
#define READBACK_WINDOW      16
#define HTTP_RESPONSE_MAX    512

static const char *const CONTROLLER_IP = "172.50.0.1";
static const char *const INTERNAL_HOSTS[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *const EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof(INTERNAL_HOSTS) / sizeof(INTERNAL_HOSTS[0]))
#define N_EXTERNAL (sizeof(EXTERNAL_HOSTS) / sizeof(EXTERNAL_HOSTS[0]))

struct agent_state {
    unsigned int iteration;
    unsigned int seq;
    unsigned int missed;
    unsigned int hb_ok;
    unsigned int hb_missed_total;
    unsigned int internal_ok;
    unsigned int external_ok;
    long last_rtt_ms;
};

/* ---------- socket helpers ---------- */

static void set_socket_timeouts(int fd, int seconds)
{
    struct timeval tv;
    tv.tv_sec = seconds;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

/* Connect with a bounded wait. Returns a connected blocking fd, or -1. */
static int tcp_connect_timed(const struct sockaddr_in *addr, int timeout_sec)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, (const struct sockaddr *)addr, sizeof(*addr));
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (rc < 0) {
        fd_set wfds;
        struct timeval tv;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;

        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }

        int err = 0;
        socklen_t len = sizeof(err);
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    set_socket_timeouts(fd, timeout_sec);
    return fd;
}

/* Sends a minimal HTTP/1.0 GET and reads a small response. Returns bytes read. */
static long http_get_on_fd(int fd, const char *host, const char *path)
{
    char req[256];
    char resp[HTTP_RESPONSE_MAX];

    int n = snprintf(req, sizeof(req),
                     "GET %s HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                     path, host);
    if (n <= 0 || (size_t)n >= sizeof(req))
        return -1;

    if (send(fd, req, (size_t)n, 0) != (ssize_t)n)
        return -1;

    ssize_t r = recv(fd, resp, sizeof(resp) - 1, 0);
    return r > 0 ? (long)r : 0;
}

/* ---------- heartbeat ---------- */

/* Sends one UDP heartbeat and waits for a reply. Returns 1 if a reply arrived. */
static int send_heartbeat(const char *ctrl_ip, unsigned int seq, long *rtt_ms)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return 0;
    set_socket_timeouts(fd, IO_TIMEOUT_SEC);

    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(HEARTBEAT_PORT);
    if (inet_pton(AF_INET, ctrl_ip, &dst.sin_addr) != 1) {
        close(fd);
        return 0;
    }

    char msg[96];
    char buf[128];
    int n = snprintf(msg, sizeof(msg), "HB dev=%s seq=%u ts=%ld",
                     DEVICE_ID, seq, (long)time(NULL));

    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);

    int ok = 0;
    if (sendto(fd, msg, (size_t)n, 0, (struct sockaddr *)&dst, sizeof(dst)) == (ssize_t)n) {
        if (recvfrom(fd, buf, sizeof(buf), 0, NULL, NULL) > 0) {
            clock_gettime(CLOCK_MONOTONIC, &t1);
            *rtt_ms = (t1.tv_sec - t0.tv_sec) * 1000L +
                      (t1.tv_nsec - t0.tv_nsec) / 1000000L;
            ok = 1;
        }
    }

    close(fd);
    return ok;
}

/* ---------- connectivity probes ---------- */

/* TCP connection attempt to an internal host on port 80, then a simple GET. */
static int probe_internal(const char *ip)
{
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(HTTP_PORT);
    if (inet_pton(AF_INET, ip, &a.sin_addr) != 1)
        return 0;

    int fd = tcp_connect_timed(&a, CONNECT_TIMEOUT_SEC);
    if (fd < 0)
        return 0;

    http_get_on_fd(fd, ip, "/status");
    close(fd);
    return 1;
}

/* DNS lookup, then HTTP GET on port 80. */
static int fetch_external(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0 || res == NULL)
        return 0;

    if (res->ai_family != AF_INET || res->ai_addrlen < sizeof(struct sockaddr_in)) {
        freeaddrinfo(res);
        return 0;
    }

    struct sockaddr_in a;
    memcpy(&a, res->ai_addr, sizeof(a));
    freeaddrinfo(res);
    a.sin_port = htons(HTTP_PORT);

    int fd = tcp_connect_timed(&a, CONNECT_TIMEOUT_SEC);
    if (fd < 0)
        return 0;

    long n = http_get_on_fd(fd, host, "/");
    close(fd);
    return n > 0;
}

/* ---------- sensor log under /tmp ---------- */

static double read_sensor(void)
{
    /* Synthetic temperature in the range 15.0 to 35.0 C. */
    return 15.0 + (double)(rand() % 2000) / 100.0;
}

static void rotate_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        /* Replaces any previous backup. */
        rename(LOG_PATH, LOG_BACKUP_PATH);
    }
}

static void append_reading(double value)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%ld %.2f\n", (long)time(NULL), value);
    fclose(f);
}

/*
 * Reads the log back, computing a Fletcher-16 checksum over the raw bytes
 * and keeping the most recent values in a circular window.
 * Returns the number of valid values held in the window.
 */
static int read_back_window(double *window, int cap, uint16_t *cksum, size_t *nbytes)
{
    FILE *f = fopen(LOG_PATH, "r");
    if (!f)
        return 0;

    char line[64];
    uint32_t sum1 = 0;
    uint32_t sum2 = 0;
    size_t bytes = 0;
    int total = 0;

    while (fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);
        for (size_t i = 0; i < len; i++) {
            sum1 = (sum1 + (unsigned char)line[i]) % 255;
            sum2 = (sum2 + sum1) % 255;
        }
        bytes += len;

        long ts = 0;
        double v = 0.0;
        if (sscanf(line, "%ld %lf", &ts, &v) == 2) {
            window[total % cap] = v;
            total++;
        }
    }

    fclose(f);
    *cksum = (uint16_t)((sum2 << 8) | sum1);
    *nbytes = bytes;
    return total < cap ? total : cap;
}

static void window_stats(const double *w, int n, double *mean, double *variance,
                         double *min, double *max)
{
    if (n <= 0) {
        *mean = *variance = *min = *max = 0.0;
        return;
    }

    double sum = 0.0;
    *min = w[0];
    *max = w[0];
    for (int i = 0; i < n; i++) {
        sum += w[i];
        if (w[i] < *min) *min = w[i];
        if (w[i] > *max) *max = w[i];
    }
    *mean = sum / n;

    double acc = 0.0;
    for (int i = 0; i < n; i++) {
        double d = w[i] - *mean;
        acc += d * d;
    }
    *variance = acc / n;
}

/* ---------- state file ---------- */

static void load_state(struct agent_state *st)
{
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return;

    int n = fscanf(f,
                   "iter=%u seq=%u missed=%u hb_ok=%u hb_missed=%u "
                   "int_ok=%u ext_ok=%u rtt=%ld",
                   &st->iteration, &st->seq, &st->missed, &st->hb_ok,
                   &st->hb_missed_total, &st->internal_ok, &st->external_ok,
                   &st->last_rtt_ms);
    if (n != 8)
        memset(st, 0, sizeof(*st));

    fclose(f);
}

static void save_state(const struct agent_state *st)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;

    fprintf(f,
            "iter=%u seq=%u missed=%u hb_ok=%u hb_missed=%u "
            "int_ok=%u ext_ok=%u rtt=%ld\n",
            st->iteration, st->seq, st->missed, st->hb_ok,
            st->hb_missed_total, st->internal_ok, st->external_ok,
            st->last_rtt_ms);
    fclose(f);
}

/* ---------- main loop ---------- */

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    srand((unsigned int)time(NULL));

    struct agent_state st;
    memset(&st, 0, sizeof(st));
    load_state(&st);

    time_t start = time(NULL);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        st.iteration++;

        /* 1. Heartbeat with missed-reply tracking. */
        long rtt = -1;
        if (send_heartbeat(CONTROLLER_IP, st.seq++, &rtt)) {
            st.hb_ok++;
            st.missed = 0;
            st.last_rtt_ms = rtt;
        } else {
            st.missed++;
            st.hb_missed_total++;
            /* Keep retrying on later cycles; the counter shows controller status. */
        }

        /* 2. Internal connectivity probes. */
        for (size_t i = 0; i < N_INTERNAL; i++) {
            st.internal_ok += probe_internal(INTERNAL_HOSTS[i]) ? 1U : 0U;
        }

        /* 3. External DNS lookups and HTTP GETs. */
        for (size_t i = 0; i < N_EXTERNAL; i++) {
            st.external_ok += fetch_external(EXTERNAL_HOSTS[i]) ? 1U : 0U;
        }

        /* 4. Sensor logging, rotation, read-back, checksum and statistics. */
        rotate_if_needed();
        append_reading(read_sensor());

        double window[READBACK_WINDOW];
        uint16_t cksum = 0;
        size_t nbytes = 0;
        int n = read_back_window(window, READBACK_WINDOW, &cksum, &nbytes);

        double mean, variance, mn, mx;
        window_stats(window, n, &mean, &variance, &mn, &mx);

        (void)cksum;
        (void)nbytes;
        (void)mean;
        (void)variance;
        (void)mn;
        (void)mx;

        /* 5. Persist state; occasionally remove the old log backup. */
        save_state(&st);
        if (st.iteration % 8 == 0)
            remove(LOG_BACKUP_PATH);

        /* 6. Sleep for the remainder of the cycle, bounded by the run time. */
        double left = RUN_SECONDS - difftime(time(NULL), start);
        if (left > 0) {
            unsigned int nap = (left < LOOP_SLEEP_SEC) ? (unsigned int)left : LOOP_SLEEP_SEC;
            if (nap > 0)
                sleep(nap);
        }
    }

    save_state(&st);
    return 0;
}
