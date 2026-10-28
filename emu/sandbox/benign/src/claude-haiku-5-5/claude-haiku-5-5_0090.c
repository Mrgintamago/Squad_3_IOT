#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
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

#define RUN_SECONDS     120
#define LOOP_SLEEP_SEC  1
#define IO_TIMEOUT_SEC  2
#define DEVICE_SEED     0x74b5b905u
#define ROTATE_BYTES   (64 * 1024)
#define READ_CHUNK      512

#define LOG_PATH   "/tmp/iot_telemetry.log"
#define DATA_PATH  "/tmp/iot_readings.csv"
#define STATE_PATH "/tmp/iot_state.dat"
#define BAK_PATH   "/tmp/iot_readings.csv.1"

static uint32_t rng_state = DEVICE_SEED;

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

/* Simulated sensors: slowly drifting temperature and humidity with noise. */
static void read_sensors(double *temp, double *hum)
{
    static double t_base = 21.5;
    static double h_base = 48.0;

    t_base += (rng_unit() - 0.5) * 0.4;
    h_base += (rng_unit() - 0.5) * 1.0;

    if (t_base < 10.0) t_base = 10.0;
    if (t_base > 35.0) t_base = 35.0;
    if (h_base < 20.0) h_base = 20.0;
    if (h_base > 90.0) h_base = 90.0;

    *temp = t_base + (rng_unit() - 0.5) * 0.2;
    *hum  = h_base + (rng_unit() - 0.5) * 0.5;
}

static void set_io_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = IO_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/*
 * Resolve host (IPv4 literal or name) and connect with a bounded timeout.
 * Returns a connected blocking socket, or -1 on any failure.
 * Note: getaddrinfo() is bounded by the resolver's own timeout settings.
 */
static int connect_timeout(const char *host, const char *port)
{
    struct addrinfo hints, *res, *ai;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_NUMERICSERV;

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        int flags, rc, err = 0;
        socklen_t len = sizeof err;
        fd_set wfds;
        struct timeval tv;

        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;

        flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);

        rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
        if (rc != 0 && errno == EINPROGRESS) {
            FD_ZERO(&wfds);
            FD_SET(fd, &wfds);
            tv.tv_sec = IO_TIMEOUT_SEC;
            tv.tv_usec = 0;
            if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0) {
                getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
                rc = (err == 0) ? 0 : -1;
            } else {
                rc = -1;
            }
        }

        if (rc == 0) {
            fcntl(fd, F_SETFL, flags);
            set_io_timeouts(fd);
            break;
        }

        close(fd);
        fd = -1;
    }

    freeaddrinfo(res);
    return fd;
}

static void send_udp_telemetry(const char *ip, int port, const char *msg)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) == 1) {
        set_io_timeouts(fd);
        sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof sa);
    }
    close(fd);
}

/* Simple HTTP/1.0 GET on port 80. Returns HTTP status code or -1. */
static int http_get(const char *host, const char *path)
{
    char req[256];
    char buf[READ_CHUNK];
    int fd, n, status = -1;
    ssize_t r;

    fd = connect_timeout(host, "80");
    if (fd < 0)
        return -1;

    n = snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\n"
                 "Host: %s\r\n"
                 "User-Agent: iot-sensor/1.0\r\n"
                 "Connection: close\r\n\r\n",
                 path, host);
    if (n > 0)
        send(fd, req, (size_t)n, 0);

    r = recv(fd, buf, sizeof buf - 1, 0);
    if (r > 0) {
        buf[r] = '\0';
        sscanf(buf, "HTTP/%*s %d", &status);
    }

    close(fd);
    return status;
}

static void append_line(const char *path, const char *line)
{
    FILE *fp = fopen(path, "a");
    if (fp) {
        fputs(line, fp);
        fclose(fp);
    }
}

/* Fletcher-16 over a buffer; used as a cheap integrity checksum. */
static uint16_t fletcher16(const unsigned char *data, size_t len)
{
    uint32_t c0 = 0, c1 = 0;
    size_t i;
    for (i = 0; i < len; i++) {
        c0 = (c0 + data[i]) % 255;
        c1 = (c1 + c0) % 255;
    }
    return (uint16_t)((c1 << 8) | c0);
}

