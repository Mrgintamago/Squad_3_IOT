#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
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

#define RUN_SECONDS         120
#define ITER_SLEEP_SECONDS  4
#define SAMPLES_PER_ITER    16
#define LOG_DIR             "/tmp/iot_telemetry"
#define LOG_FILE            LOG_DIR "/readings.log"
#define LOG_ROTATED_PREFIX  "readings.log."
#define STATE_FILE          LOG_DIR "/state.txt"
#define LOG_MAX_BYTES       2048L
#define LOG_MAX_AGE_SEC     45
#define NET_TIMEOUT_SEC     2
#define TELEMETRY_PORT      9999
#define DEVICE_ID           "iot-node-01"
#define RNG_SEED            0x0fbc60e46e32ULL

static const char *internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
static const size_t n_internal = sizeof internal_hosts / sizeof internal_hosts[0];
static const size_t n_external = sizeof external_hosts / sizeof external_hosts[0];

static uint64_t rng_state = RNG_SEED;

static uint32_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state & 0xffffffffu);
}

static uint16_t fletcher16(const unsigned char *data, size_t len)
{
    uint16_t sum1 = 0, sum2 = 0;
    size_t i;

    for (i = 0; i < len; i++) {
        sum1 = (uint16_t)((sum1 + data[i]) % 255);
        sum2 = (uint16_t)((sum2 + sum1) % 255);
    }
    return (uint16_t)((sum2 << 8) | sum1);
}

static void append_log(const char *line)
{
    FILE *f = fopen(LOG_FILE, "a");

    if (!f)
        return;
    fputs(line, f);
    fputc('\n', f);
    fclose(f);
}

static void sensor_work(unsigned long iter)
{
    double samples[SAMPLES_PER_ITER];
    double sum = 0.0, sq = 0.0, mean, var, d;
    char body[224], line[256];
    int i;

    for (i = 0; i < SAMPLES_PER_ITER; i++) {
        samples[i] = 20.0 + (rng_next() % 1000) / 100.0;
        sum += samples[i];
    }
    mean = sum / SAMPLES_PER_ITER;

    for (i = 0; i < SAMPLES_PER_ITER; i++) {
        d = samples[i] - mean;
        sq += d * d;
    }
    var = sq / SAMPLES_PER_ITER;

    snprintf(body, sizeof body,
             "%s iter=%lu ts=%lu mean=%.3f var=%.3f",
             DEVICE_ID, iter, (unsigned long)time(NULL), mean, var);
    snprintf(line, sizeof line, "%s csum=%04x", body,
             (unsigned)fletcher16((const unsigned char *)body, strlen(body)));
    append_log(line);
}

static void rotate_logs(void)
{
    struct stat st;
    struct dirent *de;
    DIR *dir;
    time_t now = time(NULL);
    char path[256];

    if (stat(LOG_FILE, &st) == 0 && st.st_size >= LOG_MAX_BYTES) {
        snprintf(path, sizeof path, "%s.%lu", LOG_FILE, (unsigned long)now);
        rename(LOG_FILE, path);
    }

    dir = opendir(LOG_DIR);
    if (!dir)
        return;

    while ((de = readdir(dir)) != NULL) {
        if (strncmp(de->d_name, LOG_ROTATED_PREFIX,
                    strlen(LOG_ROTATED_PREFIX)) != 0)
            continue;
        snprintf(path, sizeof path, LOG_DIR "/%s", de->d_name);
        if (stat(path, &st) == 0 && now - st.st_mtime > LOG_MAX_AGE_SEC)
            remove(path);
    }
    closedir(dir);
}

static unsigned long load_state(void)
{
    unsigned long iter = 0;
    FILE *f = fopen(STATE_FILE, "r");

    if (f) {
        if (fscanf(f, "%lu", &iter) != 1)
            iter = 0;
        fclose(f);
    }
    return iter;
}

static void save_state(unsigned long iter)
{
    FILE *f = fopen(STATE_FILE, "w");

    if (!f)
        return;
    fprintf(f, "%lu\n", iter);
    fclose(f);
}

