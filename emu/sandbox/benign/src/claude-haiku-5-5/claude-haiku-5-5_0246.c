#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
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

#define RUN_SECONDS      120
#define ITER_SLEEP_SEC   5
#define LOG_DIR          "/tmp/iot_sim"
#define LOG_FILE         LOG_DIR "/telemetry.log"
#define STATE_FILE       LOG_DIR "/state.dat"
#define ROTATE_BYTES     (32 * 1024)
#define ROTATE_AGE_SEC   40
#define MAX_KEEP         3
#define NET_TIMEOUT_SEC  2
#define UDP_PORT         9999
#define TCP_PORT         8080
#define SAMPLE_COUNT     64
#define SEED_VALUE       UINT64_C(0x33169abf6289)

struct state {
    int iterations;
    uint64_t bytes_tx;
    uint64_t bytes_rx;
    uint32_t last_crc;
};

static uint64_t rng_state = SEED_VALUE;
static uint64_t g_tx;
static uint64_t g_rx;

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

/* ---------- small PRNG (xorshift64) ---------- */

static uint64_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static double rng_unit(void)
{
    return (double)(rng_next() >> 11) / 9007199254740992.0;
}

/* ---------- checksum ---------- */

static uint32_t crc32_update(uint32_t crc, const void *data, size_t n)
{
    const unsigned char *p = data;
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xEDB88320u : 0u);
    }
    return ~crc;
}

/* ---------- statistics helper ---------- */

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a;
    double y = *(const double *)b;
    return (x > y) - (x < y);
}

/* ---------- filesystem ---------- */

static void ensure_dir(void)
{
    if (mkdir(LOG_DIR, 0755) != 0 && errno != EEXIST) {
        /* not fatal: later file operations will simply fail quietly */
    }
}

static void rotate_logs(void)
{
    struct stat st;
    char older[256];
    char newer[256];
    time_t now = time(NULL);

    if (stat(LOG_FILE, &st) != 0)
        return;
    if (st.st_size < ROTATE_BYTES && (now - st.st_mtime) < ROTATE_AGE_SEC)
        return;

    snprintf(older, sizeof(older), "%s.%d", LOG_FILE, MAX_KEEP);
    unlink(older);

    for (int i = MAX_KEEP - 1; i >= 1; i--) {
        snprintf(older, sizeof(older), "%s.%d", LOG_FILE, i);
        snprintf(newer, sizeof(newer), "%s.%d", LOG_FILE, i + 1);
        rename(older, newer);
    }
    rename(LOG_FILE, LOG_FILE ".1");
}

static void append_telemetry(int iter)
{
    double vals[SAMPLE_COUNT];
    double sorted[SAMPLE_COUNT];
    double sum = 0.0, sq = 0.0;
    double mn, mx, mean, var, median;
    char line[256];
    FILE *f;

    for (int i = 0; i < SAMPLE_COUNT; i++) {
        vals[i] = 20.0 + 5.0 * rng_unit() + 0.5 * (double)(i % 7);
        sum += vals[i];
        sq += vals[i] * vals[i];
    }

    mean = sum / SAMPLE_COUNT;
    var = sq / SAMPLE_COUNT - mean * mean;
    if (var < 0.0)
        var = 0.0;

    memcpy(sorted, vals, sizeof(vals));
    qsort(sorted, SAMPLE_COUNT, sizeof(double), cmp_double);
    mn = sorted[0];
    mx = sorted[SAMPLE_COUNT - 1];
    median = (sorted[SAMPLE_COUNT / 2 - 1] + sorted[SAMPLE_COUNT / 2]) / 2.0;

    int len = snprintf(line, sizeof(line),
                       "iter=%d mean=%.3f var=%.3f min=%.3f max=%.3f median=%.3f crc=%08x\n",
                       iter, mean, var, mn, mx, median,
                       crc32_update(0, vals, sizeof(vals)));
    if (len <= 0)
        return;

    f = fopen(LOG_FILE, "a");
    if (!f)
        return;
    fwrite(line, 1, (size_t)len, f);
    fclose(f);
}

static void verify_log(uint32_t *crc_out)
{
    char line[256];
    uint32_t crc = 0;
    size_t lines = 0;
    FILE *f = fopen(LOG_FILE, "r");

    if (!f)
        return;
    while (fgets(line, sizeof(line), f)) {
        crc = crc32_update(crc, line, strlen(line));
        lines++;
    }
    fclose(f);

    *crc_out = crc;
    (void)lines;
}

static void save_state(const struct state *s)
{
    FILE *f = fopen(STATE_FILE, "w");
    if (!f)
        return;
    fprintf(f, "iterations %d\nbytes_tx %llu\nbytes_rx %llu\nlast_crc %08x\n",
            s->iterations,
            (unsigned long long)s->bytes_tx,
            (unsigned long long)s->bytes_rx,
            (unsigned int)s->last_crc);
    fclose(f);
}

