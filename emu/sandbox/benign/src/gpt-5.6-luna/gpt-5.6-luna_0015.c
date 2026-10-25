#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <ctype.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define RUN_SECONDS 120
#define DNS_TIMEOUT_MS 1200
#define CONNECT_TIMEOUT_MS 1200
#define IO_TIMEOUT_MS 1200

static uint32_t checksum32(const unsigned char *p, size_t n)
{
    uint32_t h = 2166136261u;
    size_t i;

    for (i = 0; i < n; ++i) {
        h ^= p[i];
        h *= 16777619u;
        h ^= h >> 13;
    }
    return h;
}

static long long now_ms(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

static int wait_fd(int fd, int write_ready, int timeout_ms)
{
    fd_set set;
    struct timeval tv;
    int r;

    FD_ZERO(&set);
    FD_SET(fd, &set);
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;

    do {
        r = select(fd + 1, write_ready ? NULL : &set,
                   write_ready ? &set : NULL, NULL, &tv);
    } while (r < 0 && errno == EINTR);

    return r > 0 && FD_ISSET(fd, &set);
}

static int make_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static int get_dns_server(struct in_addr *addr)
{
    FILE *fp;
    char line[256];
    char word[64];
    char ip[64];

    fp = fopen("/etc/resolv.conf", "r");
    if (fp != NULL) {
        while (fgets(line, sizeof(line), fp) != NULL) {
            if (sscanf(line, " %63s %63s", word, ip) == 2 &&
                strcmp(word, "nameserver") == 0 &&
                inet_pton(AF_INET, ip, addr) == 1) {
                fclose(fp);
                return 0;
            }
        }
        fclose(fp);
    }

    if (inet_pton(AF_INET, "8.8.8.8", addr) == 1)
        return 0;
    return -1;
}

static int encode_dns_name(unsigned char *packet, size_t cap,
                           size_t *pos, const char *name)
{
    const char *p = name;

    while (*p != '\0') {
        const char *dot = strchr(p, '.');
        size_t len = dot ? (size_t)(dot - p) : strlen(p);

        if (len == 0 || len > 63 || *pos + len + 1 >= cap)
            return -1;

        packet[(*pos)++] = (unsigned char)len;
        memcpy(packet + *pos, p, len);
        *pos += len;

        if (!dot)
            break;
        p = dot + 1;
    }

    if (*pos >= cap)
        return -1;
    packet[(*pos)++] = 0;
    return 0;
}

static int skip_dns_name(const unsigned char *packet, size_t len, size_t *pos)
{
    size_t n = 0;

    while (*pos < len && n++ < 128) {
        unsigned char c = packet[(*pos)++];

        if (c == 0)
            return 0;

        if ((c & 0xc0) == 0xc0) {
            if (*pos >= len)
                return -1;
            ++(*pos);
            return 0;
        }

        if (c > 63 || *pos + c > len)
            return -1;
        *pos += c;
    }

    return -1;
}

static int dns_lookup_ipv4(const char *hostname, struct in_addr *result)
{
    unsigned char packet[512];
    unsigned char answer[512];
    struct sockaddr_in server;
    struct sockaddr_in from;
    socklen_t from_len;
    struct in_addr dns_server;
    int fd;
    int flags;
    int n;
    int answers;
    int questions;
    int i;
    size_t pos;
    uint16_t id;
    long long seed;

    if (get_dns_server(&dns_server) != 0)
        return -1;

    memset(packet, 0, sizeof(packet));
    seed = now_ms();
    id = (uint16_t)((unsigned long long)seed ^ 0xa8b9U ^
                    (unsigned long long)getpid());

    packet[0] = (unsigned char)(id >> 8);
    packet[1] = (unsigned char)id;
    packet[2] = 0x01;
    packet[5] = 0x01;

    pos = 12;
    if (encode_dns_name(packet, sizeof(packet), &pos, hostname) != 0)
        return -1;

    if (pos + 4 > sizeof(packet))
        return -1;
    packet[pos++] = 0;
    packet[pos++] = 1;
    packet[pos++] = 0;
    packet[pos++] = 1;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        return -1;
    }

    memset(&server, 0, sizeof(server));
    server.sin_family = AF_INET;
    server.sin_port = htons(53);
    server.sin_addr = dns_server;

    if (sendto(fd, packet, pos, 0, (struct sockaddr *)&server,
               sizeof(server)) < 0) {
        close(fd);
        return -1;
    }

    if (!wait_fd(fd, 0, DNS_TIMEOUT_MS)) {
        close(fd);
        return -1;
    }

    from_len = sizeof(from);
    n = (int)recvfrom(fd, answer, sizeof(answer), 0,
                      (struct sockaddr *)&from, &from_len);
    close(fd);

    if (n < 12)
        return -1;

    if ((((unsigned int)answer[0] << 8) | answer[1]) != id)
        return -1;

    if ((answer[2] & 0x80) == 0 || (answer[3] & 0x0f) != 0)
        return -1;

    questions = ((int)answer[4] << 8) | answer[5];
    answers = ((int)answer[6] << 8) | answer[7];
    pos = 12;

    for (i = 0; i < questions; ++i) {
        if (skip_dns_name(answer, (size_t)n, &pos) != 0 || pos + 4 > (size_t)n)
            return -1;
        pos += 4;
    }

    for (i = 0; i < answers; ++i) {
        uint16_t type;
        uint16_t cls;
        uint16_t rdlen;

        if (skip_dns_name(answer, (size_t)n, &pos) != 0 || pos + 10 > (size_t)n)
            return -1;

        type = (uint16_t)(((unsigned int)answer[pos] << 8) | answer[pos + 1]);
        cls = (uint16_t)(((unsigned int)answer[pos + 2] << 8) | answer[pos + 3]);
        rdlen = (uint16_t)(((unsigned int)answer[pos + 8] << 8) | answer[pos + 9]);
        pos += 10;

        if (pos + rdlen > (size_t)n)
            return -1;

        if (type == 1 && cls == 1 && rdlen == 4) {
            memcpy(&result->s_addr, answer + pos, 4);
            return 0;
        }
        pos += rdlen;
    }

    return -1;
}

