#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS      120
#define LOOP_SLEEP_SEC   5
#define NET_TIMEOUT_SEC  2
#define BATCH_MAX        16
#define MSG_MAX          192
#define ROTATE_BYTES     4096
#define TELEMETRY_PORT   9999
#define HTTP_PORT        80

#define READINGS_PATH    "/tmp/iot_readings.dat"
#define READINGS_OLD     "/tmp/iot_readings.dat.1"
#define BATCH_PATH       "/tmp/iot_batch.log"
#define STATE_PATH       "/tmp/iot_state.txt"

static const char *const internal_hosts[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *const external_hosts[] = { "www.google.com", "www.bing.com", "example.com" };
#define N_INTERNAL (sizeof internal_hosts / sizeof internal_hosts[0])
#define N_EXTERNAL (sizeof external_hosts / sizeof external_hosts[0])

static const char *const device_id = "dev-c21f3b267a09";
static unsigned int prng_state;
static char batch[BATCH_MAX][MSG_MAX];
static int batch_count = 0;

/* Parse the hex variation seed into the low 32 bits (safe on 32-bit targets). */
static unsigned int seed_from_hex(const char *s)
{
    unsigned int v = 0;
    for (; *s; s++) {
        char c = *s;
        if (c >= '0' && c <= '9')
            v = v * 16u + (unsigned int)(c - '0');
        else if (c >= 'a' && c <= 'f')
            v = v * 16u + (unsigned int)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F')
            v = v * 16u + (unsigned int)(c - 'A' + 10);
    }
    return v;
}

static unsigned int next_rand(void)
{
    prng_state = prng_state * 1103515245u + 12345u;
    return (prng_state >> 16) & 0x7fffu;
}

static unsigned int fnv1a(const char *data, size_t len)
{
    unsigned int h = 2166136261u;
    size_t i;
    for (i = 0; i < len; i++) {
        h ^= (unsigned char)data[i];
        h *= 16777619u;
    }
    return h;
}

/* CPU-bound work: repeated checksum mixing over a message. */
static unsigned int cpu_work(const char *msg)
{
    unsigned int acc = 0;
    size_t len = strlen(msg);
    int round;
    for (round = 0; round < 2000; round++)
        acc = acc * 31u + fnv1a(msg, len) + (unsigned int)round;
    return acc;
}

static void set_socket_timeouts(int fd)
{
    struct timeval tv;
    tv.tv_sec = NET_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
}

/* Resolve a hostname or numeric IPv4 literal. Fails quietly. */
static int make_addr(const char *host, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, NULL, &hints, &res);
    if (rc != 0 || res == NULL)
        return -1;

    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

static void send_udp_telemetry(const struct sockaddr_in *dst, const char *payload)
{
    struct sockaddr_in sa = *dst;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    sa.sin_port = htons(TELEMETRY_PORT);
    sendto(fd, payload, strlen(payload), 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

static int tcp_connect_attempt(const struct sockaddr_in *dst, int port)
{
    struct sockaddr_in sa = *dst;
    int fd, rc;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_socket_timeouts(fd);
    sa.sin_port = htons(port);
    rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
    return rc;
}

/* Simple HTTP/1.1 GET. Returns the HTTP status code, or -1 on failure. */
static int http_get(const struct sockaddr_in *dst, const char *host_header)
{
    struct sockaddr_in sa = *dst;
    char req[256];
    char resp[256];
    int fd, status = -1;
    ssize_t n;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    set_socket_timeouts(fd);

    sa.sin_port = htons(HTTP_PORT);
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) != 0) {
        close(fd);
        return -1;
    }

    snprintf(req, sizeof req,
             "GET / HTTP/1.1\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
             "Connection: close\r\n\r\n",
             host_header);

    if (send(fd, req, strlen(req), 0) > 0) {
        n = recv(fd, resp, sizeof resp - 1, 0);
        if (n > 0) {
            resp[n] = '\0';
            if (sscanf(resp, "HTTP/%*s %d", &status) != 1)
                status = -1;
        }
    }

    close(fd);
    return status;
}

static void network_round(int iter, unsigned int crc)
{
    struct sockaddr_in addr;
    char payload[MSG_MAX];
    size_t i;

    for (i = 0; i < N_INTERNAL; i++) {
        if (make_addr(internal_hosts[i], &addr) != 0)
            continue;
        snprintf(payload, sizeof payload, "%s seq=%d crc=%08x", device_id, iter, crc);
        send_udp_telemetry(&addr, payload);
        tcp_connect_attempt(&addr, HTTP_PORT);
        http_get(&addr, internal_hosts[i]);
    }

    for (i = 0; i < N_EXTERNAL; i++) {
        if (make_addr(external_hosts[i], &addr) != 0)
            continue;
        http_get(&addr, external_hosts[i]);
    }
}

static void append_line(const char *path, const char *line)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    fprintf(f, "%s\n", line);
    fclose(f);
}

