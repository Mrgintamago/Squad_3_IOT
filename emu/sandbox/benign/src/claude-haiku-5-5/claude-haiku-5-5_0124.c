#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define VARIATION_SEED   0xcdb369d37e7fULL
#define RUN_SECONDS      120
#define LOOP_SLEEP_SEC   5
#define NET_TIMEOUT_MS   1000
#define COAP_PORT        5683
#define HTTP_PORT        80
#define NUM_CHILDREN     4
#define READ_CHUNK      512
#define LOG_ROTATE_BYTES 4096
#define LOG_PATH         "/tmp/gw_telemetry.log"
#define LOG_OLD_PATH     "/tmp/gw_telemetry.log.1"
#define STATE_PATH       "/tmp/gw_state.dat"
#define STATE_TMP_PATH   "/tmp/gw_state.tmp"

static const char *const internal_hosts[] = {
    "172.50.0.1", "172.50.0.2", "192.168.1.1"
};
static const char *const external_hosts[] = {
    "www.google.com", "www.bing.com", "example.com"
};
#define NUM_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define NUM_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

typedef struct {
    int          id;
    int          online;
    double       temp;
    unsigned int uptime;
    uint32_t     checksum;
} child_t;

typedef struct {
    unsigned long iteration;
    unsigned long udp_sent;
    unsigned long tcp_ok;
    unsigned long dns_ok;
    unsigned long http_ok;
} counters_t;

typedef struct {
    unsigned long count;
    double        mean;
    double        stddev;
} stats_t;

static unsigned int g_rand = 1;

static int next_rand(void) {
    return rand_r(&g_rand);
}

static uint32_t crc32_bytes(const unsigned char *p, size_t n) {
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;
    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    return ~crc;
}

/* Simulated child device: advances its state and checksums it. */
static void child_update(child_t *c) {
    char tmp[64];
    int len;

    c->online = (next_rand() % 10) != 0;
    c->temp = 20.0 + (next_rand() % 1500) / 100.0;
    c->uptime += LOOP_SLEEP_SEC;

    len = snprintf(tmp, sizeof tmp, "%d:%d:%.2f:%u",
                   c->id, c->online, c->temp, c->uptime);
    if (len > 0 && len < (int)sizeof tmp)
        c->checksum = crc32_bytes((const unsigned char *)tmp, (size_t)len);
}

/* Wait until fd is ready for the given events, or time out. */
static int wait_fd(int fd, short events, int timeout_ms) {
    struct pollfd p;
    int r;

    p.fd = fd;
    p.events = events;
    p.revents = 0;
    r = poll(&p, 1, timeout_ms);
    return r > 0 ? 0 : -1;
}

/* Non-blocking TCP connect bounded by NET_TIMEOUT_MS. Returns fd or -1. */
static int connect_timeout(int family, const struct sockaddr *sa, socklen_t slen) {
    int fd, flags, err = 0;
    socklen_t elen = sizeof err;

    fd = socket(family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        goto fail;

    if (connect(fd, sa, slen) < 0 && errno != EINPROGRESS)
        goto fail;

    if (wait_fd(fd, POLLOUT, NET_TIMEOUT_MS) < 0)
        goto fail;

    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0)
        goto fail;

    return fd;

fail:
    close(fd);
    return -1;
}

static int send_all(int fd, const char *buf, size_t len) {
    size_t off = 0;

    while (off < len) {
        ssize_t w = send(fd, buf + off, len - off, MSG_NOSIGNAL);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            if (errno != EAGAIN && errno != EWOULDBLOCK)
                return -1;
            if (wait_fd(fd, POLLOUT, NET_TIMEOUT_MS) < 0)
                return -1;
            continue;
        }
        off += (size_t)w;
    }
    return 0;
}

static size_t recv_response(int fd, char *buf, size_t cap) {
    size_t total = 0;

    while (total + 1 < cap) {
        ssize_t r;
        if (wait_fd(fd, POLLIN, NET_TIMEOUT_MS) < 0)
            break;
        r = recv(fd, buf + total, cap - 1 - total, 0);
        if (r < 0) {
            if (errno == EINTR || errno == EAGAIN)
                continue;
            break;
        }
        if (r == 0)
            break;
        total += (size_t)r;
    }
    buf[total] = '\0';
    return total;
}

