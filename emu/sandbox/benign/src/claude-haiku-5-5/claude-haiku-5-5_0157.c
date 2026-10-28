#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdarg.h>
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

#define RUN_SECONDS       120
#define SLEEP_BETWEEN     5
#define IO_TIMEOUT_SEC    2
#define LOG_PATH          "/tmp/iot_telemetry.log"
#define LOG_PATH_OLD      "/tmp/iot_telemetry.log.1"
#define STATE_PATH        "/tmp/iot_telemetry.state"
#define READINGS_PATH     "/tmp/iot_sensor_readings.bin"
#define LOG_ROTATE_BYTES  (32 * 1024)
#define READINGS_LIMIT    (128 * 1024)
#define READINGS_PER_RUN  32
#define UDP_PORT          9999
#define TCP_PORT          8080
#define HTTP_PORT         80
#define PAYLOAD_SZ        512
#define SEED_STRING       "34fae8072126"

static const char *const internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *const external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL ((int)(sizeof internal_hosts / sizeof internal_hosts[0]))
#define N_EXTERNAL ((int)(sizeof external_hosts / sizeof external_hosts[0]))

typedef struct {
    float t;
    float h;
    float p;
    uint32_t ts;
} reading_t;

#define RECS_BYTES (sizeof(reading_t) * READINGS_PER_RUN)

typedef struct {
    unsigned int iteration;
    uint32_t last_crc;
    uint32_t seed;
} device_state_t;

typedef struct {
    double mean;
    double var;
    double min;
    double max;
} stats_t;

static uint32_t seed_from_string(const char *s)
{
    uint32_t h = 5381u;
    for (; *s; s++)
        h = h * 33u + (unsigned char)*s;
    return h;
}

static uint32_t crc32_buf(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++) {
            if (crc & 1u)
                crc = (crc >> 1) ^ 0xEDB88320u;
            else
                crc >>= 1;
        }
    }
    return ~crc;
}

static double rand_unit(unsigned int *state)
{
    return (double)rand_r(state) / ((double)RAND_MAX + 1.0);
}

static void log_event(const char *fmt, ...)
{
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);

    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    fprintf(f, "%ld %s\n", (long)time(NULL), line);
    fclose(f);
}

static void rotate_log_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES)
        rename(LOG_PATH, LOG_PATH_OLD);
}

static void load_state(device_state_t *s)
{
    FILE *f = fopen(STATE_PATH, "r");
    if (!f)
        return;
    unsigned int it = 0, crc = 0;
    if (fscanf(f, "%u %u", &it, &crc) == 2) {
        s->iteration = it;
        s->last_crc = crc;
    }
    fclose(f);
}

static void save_state(const device_state_t *s)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "%u %u\n", s->iteration, (unsigned int)s->last_crc);
    fclose(f);
}

static void generate_readings(reading_t *out, int n, unsigned int *rs, uint32_t base_ts)
{
    float t = 21.0f, h = 45.0f, p = 1013.0f;
    for (int i = 0; i < n; i++) {
        t += (float)(rand_unit(rs) - 0.5) * 0.4f;
        h += (float)(rand_unit(rs) - 0.5) * 0.8f;
        p += (float)(rand_unit(rs) - 0.5) * 0.2f;
        out[i].t = t;
        out[i].h = h;
        out[i].p = p;
        out[i].ts = base_ts + (uint32_t)i;
    }
}

static stats_t compute_stats(const float *v, int n)
{
    stats_t s;
    double sum = 0.0, sq = 0.0;
    s.min = s.max = v[0];
    for (int i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < s.min)
            s.min = v[i];
        if (v[i] > s.max)
            s.max = v[i];
    }
    s.mean = sum / n;
    for (int i = 0; i < n; i++) {
        double d = v[i] - s.mean;
        sq += d * d;
    }
    s.var = sq / n;
    return s;
}