static int connect_ipv4(struct in_addr addr, unsigned short port)
{
    struct sockaddr_in sa;
    int fd;
    int err;
    socklen_t errlen;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    if (make_nonblocking(fd) != 0) {
        close(fd);
        return -1;
    }

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    sa.sin_addr = addr;

    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) == 0)
        return fd;

    if (errno != EINPROGRESS || !wait_fd(fd, 1, CONNECT_TIMEOUT_MS)) {
        close(fd);
        return -1;
    }

    err = 0;
    errlen = sizeof(err);
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &errlen) != 0 ||
        err != 0) {
        close(fd);
        return -1;
    }

    return fd;
}

static int http_request(struct in_addr addr, const char *host,
                        unsigned long *latency_ms)
{
    char request[384];
    char response[768];
    int fd;
    int n;
    int total = 0;
    long long start;
    ssize_t sent;

    start = now_ms();
    fd = connect_ipv4(addr, 80);
    if (fd < 0)
        return -1;

    n = snprintf(request, sizeof(request),
                 "GET / HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n",
                 host);
    if (n < 0 || n >= (int)sizeof(request)) {
        close(fd);
        return -1;
    }

    sent = send(fd, request, (size_t)n, MSG_NOSIGNAL);
    if (sent < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
        close(fd);
        return -1;
    }

    if (wait_fd(fd, 0, IO_TIMEOUT_MS)) {
        do {
            n = (int)recv(fd, response + total,
                          sizeof(response) - 1 - (size_t)total, 0);
            if (n > 0) {
                total += n;
                if (total >= (int)sizeof(response) - 1)
                    break;
            }
        } while (n > 0 && wait_fd(fd, 0, 250));
    }

    if (total > 0)
        response[total] = '\0';

    if (latency_ms != NULL)
        *latency_ms = (unsigned long)(now_ms() - start);

    close(fd);
    return total > 0 ? total : -1;
}

static void send_udp_telemetry(const char *ip, unsigned short port,
                               uint32_t sequence, uint32_t work)
{
    int fd;
    struct sockaddr_in sa;
    char message[128];
    int n;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) {
        close(fd);
        return;
    }

    n = snprintf(message, sizeof(message),
                 "telemetry seq=%u checksum=%08x\n",
                 (unsigned int)sequence, (unsigned int)work);
    if (n > 0)
        (void)sendto(fd, message, (size_t)n, MSG_NOSIGNAL,
                     (struct sockaddr *)&sa, sizeof(sa));
    close(fd);
}