static int http_fetch(int fd, const char *host, const char *path,
                      char *resp, size_t cap) {
    char req[256];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: gw-poller/1.0\r\nConnection: close\r\n\r\n",
                     path, host);

    if (n < 0 || (size_t)n >= sizeof req)
        return -1;
    if (send_all(fd, req, (size_t)n) < 0)
        return -1;
    return (int)recv_response(fd, resp, cap);
}

/* Fire-and-forget UDP telemetry to the CoAP-like port. */
static void send_telemetry(const char *ip, const child_t *c, counters_t *cnt) {
    struct sockaddr_in sa;
    char buf[96];
    int n, fd;
    ssize_t s;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(COAP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    n = snprintf(buf, sizeof buf, "GW/1 child=%d online=%d temp=%.2f up=%u crc=%08lx",
                 c->id, c->online, c->temp, c->uptime, (unsigned long)c->checksum);
    if (n > 0 && n < (int)sizeof buf) {
        s = sendto(fd, buf, (size_t)n, 0, (struct sockaddr *)&sa, sizeof sa);
        if (s >= 0)
            cnt->udp_sent++;
    }
    close(fd);
}

static void poll_internal(counters_t *cnt, const child_t *children) {
    char resp[READ_CHUNK];
    size_t i;

    for (i = 0; i < NUM_INTERNAL; i++) {
        struct sockaddr_in sa;
        int fd;

        send_telemetry(internal_hosts[i], &children[i % NUM_CHILDREN], cnt);

        memset(&sa, 0, sizeof sa);
        sa.sin_family = AF_INET;
        sa.sin_port = htons(HTTP_PORT);
        if (inet_pton(AF_INET, internal_hosts[i], &sa.sin_addr) != 1)
            continue;

        fd = connect_timeout(AF_INET, (struct sockaddr *)&sa, sizeof sa);
        if (fd < 0)
            continue;
        cnt->tcp_ok++;

        if (http_fetch(fd, internal_hosts[i], "/status", resp, sizeof resp) > 0)
            cnt->http_ok++;
        close(fd);
    }
}

static void poll_external(counters_t *cnt, int allow_dns) {
    char resp[READ_CHUNK];
    size_t i;

    if (!allow_dns)
        return;

    for (i = 0; i < NUM_EXTERNAL; i++) {
        struct addrinfo hints, *res = NULL, *ai;
        int rc, fd = -1;

        memset(&hints, 0, sizeof hints);
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;

        rc = getaddrinfo(external_hosts[i], "80", &hints, &res);
        if (rc != 0 || res == NULL)
            continue;
        cnt->dns_ok++;

        for (ai = res; ai != NULL && fd < 0; ai = ai->ai_next)
            fd = connect_timeout(ai->ai_family, ai->ai_addr, ai->ai_addrlen);
        freeaddrinfo(res);

        if (fd < 0)
            continue;
        if (http_fetch(fd, external_hosts[i], "/", resp, sizeof resp) > 0)
            cnt->http_ok++;
        close(fd);
    }
}

static void append_log(const child_t *children, size_t n, unsigned long iter) {
    FILE *f = fopen(LOG_PATH, "a");
    size_t i;

    if (!f)
        return;
    for (i = 0; i < n; i++)
        fprintf(f, "iter=%lu child=%d online=%d temp=%.2f uptime=%u crc=%08lx\n",
                iter, children[i].id, children[i].online, children[i].temp,
                children[i].uptime, (unsigned long)children[i].checksum);
    fclose(f);
}

static void rotate_log(unsigned long iter) {
    struct stat st;

    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_OLD_PATH);

    if (iter % 6 == 0)
        remove(LOG_OLD_PATH);
}