static void set_io_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        struct timeval tv;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = IO_TIMEOUT_SEC;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) == 1) {
            int err = 0;
            socklen_t el = sizeof err;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = err ? -1 : 0;
        } else {
            rc = -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

static void send_udp_telemetry(const char *ip, const char *payload, size_t len)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(UDP_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    set_io_timeouts(fd);
    sendto(fd, payload, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static int tcp_probe(const char *ip, uint16_t port)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_io_timeouts(fd);
    int rc = connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return rc;
}

static int http_get(const char *host, const char *path, size_t *bytes_out)
{
    struct addrinfo hints, *res = NULL, *ai;
    char port[8];
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(port, sizeof port, "%d", HTTP_PORT);

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        set_io_timeouts(fd);
        if (connect_timeout(fd, ai->ai_addr, ai->ai_addrlen) == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0)
        return -1;

    char req[384];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\n"
                     "User-Agent: iot-telemetry/1.0\r\nConnection: close\r\n\r\n",
                     path, host);

    size_t total = 0;
    if (n > 0 && send(fd, req, (size_t)n, 0) == n) {
        char buf[512];
        ssize_t r;
        while ((r = recv(fd, buf, sizeof buf, 0)) > 0) {
            total += (size_t)r;
            if (total > 16384)
                break;
        }
    }
    close(fd);

    if (bytes_out)
        *bytes_out = total;
    return 0;
}

static uint32_t append_and_verify_readings(const reading_t *recs)
{
    unsigned char back[RECS_BYTES];
    long off = -1;

    FILE *f = fopen(READINGS_PATH, "ab");
    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    off = ftell(f);
    if (fwrite(recs, sizeof recs[0], READINGS_PER_RUN, f) != READINGS_PER_RUN) {
        fclose(f);
        log_event("readings write short");
        return 0;
    }
    fclose(f);

    f = fopen(READINGS_PATH, "rb");
    if (!f)
        return 0;
    size_t got = 0;
    if (off >= 0 && fseek(f, off, SEEK_SET) == 0)
        got = fread(back, 1, RECS_BYTES, f);
    fclose(f);

    if (got != RECS_BYTES) {
        log_event("readback short got=%zu", got);
        return 0;
    }

    uint32_t written_crc = crc32_buf((const unsigned char *)recs, RECS_BYTES);
    uint32_t read_crc = crc32_buf(back, got);
    if (written_crc != read_crc)
        log_event("readback crc mismatch");
    return read_crc;
}

int main(void)
{
    device_state_t st;
    st.iteration = 0;
    st.last_crc = 0;
    st.seed = seed_from_string(SEED_STRING);
    load_state(&st);

    unsigned int rs = st.seed ^ st.iteration;
    time_t start = time(NULL);

    log_event("boot seed=%s iter=%u", SEED_STRING, st.iteration);

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        reading_t recs[READINGS_PER_RUN];
        float tbuf[READINGS_PER_RUN];
        char payload[PAYLOAD_SZ];
        size_t got = 0;

        st.iteration++;
        rotate_log_if_needed();

        /* Sensor batch, statistics and checksum */
        generate_readings(recs, READINGS_PER_RUN, &rs, (uint32_t)time(NULL));
        for (int i = 0; i < READINGS_PER_RUN; i++)
            tbuf[i] = recs[i].t;
        stats_t ts = compute_stats(tbuf, READINGS_PER_RUN);

        st.last_crc = append_and_verify_readings(recs);

        /* Telemetry payload */
        int plen = snprintf(payload, sizeof payload,
                            "{\"it\":%u,\"mean_t\":%.3f,\"var_t\":%.4f,"
                            "\"min_t\":%.2f,\"max_t\":%.2f,\"crc\":%u}",
                            st.iteration, ts.mean, ts.var, ts.min, ts.max,
                            (unsigned int)st.last_crc);
        if (plen < 0)
            plen = 0;
        if ((size_t)plen >= sizeof payload)
            plen = (int)sizeof payload - 1;

        /* Internal endpoints: UDP telemetry, TCP probe, HTTP request */
        for (int i = 0; i < N_INTERNAL; i++)
            send_udp_telemetry(internal_hosts[i], payload, (size_t)plen);

        const char *int_host = internal_hosts[st.iteration % N_INTERNAL];
        int tcp_rc = tcp_probe(int_host, TCP_PORT);
        int int_http_rc = http_get(int_host, "/status", &got);
        log_event("internal host=%s tcp=%d http=%d bytes=%zu",
                  int_host, tcp_rc, int_http_rc, got);

        /* External endpoints: DNS resolve then HTTP GET on port 80 */
        for (int i = 0; i < N_EXTERNAL; i++) {
            got = 0;
            int rc = http_get(external_hosts[i], "/", &got);
            log_event("external host=%s rc=%d bytes=%zu",
                      external_hosts[i], rc, got);
        }

        /* Occasional housekeeping of files under /tmp */
        if (st.iteration % 10 == 0) {
            struct stat rst;
            if (stat(READINGS_PATH, &rst) == 0 && rst.st_size > READINGS_LIMIT)
                unlink(READINGS_PATH);
        }
        if (st.iteration % 7 == 0)
            unlink(LOG_PATH_OLD);

        log_event("iter=%u crc=%08x mean=%.3f", st.iteration,
                  (unsigned int)st.last_crc, ts.mean);
        save_state(&st);

        /* Sleep between iterations without overrunning the run window */
        double elapsed = difftime(time(NULL), start);
        int remaining = RUN_SECONDS - (int)elapsed;
        if (remaining <= 0)
            break;
        sleep(remaining < SLEEP_BETWEEN ? (unsigned int)remaining : SLEEP_BETWEEN);
    }

    log_event("exit iter=%u", st.iteration);
    save_state(&st);
    return 0;
}