static void read_log_file(void)
{
    FILE *fp;
    unsigned char buffer[512];
    size_t n;
    uint32_t value = 0;

    fp = fopen("/tmp/iot_latency.log", "rb");
    if (fp == NULL)
        return;

    while ((n = fread(buffer, 1, sizeof(buffer), fp)) > 0)
        value ^= checksum32(buffer, n);
    fclose(fp);

    fp = fopen("/tmp/iot_readback.state", "w");
    if (fp != NULL) {
        fprintf(fp, "%08x\n", (unsigned int)value);
        fclose(fp);
    }
}

static void write_state(unsigned long samples, unsigned long successes,
                        unsigned long total_latency, uint32_t work)
{
    FILE *fp = fopen("/tmp/iot_task.state", "w");

    if (fp == NULL)
        return;

    fprintf(fp, "samples=%lu\nsuccesses=%lu\nlatency_ms=%lu\nchecksum=%08x\n",
            samples, successes, total_latency, (unsigned int)work);
    fclose(fp);
}

int main(void)
{
    const char *external_hosts[] = {
        "www.google.com", "www.bing.com", "example.com"
    };
    const char *internal_udp[] = {
        "172.50.0.1", "172.50.0.2"
    };
    unsigned long samples = 0;
    unsigned long successes = 0;
    unsigned long total_latency = 0;
    uint32_t work = 0x88a8b908U;
    uint32_t sequence = 0;
    long long started;
    long long next_cycle;
    int cycle = 0;
    size_t i;

    started = now_ms();
    next_cycle = started;

    while (now_ms() - started < RUN_SECONDS * 1000LL) {
        long long cycle_start = now_ms();

        ++sequence;
        work ^= checksum32((const unsigned char *)&sequence,
                            sizeof(sequence));
        work = (work << 5) | (work >> 27);

        send_udp_telemetry(internal_udp[0], 9999, sequence, work);
        send_udp_telemetry(internal_udp[1], 9999, sequence, work);

        {
            struct in_addr internal_addr;
            unsigned long latency = 0;

            if (inet_pton(AF_INET, "192.168.1.1", &internal_addr) == 1) {
                int result = http_request(internal_addr, "192.168.1.1",
                                          &latency);
                ++samples;
                if (result >= 0) {
                    ++successes;
                    total_latency += latency;
                }
            }
        }

        for (i = 0; i < sizeof(external_hosts) / sizeof(external_hosts[0]); ++i) {
            struct in_addr addr;
            unsigned long latency = 0;
            int result;

            result = dns_lookup_ipv4(external_hosts[i], &addr);
            ++samples;
            if (result == 0) {
                result = http_request(addr, external_hosts[i], &latency);
                if (result >= 0) {
                    ++successes;
                    total_latency += latency;
                }
            }
        }

        {
            FILE *fp = fopen("/tmp/iot_latency.log", "a");
            if (fp != NULL) {
                fprintf(fp, "seq=%u samples=%lu successes=%lu avg_ms=%lu work=%08x\n",
                        (unsigned int)sequence, samples, successes,
                        successes ? total_latency / successes : 0UL,
                        (unsigned int)work);
                fclose(fp);
            }
        }

        if ((cycle % 4) == 0)
            read_log_file();

        if ((cycle % 8) == 7) {
            (void)rename("/tmp/iot_latency.log", "/tmp/iot_latency.log.1");
            (void)unlink("/tmp/iot_latency.log.2");
            (void)rename("/tmp/iot_latency.log.1", "/tmp/iot_latency.log.2");
        }

        write_state(samples, successes, total_latency, work);
        ++cycle;

        next_cycle += 4000;
        {
            long long remaining = next_cycle - now_ms();
            if (remaining > 0) {
                struct timespec ts;
                ts.tv_sec = remaining / 1000;
                ts.tv_nsec = (remaining % 1000) * 1000000L;
                nanosleep(&ts, NULL);
            }
        }

        if (now_ms() - cycle_start > RUN_SECONDS * 1000LL)
            break;
    }

    write_state(samples, successes, total_latency, work);
    read_log_file();
    return 0;
}