static int make_sockaddr(const char *ip, uint16_t port, struct sockaddr_in *sin)
{
    memset(sin, 0, sizeof *sin);
    sin->sin_family = AF_INET;
    sin->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sin->sin_addr) == 1 ? 0 : -1;
}

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len,
                           int seconds)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc, err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    rc = connect(fd, sa, len);
    if (rc < 0 && errno == EINPROGRESS) {
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = seconds;
        tv.tv_usec = 0;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0 &&
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) == 0 &&
            err == 0)
            rc = 0;
        else
            rc = -1;
    }

    fcntl(fd, F_SETFL, flags);
    return rc;
}

static void set_io_timeout(int fd)
{
    struct timeval tv;

    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int tcp_connect(const struct sockaddr_in *sin)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0)
        return -1;

    if (connect_timeout(fd, (const struct sockaddr *)sin, sizeof *sin,
                        NET_TIMEOUT_SEC) < 0) {
        close(fd);
        return -1;
    }
    set_io_timeout(fd);
    return fd;
}

static int resolve_ipv4(const char *host, uint16_t port, struct sockaddr_in *sin)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, NULL, &hints, &res);
    if (rc != 0 || res == NULL) {
        if (res)
            freeaddrinfo(res);
        return -1;
    }

    memset(sin, 0, sizeof *sin);
    memcpy(sin, res->ai_addr,
           res->ai_addrlen < sizeof *sin ? res->ai_addrlen : sizeof *sin);
    sin->sin_port = htons(port);
    freeaddrinfo(res);
    return 0;
}

static int http_get(const struct sockaddr_in *sin, const char *host_header,
                    const char *label)
{
    char req[256], resp[256], line[320];
    char *eol;
    ssize_t n;
    int fd;

    snprintf(req, sizeof req,
             "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: " DEVICE_ID
             "\r\nConnection: close\r\n\r\n",
             host_header);

    fd = tcp_connect(sin);
    if (fd < 0)
        return -1;

    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    n = recv(fd, resp, sizeof resp - 1, 0);
    close(fd);
    if (n <= 0)
        return -1;

    resp[n] = '\0';
    eol = strpbrk(resp, "\r\n");
    if (eol)
        *eol = '\0';

    snprintf(line, sizeof line, "%s http host=%s status=\"%s\"",
             label, host_header, resp);
    append_log(line);
    return 0;
}

static void network_round(unsigned long iter)
{
    struct sockaddr_in sin;
    char msg[160], line[256], addr[INET_ADDRSTRLEN];
    size_t i;
    int udp, fd;

    udp = socket(AF_INET, SOCK_DGRAM, 0);

    for (i = 0; i < n_internal; i++) {
        if (make_sockaddr(internal_hosts[i], TELEMETRY_PORT, &sin) != 0)
            continue;

        if (udp >= 0) {
            snprintf(msg, sizeof msg,
                     "{\"dev\":\"%s\",\"seq\":%lu,\"peer\":\"%s\"}",
                     DEVICE_ID, iter, internal_hosts[i]);
            sendto(udp, msg, strlen(msg), 0,
                   (const struct sockaddr *)&sin, sizeof sin);
        }

        if (make_sockaddr(internal_hosts[i], 1883, &sin) == 0) {
            fd = tcp_connect(&sin);
            if (fd >= 0)
                close(fd);
        }

        if (make_sockaddr(internal_hosts[i], 80, &sin) == 0)
            http_get(&sin, internal_hosts[i], "internal");
    }

    if (udp >= 0)
        close(udp);

    for (i = 0; i < n_external; i++) {
        if (resolve_ipv4(external_hosts[i], 80, &sin) != 0) {
            snprintf(line, sizeof line, "dns host=%s result=failed",
                     external_hosts[i]);
            append_log(line);
            continue;
        }

        inet_ntop(AF_INET, &sin.sin_addr, addr, sizeof addr);
        snprintf(line, sizeof line, "dns host=%s addr=%s",
                 external_hosts[i], addr);
        append_log(line);

        http_get(&sin, external_hosts[i], "external");
    }
}

int main(void)
{
    time_t start = time(NULL);
    unsigned long iter;

    mkdir(LOG_DIR, 0755);
    iter = load_state();

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        iter++;
        sensor_work(iter);
        network_round(iter);
        rotate_logs();
        save_state(iter);
        sleep(ITER_SLEEP_SECONDS);
    }

    return 0;
}
