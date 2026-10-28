#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>

#define RUN_SECONDS       120
#define SLEEP_MS          4000L
#define BATCH             8
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_BACKUP        "/tmp/iot_telemetry.log.1"
#define STATE_PATH        "/tmp/iot_state.dat"
#define SCRATCH_FMT       "/tmp/iot_scratch_%d.tmp"
#define LOG_ROTATE_BYTES  32768L
#define NET_TIMEOUT_MS    1000
#define SEED_STR          "370c116495ff"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

static uint32_t rng_state = 1u;
static long deadline = 0;

typedef struct {
    long   ts;
    double temp;
    double hum;
    double pres;
} reading_t;

typedef struct {
    long   n;
    double mean;
    double var;
    double tmin;
    double tmax;
    long   bad;
} stats_t;

/* ---------- deterministic PRNG seeded from the variation string ---------- */

static void seed_from_string(const char *s)
{
    uint32_t h = 2166136261u;
    for (; *s; ++s) {
        h ^= (unsigned char)*s;
        h *= 16777619u;
    }
    rng_state = h ? h : 1u;
}

static uint32_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}

static double rng_unit(void)
{
    return (double)(rng_next() & 0xFFFFFFu) / 16777216.0;
}

/* ---------- checksums ---------- */

static uint32_t crc32_buf(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int k = 0; k < 8; ++k)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
    }
    return ~crc;
}

/* ---------- timing helpers ---------- */

static int past_deadline(void)
{
    return (long)time(NULL) >= deadline;
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

/* ---------- sensor simulation and logging ---------- */

static void sample_sensors(reading_t *r)
{
    r->ts   = (long)time(NULL);
    r->temp = 20.0 + 5.0 * (rng_unit() - 0.5) + 0.5 * rng_unit();
    r->hum  = 45.0 + 10.0 * (rng_unit() - 0.5);
    r->pres = 1013.0 + 3.0 * (rng_unit() - 0.5);
}

static int cmp_temp(const void *a, const void *b)
{
    double x = ((const reading_t *)a)->temp;
    double y = ((const reading_t *)b)->temp;
    return (x > y) - (x < y);
}

static int append_reading(const reading_t *r)
{
    char body[128];
    char line[160];

    int blen = snprintf(body, sizeof body, "ts=%ld temp=%.3f hum=%.3f pres=%.3f",
                        r->ts, r->temp, r->hum, r->pres);
    if (blen < 0 || (size_t)blen >= sizeof body)
        return -1;

    uint32_t crc = crc32_buf((const unsigned char *)body, (size_t)blen);
    int llen = snprintf(line, sizeof line, "%s crc=%08lx\n", body, (unsigned long)crc);
    if (llen < 0 || (size_t)llen >= sizeof line)
        return -1;

    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return -1;
    fwrite(line, 1, (size_t)llen, f);
    fclose(f);
    return 0;
}

static void rotate_if_big(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) != 0 || st.st_size < LOG_ROTATE_BYTES)
        return;
    remove(LOG_BACKUP);
    rename(LOG_PATH, LOG_BACKUP);
}

/* Read the log back, verify each line's CRC and compute simple statistics. */
static stats_t analyze_log(void)
{
    stats_t s;
    double sum = 0.0, sumsq = 0.0;
    char line[256];

    memset(&s, 0, sizeof s);
    s.tmin = 1e9;
    s.tmax = -1e9;

    FILE *f = fopen(LOG_PATH, "r");
    if (!f)
        return s;

    while (fgets(line, sizeof line, f)) {
        long ts;
        double t, h, p;
        unsigned long crc;

        char *tag = strstr(line, " crc=");
        if (!tag) {
            s.bad++;
            continue;
        }
        if (sscanf(line, "ts=%ld temp=%lf hum=%lf pres=%lf", &ts, &t, &h, &p) != 4) {
            s.bad++;
            continue;
        }
        if (sscanf(tag, " crc=%lx", &crc) != 1 ||
            crc != crc32_buf((const unsigned char *)line, (size_t)(tag - line))) {
            s.bad++;
            continue;
        }

        sum += t;
        sumsq += t * t;
        s.n++;
        if (t < s.tmin) s.tmin = t;
        if (t > s.tmax) s.tmax = t;
    }
    fclose(f);

    if (s.n > 0) {
        s.mean = sum / (double)s.n;
        s.var = sumsq / (double)s.n - s.mean * s.mean;
    } else {
        s.tmin = 0.0;
        s.tmax = 0.0;
    }
    return s;
}

/* ---------- state file ---------- */

static unsigned long load_state(void)
{
    unsigned long round = 0;
    FILE *f = fopen(STATE_PATH, "r");
    if (f) {
        if (fscanf(f, "round=%lu", &round) != 1)
            round = 0;
        fclose(f);
    }
    return round;
}

static void save_state(unsigned long round, const stats_t *st)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "round=%lu\nsamples=%ld\nmean_temp=%.3f\nbad_lines=%ld\n",
            round, st->n, st->mean, st->bad);
    fclose(f);
}

/* ---------- networking (all failures are silent) ---------- */

