#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define RUN_SECONDS        120
#define SLEEP_MIN          4
#define SLEEP_JITTER       3
#define CONNECT_TIMEOUT_S  2
#define IO_TIMEOUT_S       2
#define TELEMETRY_PORT     9001
#define RING_SIZE          32
#define LOG_ROTATE_BYTES   4096
#define LOG_TAIL_BYTES     512
#define LOG_PATH           "/tmp/iot_sensor_readings.log"
#define ROT_PATH           "/tmp/iot_sensor_readings.log.1"
#define STATE_PATH         "/tmp/iot_state.dat"
#define SEED_HEX           "f5daa733dd47"

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };

typedef struct {
    long   ts;
    double temp_c;
    double humidity;
} reading_t;

static unsigned long long rng_state;

static unsigned long long rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static double rng_unit(void)
{
    return (double)(rng_next() % 1000000ULL) / 1000000.0;
}

static void init_seed(void)
{
    unsigned long long s = strtoull(SEED_HEX, NULL, 16);
    if (s == 0)
        s = 0x9E3779B97F4A7C15ULL;
    rng_state = s;
}

static double my_sqrt(double x)
{
    double g;
    int i;
    if (x <= 0.0)
        return 0.0;
    g = x;
    for (i = 0; i < 30; i++)
        g = 0.5 * (g + x / g);
    return g;
}

static reading_t read_sensors(double base_t, double base_h)
{
    reading_t r;
    r.ts = (long)time(NULL);
    r.temp_c = base_t + (rng_unit() - 0.5) * 4.0;
    r.humidity = base_h + (rng_unit() - 0.5) * 10.0;
    if (r.humidity < 0.0)
        r.humidity = 0.0;
    if (r.humidity > 100.0)
        r.humidity = 100.0;
    return r;
}

static void format_line(char *buf, size_t sz, const reading_t *r)
{
    snprintf(buf, sz, "ts=%ld,t=%.2f,h=%.2f", r->ts, r->temp_c, r->humidity);
}

static int parse_line(const char *buf, reading_t *r)
{
    return sscanf(buf, "ts=%ld,t=%lf,h=%lf", &r->ts, &r->temp_c, &r->humidity) == 3;
}

static unsigned short fletcher16(const unsigned char *d, size_t n)
{
    unsigned s1 = 0, s2 = 0;
    size_t i;
    for (i = 0; i < n; i++) {
        s1 = (s1 + d[i]) % 255;
        s2 = (s2 + s1) % 255;
    }
    return (unsigned short)((s2 << 8) | s1);
}

static void compute_stats(const reading_t *ring, int count, double *mean, double *sd)
{
    double sum = 0.0, var = 0.0;
    int i;
    if (count <= 0) {
        *mean = 0.0;
        *sd = 0.0;
        return;
    }
    for (i = 0; i < count; i++)
        sum += ring[i].temp_c;
    *mean = sum / count;
    for (i = 0; i < count; i++) {
        double d = ring[i].temp_c - *mean;
        var += d * d;
    }
    *sd = my_sqrt(var / count);
}

static void send_udp_telemetry(const char *ip, const char *payload)
{
    struct sockaddr_in sa;
    struct timeval tv;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    tv.tv_sec = IO_TIMEOUT_S;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, payload, strlen(payload), MSG_NOSIGNAL,
               (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static int connect_timeout(const struct sockaddr *sa, socklen_t len, int secs)
{
    int fd, flags, rc, err = 0;
    socklen_t el = sizeof err;
    fd_set wfds;
    struct timeval tv;

    fd = socket(sa->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, sa, len);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = secs;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);

    tv.tv_sec = IO_TIMEOUT_S;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

static int http_exchange(int fd, const char *host, const char *path)
{
    char req[384];
    char buf[256];
    int n, code = -1;
    ssize_t r;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: sensor-node/1.0\r\n"
                 "Connection: close\r\n\r\n", path, host);
    if (n <= 0 || (size_t)n >= sizeof req)
        return -1;
    if (send(fd, req, (size_t)n, MSG_NOSIGNAL) != n)
        return -1;

    r = recv(fd, buf, sizeof buf - 1, 0);
    if (r <= 0)
        return -1;
    buf[r] = '\0';
    if (sscanf(buf, "HTTP/%*d.%*d %d", &code) != 1)
        code = -1;
    return code;
}

static int probe_internal(const char *ip)
{
    struct sockaddr_in sa;
    int fd, code = -1;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(80);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    fd = connect_timeout((struct sockaddr *)&sa, sizeof sa, CONNECT_TIMEOUT_S);
    if (fd < 0)
        return -1;
    code = http_exchange(fd, ip, "/telemetry");
    close(fd);
    return code;
}

static int fetch_external(const char *host)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1, code = -1, gr;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    gr = getaddrinfo(host, "80", &hints, &res);
    if (gr != 0 || res == NULL)
        return -1;

    for (ai = res; ai != NULL && fd < 0; ai = ai->ai_next)
        fd = connect_timeout(ai->ai_addr, ai->ai_addrlen, CONNECT_TIMEOUT_S);
    freeaddrinfo(res);

    if (fd < 0)
        return -1;
    code = http_exchange(fd, host, "/");
    close(fd);
    return code;
}

