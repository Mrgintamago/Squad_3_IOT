#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define VARIATION_SEED   0x3e4cff5efe94ULL
#define RUN_SECONDS      120
#define LOOP_SLEEP_SEC   2
#define BATCH_MAX        16
#define MSG_MAX          128
#define RING_SIZE        64
#define TELEMETRY_PORT   1883
#define LOG_PATH         "/tmp/iot_readings.log"
#define LOG_BACKUP_PATH  "/tmp/iot_readings.log.1"
#define STATE_PATH       "/tmp/iot_state.txt"
#define LOG_ROTATE_BYTES (16 * 1024)
#define IO_TIMEOUT_SEC   2
#define DNS_TIMEOUT_SEC  3

static const char *internal_hosts[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *external_hosts[] = {"www.google.com", "www.bing.com", "example.com"};
#define N_INTERNAL (sizeof(internal_hosts) / sizeof(internal_hosts[0]))
#define N_EXTERNAL (sizeof(external_hosts) / sizeof(external_hosts[0]))

typedef struct {
    char   items[BATCH_MAX][MSG_MAX];
    size_t count;
} batch_t;

static double ring[RING_SIZE];
static size_t ring_n = 0;
static unsigned long log_lines = 0;

static void ring_push(double v)
{
    ring[ring_n % RING_SIZE] = v;
    ring_n++;
}

static void ring_stats(double *mean, double *var, double *mn, double *mx)
{
    size_t n = ring_n < RING_SIZE ? ring_n : RING_SIZE;
    double s = 0.0, ss = 0.0;
    *mn = *mx = ring[0];
    for (size_t i = 0; i < n; i++) {
        double v = ring[i];
        s += v;
        ss += v * v;
        if (v < *mn) *mn = v;
        if (v > *mx) *mx = v;
    }
    *mean = s / n;
    *var = ss / n - (*mean) * (*mean);
    if (*var < 0.0) *var = 0.0;
}

static uint32_t crc32_update(uint32_t crc, const unsigned char *p, size_t n)
{
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void batch_add(batch_t *b, const char *msg)
{
    if (b->count >= BATCH_MAX)
        return;
    strncpy(b->items[b->count], msg, MSG_MAX - 1);
    b->items[b->count][MSG_MAX - 1] = '\0';
    b->count++;
}

static void count_lines(void)
{
    FILE *f = fopen(LOG_PATH, "r");
    char line[512];
    unsigned long n = 0;
    if (!f)
        return;
    while (fgets(line, sizeof line, f))
        n++;
    fclose(f);
    log_lines = n;
}

static void rotate_if_needed(void)
{
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_ROTATE_BYTES) {
        unlink(LOG_BACKUP_PATH);
        rename(LOG_PATH, LOG_BACKUP_PATH);
    }
}

static void udp_send(const char *ip, const char *buf, size_t len)
{
    struct sockaddr_in sa;
    struct timeval tv = {IO_TIMEOUT_SEC, 0};
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(TELEMETRY_PORT);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1)
        sendto(fd, buf, len, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static int tcp_connect_timeout(const char *ip, uint16_t port, int timeout_sec)
{
    struct sockaddr_in sa;
    struct timeval tv;
    int flags, rc, err;
    socklen_t el;
    fd_set wfds;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        err = 0;
        el = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    tv.tv_sec = timeout_sec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

static void tcp_probe(const char *ip, uint16_t port)
{
    int fd = tcp_connect_timeout(ip, port, IO_TIMEOUT_SEC);
    if (fd >= 0)
        close(fd);
}

static void http_get(const char *ip, const char *host)
{
    char req[256];
    char resp[512];
    int n;
    int fd = tcp_connect_timeout(ip, 80, IO_TIMEOUT_SEC);
    if (fd < 0)
        return;
    n = snprintf(req, sizeof req,
                 "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
                 "Connection: close\r\n\r\n", host);
    send(fd, req, (size_t)n, 0);
    recv(fd, resp, sizeof resp - 1, 0);
    close(fd);
}

/* Name resolution runs in a short-lived child so a slow resolver cannot stall the loop. */
static int resolve_with_timeout(const char *name, char *ip, size_t iplen)
{
    int fds[2];
    pid_t pid;
    fd_set rfds;
    struct timeval tv;
    int ok = -1;
    int n;

    ip[0] = '\0';
    if (pipe(fds) < 0)
        return -1;

    pid = fork();
    if (pid < 0) {
        close(fds[0]);
        close(fds[1]);
        return -1;
    }

    if (pid == 0) {
        struct addrinfo hints;
        struct addrinfo *res = NULL;
        char buf[64] = {0};
        close(fds[0]);
        memset(&hints, 0, sizeof hints);
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        if (getaddrinfo(name, NULL, &hints, &res) == 0 && res) {
            struct sockaddr_in *sin = (struct sockaddr_in *)res->ai_addr;
            inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof buf);
            freeaddrinfo(res);
        }
        if (write(fds[1], buf, strlen(buf)) < 0) {
            /* nothing to do; parent treats empty result as failure */
        }
        close(fds[1]);
        _exit(0);
    }

    close(fds[1]);
    FD_ZERO(&rfds);
    FD_SET(fds[0], &rfds);
    tv.tv_sec = DNS_TIMEOUT_SEC;
    tv.tv_usec = 0;
    n = select(fds[0] + 1, &rfds, NULL, NULL, &tv);
    if (n > 0) {
        ssize_t r = read(fds[0], ip, iplen - 1);
        if (r > 0) {
            ip[r] = '\0';
            ok = 0;
        }
    }
    close(fds[0]);
    if (ok != 0)
        kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    if (ok != 0)
        ip[0] = '\0';
    return ok;
}

static void external_round(unsigned *dns_ok, unsigned *dns_fail)
{
    for (size_t i = 0; i < N_EXTERNAL; i++) {
        char ip[64];
        if (resolve_with_timeout(external_hosts[i], ip, sizeof ip) == 0) {
            (*dns_ok)++;
            http_get(ip, external_hosts[i]);
        } else {
            (*dns_fail)++;
        }
    }
}

static void flush_batch(batch_t *b, unsigned *flushes)
{
    static char payload[BATCH_MAX * (MSG_MAX + 1) + 1];
    FILE *f;
    size_t len = 0;
    uint32_t crc;

    if (b->count == 0)
        return;

    payload[0] = '\0';
    for (size_t i = 0; i < b->count; i++) {
        if (i > 0)
            strcat(payload, ";");
        strcat(payload, b->items[i]);
    }
    len = strlen(payload);
    crc = crc32_update(0, (const unsigned char *)payload, len);

    rotate_if_needed();
    f = fopen(LOG_PATH, "a");
    if (f) {
        fprintf(f, "%ld,%08lx,%zu,%s\n", (long)time(NULL),
                (unsigned long)crc, b->count, payload);
        fclose(f);
    }
    count_lines();

    for (size_t i = 0; i < N_INTERNAL; i++)
        udp_send(internal_hosts[i], payload, len < 1024 ? len : 1024);

    (*flushes)++;
    b->count = 0;
}

static void write_state(unsigned iter, unsigned flushes, unsigned dns_ok, unsigned dns_fail)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "iter=%u\nflushes=%u\ndns_ok=%u\ndns_fail=%u\nlog_lines=%lu\nupdated=%ld\n",
            iter, flushes, dns_ok, dns_fail, log_lines, (long)time(NULL));
    fclose(f);
}