static long file_size(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0)
        return 0;
    return (long)st.st_size;
}

static void rotate_if_needed(void)
{
    if (file_size(READINGS_PATH) > ROTATE_BYTES)
        rename(READINGS_PATH, READINGS_OLD);
}

/* Read the readings file back and compute mean and variance of temperature. */
static void read_back_stats(double *mean, double *var, int *count)
{
    FILE *f = fopen(READINGS_PATH, "r");
    char line[MSG_MAX];
    double sum = 0.0, sumsq = 0.0, t = 0.0;
    int n = 0;
    const char *p;

    *mean = 0.0;
    *var = 0.0;
    *count = 0;
    if (!f)
        return;

    while (fgets(line, sizeof line, f)) {
        p = strstr(line, "temp=");
        if (p && sscanf(p, "temp=%lf", &t) == 1) {
            sum += t;
            sumsq += t * t;
            n++;
        }
    }
    fclose(f);

    if (n > 0) {
        *mean = sum / n;
        *var = sumsq / n - (*mean) * (*mean);
    }
    *count = n;
}

/* Write the batch to disk and return a checksum over its contents. */
static unsigned int flush_batch(void)
{
    unsigned int crc = 0;
    int i;
    FILE *f;

    if (batch_count == 0)
        return 0;

    f = fopen(BATCH_PATH, "a");
    for (i = 0; i < batch_count; i++) {
        crc ^= fnv1a(batch[i], strlen(batch[i]));
        if (f)
            fprintf(f, "%s\n", batch[i]);
    }
    if (f)
        fclose(f);

    batch_count = 0;
    return crc;
}

static void enqueue_message(const char *msg)
{
    if (batch_count == BATCH_MAX)
        flush_batch();
    snprintf(batch[batch_count], MSG_MAX, "%s", msg);
    batch_count++;
}

static void write_state(int iter, unsigned int crc, double mean, int count)
{
    FILE *f = fopen(STATE_PATH, "w");
    if (!f)
        return;
    fprintf(f, "device=%s\niteration=%d\nbatch_crc=%08x\nreadings=%d\nmean_temp=%.3f\n",
            device_id, iter, crc, count, mean);
    fclose(f);
}

int main(void)
{
    time_t start = time(NULL);
    int iter = 0;
    int reading_seq = 0;

    prng_state = seed_from_hex("c21f3b267a09");

    while ((long)difftime(time(NULL), start) < RUN_SECONDS) {
        char line[MSG_MAX];
        double temp = 20.0 + (next_rand() % 1000) / 100.0;
        double hum = 30.0 + (next_rand() % 4000) / 100.0;
        double mean = 0.0, var = 0.0;
        unsigned int crc, batch_crc = 0;
        int count = 0;
        long elapsed;
        unsigned int wait;

        /* Produce a reading, store it, and queue it for batched sending. */
        snprintf(line, sizeof line, "dev=%s seq=%d ts=%ld temp=%.2f hum=%.2f",
                 device_id, reading_seq++, (long)time(NULL), temp, hum);
        append_line(READINGS_PATH, line);
        enqueue_message(line);
        crc = cpu_work(line);

        /* Send the batch every third iteration. */
        if (iter % 3 == 2)
            batch_crc = flush_batch();

        network_round(iter, crc ^ batch_crc);

        rotate_if_needed();
        read_back_stats(&mean, &var, &count);
        (void)var;

        /* Delete the rotated file periodically. Only /tmp paths are touched. */
        if (iter % 8 == 7)
            remove(READINGS_OLD);

        write_state(iter, crc, mean, count);
        iter++;

        elapsed = (long)difftime(time(NULL), start);
        if (elapsed >= RUN_SECONDS)
            break;
        wait = (unsigned int)(RUN_SECONDS - elapsed);
        sleep(wait < LOOP_SLEEP_SEC ? wait : LOOP_SLEEP_SEC);
    }

    flush_batch();
    return 0;
}