static void set_sock_timeouts(int fd, int ms)
{
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t slen, int ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    int rc = connect(fd, sa, slen);
    if (rc < 0) {
        if (errno != EINPROGRESS)
            return -1;

        fd_set wset;
        FD_ZERO(&wset);
        FD_SET(fd, &wset);
        struct timeval tv;
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;

        rc = select(fd + 1, NULL, &wset, NULL, &tv);
        if (rc <= 0)
            return -1;

        int err = 0;
        socklen_t el = sizeof err;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) < 0 || err != 0)
            return -1;
    }

    fcntl(fd, F_SETFL, flags);
    return 0;
}

/* Sends one HTTP/1.0 GET / and reads a bounded amount of the response. */
static size_t http_get_sa(const struct sockaddr *sa, socklen_t slen, const char *host)
{
    size_t got = 0;
    int fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return 0;

    set_sock_timeouts(fd, NET_TIMEOUT_MS);
    if (connect_timeout(fd, sa, slen, NET_TIMEOUT_MS) == 0) {
        char req[256];
        int n = snprintf(req, sizeof req,
                         "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
                         "Connection: close\r\n\r\n", host);
        if (n > 0 && (size_t)n < sizeof req &&
            send(fd, req, (size_t)n, 0) == (ssize_t)n) {
            char buf[512];
            ssize_t r;
            while (got < 4096 && (r = recv(fd, buf, sizeof buf, 0)) > 0)
                got += (size_t)r;
        }
    }

    close(fd);
    return got;
}

static void probe_internal(const char *ip, unsigned long round)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    /* UDP telemetry datagram */
    int ufd = socket(AF_INET, SOCK_DGRAM, 0);
    if (ufd >= 0) {
        char pkt[96];
        int n = snprintf(pkt, sizeof pkt, "TLM seed=%s round=%lu ip=%s\n",
                         SEED_STR, round, ip);
        sa.sin_port = htons(9000);
        if (n > 0)
            sendto(ufd, pkt, (size_t)n, 0, (struct sockaddr *)&sa, sizeof sa);
        close(ufd);
    }

    /* TCP connection attempt on port 8080 */
    sa.sin_port = htons(8080);
    int tfd = socket(AF_INET, SOCK_STREAM, 0);
    if (tfd >= 0) {
        set_sock_timeouts(tfd, NET_TIMEOUT_MS);
        (void)connect_timeout(tfd, (struct sockaddr *)&sa, sizeof sa, NET_TIMEOUT_MS);
        close(tfd);
    }

    /* Simple HTTP request on port 80 */
    sa.sin_port = htons(80);
    (void)http_get_sa((struct sockaddr *)&sa, sizeof sa, ip);
}

static void probe_external(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *ai;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    /* Resolver timeouts are bounded by resolv.conf */
    if (getaddrinfo(host, "80", &hints, &res) != 0)
        return;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        if (http_get_sa(ai->ai_addr, ai->ai_addrlen, host) > 0)
            break;
    }
    freeaddrinfo(res);
}

/* ---------- main loop ---------- */

int main(void)
{
    seed_from_string(SEED_STR);
    unsigned long round = load_state();
    deadline = (long)time(NULL) + RUN_SECONDS;

    while (!past_deadline()) {
        round++;

        /* Sample sensors and append checksummed readings */
        reading_t batch[BATCH];
        for (int i = 0; i < BATCH; ++i) {
            sample_sensors(&batch[i]);
            append_reading(&batch[i]);
        }
        rotate_if_big();

        /* CPU work: sort a copy and take the median temperature */
        reading_t sorted[BATCH];
        memcpy(sorted, batch, sizeof sorted);
        qsort(sorted, BATCH, sizeof sorted[0], cmp_temp);
        double median = sorted[BATCH / 2].temp;

        /* Scratch summary file, cleaned up periodically */
        char scratch[64];
        snprintf(scratch, sizeof scratch, SCRATCH_FMT, (int)(round % 4));
        FILE *sf = fopen(scratch, "w");
        if (sf) {
            fprintf(sf, "round=%lu first_ts=%ld median_temp=%.3f\n",
                    round, batch[0].ts, median);
            fclose(sf);
        }
        if (round % 5 == 0)
            remove(scratch);

        /* Read the log back and compute statistics */
        stats_t st = analyze_log();

        /* Internal endpoints */
        for (size_t i = 0; i < sizeof internal_hosts / sizeof internal_hosts[0]; ++i) {
            if (past_deadline())
                break;
            probe_internal(internal_hosts[i], round);
        }

        /* External endpoints: resolve, then HTTP GET on port 80 */
        for (size_t i = 0; i < sizeof external_hosts / sizeof external_hosts[0]; ++i) {
            if (past_deadline())
                break;
            probe_external(external_hosts[i]);
        }

        save_state(round, &st);

        long remaining = deadline - (long)time(NULL);
        if (remaining <= 0)
            break;
        long wait_ms = remaining * 1000L;
        sleep_ms(wait_ms < SLEEP_MS ? wait_ms : SLEEP_MS);
    }

    return 0;
}