int main(void)
{
    time_t start;
    unsigned iter = 0, flushes = 0, dns_ok = 0, dns_fail = 0;
    batch_t batch;

    memset(&batch, 0, sizeof batch);
    signal(SIGPIPE, SIG_IGN);
    srand((unsigned)time(NULL) ^ (unsigned)(VARIATION_SEED & 0xffffffffULL));

    start = time(NULL);
    while ((time(NULL) - start) < RUN_SECONDS) {
        double temp, hum, mean, var, mn, mx;
        char msg[MSG_MAX];
        time_t now;

        iter++;
        temp = 20.0 + (rand() % 1000) / 200.0;
        hum = 40.0 + (rand() % 1000) / 50.0;
        ring_push(temp);
        ring_stats(&mean, &var, &mn, &mx);

        now = time(NULL);
        snprintf(msg, sizeof msg,
                 "{\"dev\":\"sensor-%02u\",\"ts\":%ld,\"t\":%.2f,\"h\":%.2f,\"mean\":%.2f}",
                 iter % 4 + 1, (long)now, temp, hum, mean);
        batch_add(&batch, msg);

        if (batch.count >= BATCH_MAX || iter % 5 == 0)
            flush_batch(&batch, &flushes);

        if (iter % 3 == 0) {
            char hb[160];
            int n = snprintf(hb, sizeof hb,
                             "hb seq=%u mean=%.2f var=%.4f min=%.2f max=%.2f",
                             iter, mean, var, mn, mx);
            for (size_t i = 0; i < N_INTERNAL; i++)
                udp_send(internal_hosts[i], hb, (size_t)n);
        }

        if (iter % 4 == 0) {
            for (size_t i = 0; i < N_INTERNAL; i++)
                tcp_probe(internal_hosts[i], TELEMETRY_PORT);
        }

        if (iter % 6 == 0) {
            for (size_t i = 0; i < N_INTERNAL; i++)
                http_get(internal_hosts[i], internal_hosts[i]);
        }

        if (iter % 10 == 0)
            external_round(&dns_ok, &dns_fail);

        write_state(iter, flushes, dns_ok, dns_fail);
        sleep(LOOP_SLEEP_SEC);
    }

    flush_batch(&batch, &flushes);
    write_state(iter, flushes, dns_ok, dns_fail);
    return 0;
}