static void load_state(struct state *s)
{
    unsigned long long tx = 0, rx = 0;
    unsigned int crc = 0;
    int iters = 0;
    FILE *f = fopen(STATE_FILE, "r");

    if (!f)
        return;
    if (fscanf(f, "iterations %d bytes_tx %llu bytes_rx %llu last_crc %x",
               &iters, &tx, &rx, &crc) == 4) {
        s->iterations = iters;
        s->bytes_tx = tx;
        s->bytes_rx = rx;
        s->last_crc = crc;
    }
    fclose(f);
}

/* ---------- networking helpers ---------- */

static void set_io_timeout(int fd)
{
    struct timeval tv;
    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int secs)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, sa, len);
    if (rc != 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        if (select(fd + 1, NULL, &wfds, NULL, &tv) == 1) {
            int err = 0;
            socklen_t el = sizeof(err);
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }
    fcntl(fd, F_SETFL, flags);
    return rc;
}

static void udp_telemetry(void)
{
    for (size_t i = 0; i < sizeof(internal_hosts) / sizeof(internal_hosts[0]); i++) {
        struct sockaddr_in sa;
        char pkt[128];
        int n;
        int fd = socket(AF_INET, SOCK_DGRAM, 0);

        if (fd < 0)
            continue;
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_port = htons(UDP_PORT);
        if (inet_pton(AF_INET, internal_hosts[i], &sa.sin_addr) != 1) {
            close(fd);
            continue;
        }
        set_io_timeout(fd);

        n = snprintf(pkt, sizeof(pkt), "dev=edge-%03x seq=%u load=%.2f\n",
                     (unsigned int)(rng_next() & 0xFFF), (unsigned int)i,
                     rng_unit() * 100.0);
        if (n > 0) {
            ssize_t sent = sendto(fd, pkt, (size_t)n, 0,
                                  (struct sockaddr *)&sa, sizeof(sa));
            if (sent > 0)
                g_tx += (uint64_t)sent;
        }
        close(fd);
    }
}

static void tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0)
        return;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        if (connect_timeout(fd, (struct sockaddr *)&sa, sizeof(sa), NET_TIMEOUT_SEC) == 0) {
            /* connection established; nothing else to exchange */
        }
    }
    close(fd);
}

/* Resolves host (DNS lookup for names, direct parse for IP literals),
 * then issues a minimal HTTP/1.0 GET on port 80. */
static void http_fetch(const char *host, const char *path)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *ai;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return;

    for (ai = res; ai; ai = ai->ai_next) {
        int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        char req[512];
        int n;

        if (fd < 0)
            continue;
        if (connect_timeout(fd, ai->ai_addr, ai->ai_addrlen, NET_TIMEOUT_SEC) != 0) {
            close(fd);
            continue;
        }

        set_io_timeout(fd);
        n = snprintf(req, sizeof(req),
                     "GET %s HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                     path, host);
        if (n > 0 && send(fd, req, (size_t)n, 0) == n) {
            char buf[256];
            ssize_t got;
            int budget = 4;

            g_tx += (uint64_t)n;
            while (budget-- > 0 && (got = recv(fd, buf, sizeof(buf), 0)) > 0)
                g_rx += (uint64_t)got;
        }
        close(fd);
        break;
    }
    freeaddrinfo(res);
}

static void internal_traffic(void)
{
    for (size_t i = 0; i < sizeof(internal_hosts) / sizeof(internal_hosts[0]); i++) {
        tcp_probe(internal_hosts[i], TCP_PORT);
        http_fetch(internal_hosts[i], "/status");
    }
}

static void external_lookups(void)
{
    for (size_t i = 0; i < sizeof(external_hosts) / sizeof(external_hosts[0]); i++)
        http_fetch(external_hosts[i], "/");
}

/* ---------- main loop ---------- */

int main(void)
{
    struct state st;
    time_t start = time(NULL);
    int iter = 0;

    memset(&st, 0, sizeof(st));
    ensure_dir();
    load_state(&st);
    g_tx = st.bytes_tx;
    g_rx = st.bytes_rx;
    iter = st.iterations;

    for (;;) {
        time_t elapsed = time(NULL) - start;
        time_t remaining;
        unsigned int sleep_for;

        if (elapsed >= RUN_SECONDS)
            break;

        iter++;

        rotate_logs();
        append_telemetry(iter);
        verify_log(&st.last_crc);

        udp_telemetry();
        internal_traffic();
        external_lookups();

        st.iterations = iter;
        st.bytes_tx = g_tx;
        st.bytes_rx = g_rx;
        save_state(&st);

        remaining = RUN_SECONDS - (time(NULL) - start);
        if (remaining <= 0)
            break;
        sleep_for = (remaining < ITER_SLEEP_SEC) ? (unsigned int)remaining : ITER_SLEEP_SEC;
        sleep(sleep_for);
    }

    return 0;
}