static void append_log(const char *line)
{
    int fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0)
        return;
    write(fd, line, strlen(line));
    write(fd, "\n", 1);
    close(fd);
}

static void maybe_rotate_log(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size >= LOG_ROTATE_BYTES) {
        unlink(ROT_PATH);
        rename(LOG_PATH, ROT_PATH);
    }
}

static int count_tail_lines(void)
{
    FILE *f;
    char buf[LOG_TAIL_BYTES + 1];
    long size;
    size_t got;
    int lines = 0, i;

    f = fopen(LOG_PATH, "r");
    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    if (size > LOG_TAIL_BYTES)
        fseek(f, size - LOG_TAIL_BYTES, SEEK_SET);
    else
        fseek(f, 0, SEEK_SET);

    got = fread(buf, 1, LOG_TAIL_BYTES, f);
    fclose(f);
    for (i = 0; i < (int)got; i++)
        if (buf[i] == '\n')
            lines++;
    return lines;
}

static void save_state(int iter, double t, double h)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iter=%d\nlast_t=%.2f\nlast_h=%.2f\n", iter, t, h);
    fclose(f);
}

static int load_state(int *iter)
{
    FILE *f = fopen(STATE_PATH, "r");
    int ok;
    if (!f)
        return 0;
    ok = fscanf(f, "iter=%d", iter) == 1;
    fclose(f);
    return ok;
}

int main(void)
{
    static reading_t ring[RING_SIZE];
    char line[160];
    char payload[256];
    int ring_count = 0, ring_pos = 0;
    int iter = 0, prev_iter = 0;
    int i, wait, remain;
    double base_t, base_h, cur_t = 0.0, cur_h = 0.0;
    double mean, sd;
    time_t start, now;
    reading_t r, back;
    unsigned short ck;

    signal(SIGPIPE, SIG_IGN);
    init_seed();

    base_t = 18.0 + rng_unit() * 10.0;
    base_h = 40.0 + rng_unit() * 30.0;

    if (load_state(&prev_iter))
        iter = prev_iter;

    start = time(NULL);

    for (;;) {
        now = time(NULL);
        if (difftime(now, start) >= RUN_SECONDS)
            break;

        iter++;

        /* Simulated sensor read */
        r = read_sensors(base_t, base_h);
        ring[ring_pos] = r;
        ring_pos = (ring_pos + 1) % RING_SIZE;
        if (ring_count < RING_SIZE)
            ring_count++;
        cur_t = r.temp_c;
        cur_h = r.humidity;

        /* CPU work: format, checksum, parse back, statistics */
        format_line(line, sizeof line, &r);
        ck = fletcher16((const unsigned char *)line, strlen(line));
        if (parse_line(line, &back) == 0)
            back = r;
        compute_stats(ring, ring_count, &mean, &sd);

        snprintf(payload, sizeof payload, "%s,ck=%04x,mean=%.2f,sd=%.2f,iter=%d\n",
                 line, ck, mean, sd, iter);

        /* Local file activity */
        append_log(payload);
        maybe_rotate_log();
        save_state(iter, cur_t, cur_h);

        /* UDP telemetry and TCP/HTTP probes to internal addresses */
        for (i = 0; i < (int)(sizeof internal_hosts / sizeof internal_hosts[0]); i++) {
            send_udp_telemetry(internal_hosts[i], payload);
            probe_internal(internal_hosts[i]);
        }

        /* DNS lookup and HTTP GET to external hosts (failures are silent) */
        for (i = 0; i < (int)(sizeof external_hosts / sizeof external_hosts[0]); i++)
            fetch_external(external_hosts[i]);

        /* Read back local state and log tail */
        (void)count_tail_lines();
        (void)load_state(&prev_iter);

        if (iter % 6 == 0)
            unlink(ROT_PATH);

        /* Jittered sleep, bounded so the run ends near RUN_SECONDS */
        wait = SLEEP_MIN + (int)(rng_next() % (SLEEP_JITTER + 1));
        now = time(NULL);
        remain = RUN_SECONDS - (int)difftime(now, start);
        if (remain <= 0)
            break;
        if (wait > remain)
            wait = remain;
        sleep((unsigned)wait);
    }

    return 0;
}