/* Read the readings file back, returning its checksum and line count. */
static void read_back(const char *path, uint16_t *sum, unsigned long *lines)
{
    FILE *fp = fopen(path, "r");
    unsigned char chunk[READ_CHUNK];
    uint32_t c0 = 0, c1 = 0;
    size_t n, i;

    *sum = 0;
    *lines = 0;
    if (!fp)
        return;

    while ((n = fread(chunk, 1, sizeof chunk, fp)) > 0) {
        for (i = 0; i < n; i++) {
            if (chunk[i] == '\n')
                (*lines)++;
            c0 = (c0 + chunk[i]) % 255;
            c1 = (c1 + c0) % 255;
        }
    }
    *sum = (uint16_t)((c1 << 8) | c0);
    fclose(fp);
}

/* Rotate the readings file once it grows past ROTATE_BYTES. Only /tmp is touched. */
static void rotate_if_needed(void)
{
    struct stat st;

    if (stat(DATA_PATH, &st) == 0 && st.st_size > ROTATE_BYTES)
        rename(DATA_PATH, BAK_PATH);
}

/* CPU work: parse the last CSV line and compute running statistics. */
static void cpu_stats(const char *csv_line, double *mean_out, double *var_out)
{
    static double values[64];
    static int count = 0;
    double mean = 0.0, m2 = 0.0;
    int i;
    char *p;
    double t;

    t = strtod(csv_line, &p);
    (void)t;
    if (p && *p == ',')
        t = strtod(p + 1, NULL);

    values[count % 64] = t;
    count++;

    int n = count < 64 ? count : 64;
    for (i = 0; i < n; i++) {
        double delta = values[i] - mean;
        mean += delta / (i + 1);
        m2 += delta * (values[i] - mean);
    }

    *mean_out = mean;
    *var_out = (n > 1) ? m2 / (n - 1) : 0.0;
}

static unsigned long load_state(void)
{
    unsigned long iter = 0;
    FILE *fp = fopen(STATE_PATH, "r");
    if (fp) {
        if (fscanf(fp, "%lu", &iter) != 1)
            iter = 0;
        fclose(fp);
    }
    return iter;
}

static void save_state(unsigned long iter)
{
    FILE *fp = fopen(STATE_PATH, "w");
    if (fp) {
        fprintf(fp, "%lu\n", iter);
        fclose(fp);
    }
}

int main(void)
{
    time_t start = time(NULL);
    unsigned long iter = load_state();
    char line[160];
    char msg[192];
    double temp, hum, mean, var;
    uint16_t sum;
    unsigned long lines;

    rng_state ^= (uint32_t)iter;

    while (difftime(time(NULL), start) < RUN_SECONDS) {
        time_t now = time(NULL);
        int fd;
        int st;

        /* Sensor read and local logging */
        read_sensors(&temp, &hum);
        snprintf(line, sizeof line, "%ld,%.2f,%.2f\n", (long)now, temp, hum);
        append_line(DATA_PATH, line);

        snprintf(msg, sizeof msg, "iter=%lu ts=%ld t=%.2f h=%.2f\n",
                 iter, (long)now, temp, hum);
        append_line(LOG_PATH, msg);

        /* Internal telemetry: UDP, TCP attempt, HTTP */
        send_udp_telemetry("172.50.0.1", 9000, line);

        fd = connect_timeout("172.50.0.2", "8080");
        if (fd >= 0)
            close(fd);

        http_get("192.168.1.1", "/status");

        /* External hosts: DNS resolve (inside connect) then HTTP GET */
        st = http_get("www.google.com", "/");
        append_line(LOG_PATH, st > 0 ? "ext www.google.com ok\n" : "ext www.google.com fail\n");

        st = http_get("www.bing.com", "/");
        append_line(LOG_PATH, st > 0 ? "ext www.bing.com ok\n" : "ext www.bing.com fail\n");

        st = http_get("example.com", "/");
        append_line(LOG_PATH, st > 0 ? "ext example.com ok\n" : "ext example.com fail\n");

        /* CPU work */
        cpu_stats(line, &mean, &var);

        /* Read back, checksum, rotate and occasionally clean up */
        read_back(DATA_PATH, &sum, &lines);
        snprintf(msg, sizeof msg, "check sum=%04x lines=%lu mean=%.3f var=%.3f\n",
                 (unsigned)sum, lines, mean, var);
        append_line(LOG_PATH, msg);

        rotate_if_needed();
        if (iter % 10 == 9)
            remove(BAK_PATH);

        save_state(iter);

        sleep(LOOP_SLEEP_SEC);
        iter++;
    }

    return 0;
}