/* Reads the telemetry log back and computes temperature statistics. */
static stats_t compute_stats(void) {
    stats_t st = {0, 0.0, 0.0};
    FILE *f = fopen(LOG_PATH, "r");
    char line[160];
    double sum = 0.0, sumsq = 0.0, var;

    if (!f)
        return st;

    while (fgets(line, sizeof line, f)) {
        const char *p = strstr(line, "temp=");
        double t;
        if (p && sscanf(p, "temp=%lf", &t) == 1) {
            sum += t;
            sumsq += t * t;
            st.count++;
        }
    }
    fclose(f);

    if (st.count == 0)
        return st;

    st.mean = sum / (double)st.count;
    var = sumsq / (double)st.count - st.mean * st.mean;
    st.stddev = var > 0.0 ? var : 0.0;
    return st;
}

static int save_state(const counters_t *cnt, const stats_t *st) {
    FILE *f = fopen(STATE_TMP_PATH, "w");

    if (!f)
        return -1;
    fprintf(f, "iteration=%lu\nudp_sent=%lu\ntcp_ok=%lu\ndns_ok=%lu\nhttp_ok=%lu\n"
               "temp_count=%lu\nmean_temp=%.3f\nstddev_temp=%.3f\n",
            cnt->iteration, cnt->udp_sent, cnt->tcp_ok, cnt->dns_ok, cnt->http_ok,
            st->count, st->mean, st->stddev);
    if (fclose(f) != 0)
        return -1;
    return rename(STATE_TMP_PATH, STATE_PATH);
}

/* Reads the state file back and returns the stored iteration number. */
static unsigned long load_state_iteration(void) {
    FILE *f = fopen(STATE_PATH, "r");
    char line[128];
    unsigned long it = 0;

    if (!f)
        return 0;
    while (fgets(line, sizeof line, f)) {
        unsigned long v;
        if (sscanf(line, "iteration=%lu", &v) == 1)
            it = v;
    }
    fclose(f);
    return it;
}

/* Small CPU workload: checksums over formatted readings. */
static uint32_t cpu_work(const child_t *c, size_t n) {
    uint32_t acc = 0;
    size_t i, k;
    char tmp[64];

    for (i = 0; i < n; i++) {
        for (k = 0; k < 64; k++) {
            int len = snprintf(tmp, sizeof tmp, "%d:%.3f:%u",
                               c[i].id, c[i].temp + (double)k * 0.01, (unsigned)k);
            if (len > 0 && len < (int)sizeof tmp)
                acc ^= crc32_bytes((const unsigned char *)tmp, (size_t)len) + (uint32_t)k;
        }
    }
    return acc;
}

int main(void) {
    child_t children[NUM_CHILDREN];
    counters_t cnt;
    stats_t st;
    time_t start = time(NULL);
    unsigned long iter = 0;
    int i;

    g_rand = (unsigned int)(VARIATION_SEED ^ (unsigned long long)start);

    for (i = 0; i < NUM_CHILDREN; i++) {
        children[i].id = i + 1;
        children[i].online = 1;
        children[i].temp = 21.0;
        children[i].uptime = 0;
        children[i].checksum = 0;
    }
    memset(&cnt, 0, sizeof cnt);

    for (;;) {
        double remaining = RUN_SECONDS - difftime(time(NULL), start);
        int sleep_for;
        struct timespec ts;

        if (remaining <= 0.0)
            break;

        iter++;
        cnt.iteration = iter;

        for (i = 0; i < NUM_CHILDREN; i++)
            child_update(&children[i]);

        poll_internal(&cnt, children);
        poll_external(&cnt, remaining > 15.0);

        append_log(children, NUM_CHILDREN, iter);
        rotate_log(iter);

        st = compute_stats();
        if (save_state(&cnt, &st) == 0)
            (void)load_state_iteration();

        (void)cpu_work(children, NUM_CHILDREN);

        sleep_for = (remaining < LOOP_SLEEP_SEC) ? (int)remaining + 1 : LOOP_SLEEP_SEC;
        if (sleep_for > 0) {
            ts.tv_sec = sleep_for;
            ts.tv_nsec = 0;
            nanosleep(&ts, NULL);
        }
    }

    return 0;
}
