#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS 120
#define UDP_PORT 5683
#define HTTP_PORT 80

static int wait_fd(int fd, int write_ready, int milliseconds)
{
    fd_set set;
    struct timeval tv;

    FD_ZERO(&set);
    FD_SET(fd, &set);
    tv.tv_sec = milliseconds / 1000;
    tv.tv_usec = (milliseconds % 1000) * 1000;

    return select(fd + 1, write_ready ? NULL : &set,
                  write_ready ? &set : NULL, NULL, &tv);
}

static uint32_t checksum_bytes(const unsigned char *data, size_t length)
{
    uint32_t value = 2166136261u;
    size_t i;

    for (i = 0; i < length; ++i) {
        value ^= data[i];
        value *= 16777619u;
    }
    return value;
}

static int send_udp_telemetry(const char *address, unsigned counter)
{
    int fd;
    struct sockaddr_in destination;
    char message[128];
    int length;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;

    memset(&destination, 0, sizeof(destination));
    destination.sin_family = AF_INET;
    destination.sin_port = htons(UDP_PORT);

    if (inet_pton(AF_INET, address, &destination.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    length = snprintf(message, sizeof(message),
                      "coap-like status counter=%u checksum=%08x\n",
                      counter,
                      checksum_bytes((const unsigned char *)message, 0));

    if (length > 0)
        (void)sendto(fd, message, (size_t)length, 0,
                     (struct sockaddr *)&destination, sizeof(destination));

    close(fd);
    return 0;
}

static int skip_dns_name(const unsigned char *packet, size_t length, size_t *offset)
{
    size_t p = *offset;
    size_t guard = 0;

    while (p < length && guard++ < length) {
        unsigned char c = packet[p];

        if (c == 0) {
            *offset = p + 1;
            return 0;
        }

        if ((c & 0xc0) == 0xc0) {
            if (p + 1 >= length)
                return -1;
            *offset = p + 2;
            return 0;
        }

        if (c > 63 || p + 1 + c > length)
            return -1;

        p += (size_t)c + 1;
    }

    return -1;
}

static int make_dns_name(const char *hostname, unsigned char *output, size_t capacity)
{
    const char *start = hostname;
    const char *dot;
    size_t used = 1;

    while (*start != '\0') {
        size_t label_length;

        dot = strchr(start, '.');
        if (dot != NULL)
            label_length = (size_t)(dot - start);
        else
            label_length = strlen(start);

        if (label_length == 0 || label_length > 63 ||
            used + label_length + 1 >= capacity)
            return -1;

        output[used++] = (unsigned char)label_length;
        memcpy(output + used, start, label_length);
        used += label_length;

        if (dot == NULL)
            break;

        start = dot + 1;
    }

    if (used >= capacity)
        return -1;

    output[0] = (unsigned char)(used - 1);
    output[used++] = 0;
    return (int)used;
}

static int dns_lookup_a(const char *hostname, struct in_addr *result)
{
    unsigned char query[512];
    unsigned char response[1024];
    unsigned char encoded_name[256];
    struct sockaddr_in server;
    unsigned short transaction_id;
    size_t query_length;
    size_t offset;
    unsigned short questions;
    unsigned short answers;
    int fd;
    int encoded_length;
    int received;
    int i;

    memset(query, 0, sizeof(query));
    transaction_id = (unsigned short)((unsigned)time(NULL) ^
                                      (unsigned)getpid() ^
                                      0x204dU);

    query[0] = (unsigned char)(transaction_id >> 8);
    query[1] = (unsigned char)(transaction_id & 0xff);
    query[2] = 0x01;
    query[5] = 0x01;

    encoded_length = make_dns_name(hostname, encoded_name, sizeof(encoded_name));
    if (encoded_length < 0)
        return -1;

    query_length = 12;
    memcpy(query + query_length, encoded_name, (size_t)encoded_length);
    query_length += (size_t)encoded_length;

    if (query_length + 4 > sizeof(query))
        return -1;

    query[query_length++] = 0;
    query[query_length++] = 1;
    query[query_length++] = 0;
    query[query_length++] = 1;

    memset(&server, 0, sizeof(server));
    server.sin_family = AF_INET;
    server.sin_port = htons(53);

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;

    if (inet_pton(AF_INET, "8.8.8.8", &server.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    (void)fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);

    if (sendto(fd, query, query_length, 0,
               (struct sockaddr *)&server, sizeof(server)) < 0) {
        close(fd);
        return -1;
    }

    if (wait_fd(fd, 0, 1500) <= 0) {
        close(fd);
        return -1;
    }

    received = (int)recvfrom(fd, response, sizeof(response), 0, NULL, NULL);
    close(fd);

    if (received < 12)
        return -1;

    if (((unsigned short)response[0] << 8 | response[1]) != transaction_id)
        return -1;

    if ((response[2] & 0x80) == 0 || (response[3] & 0x0f) != 0)
        return -1;

    questions = (unsigned short)response[4] << 8 | response[5];
    answers = (unsigned short)response[6] << 8 | response[7];
    if (questions == 0 || answers == 0)
        return -1;

    offset = 12;
    for (i = 0; i < questions; ++i) {
        if (skip_dns_name(response, (size_t)received, &offset) < 0 ||
            offset + 4 > (size_t)received)
            return -1;
        offset += 4;
    }

    for (i = 0; i < answers; ++i) {
        unsigned short type;
        unsigned short class_code;
        unsigned short data_length;

        if (skip_dns_name(response, (size_t)received, &offset) < 0 ||
            offset + 10 > (size_t)received)
            return -1;

        type = (unsigned short)response[offset] << 8 | response[offset + 1];
        class_code = (unsigned short)response[offset + 2] << 8 |
                     response[offset + 3];
        data_length = (unsigned short)response[offset + 8] << 8 |
                      response[offset + 9];
        offset += 10;

        if (offset + data_length > (size_t)received)
            return -1;

        if (type == 1 && class_code == 1 && data_length == 4) {
            memcpy(&result->s_addr, response + offset, 4);
            return 0;
        }

        offset += data_length;
    }

    return -1;
}

static int connect_tcp_with_timeout(const struct sockaddr_in *address)
{
    int fd;
    int flags;
    int error = 0;
    socklen_t error_length = sizeof(error);

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        return -1;
    }

    if (connect(fd, (const struct sockaddr *)address, sizeof(*address)) < 0 &&
        errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (wait_fd(fd, 1, 1800) <= 0) {
        close(fd);
        return -1;
    }

    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &error_length) < 0 ||
        error != 0) {
        close(fd);
        return -1;
    }

    return fd;
}

static void http_get_address(const struct in_addr *address, const char *host)
{
    struct sockaddr_in destination;
    char request[256];
    char buffer[512];
    int fd;
    int length;

    memset(&destination, 0, sizeof(destination));
    destination.sin_family = AF_INET;
    destination.sin_port = htons(HTTP_PORT);
    destination.sin_addr = *address;

    fd = connect_tcp_with_timeout(&destination);
    if (fd < 0)
        return;

    length = snprintf(request, sizeof(request),
                      "GET / HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n",
                      host);

    if (length > 0 && wait_fd(fd, 1, 1000) > 0)
        (void)send(fd, request, (size_t)length, MSG_NOSIGNAL);

    if (wait_fd(fd, 0, 1200) > 0)
        (void)recv(fd, buffer, sizeof(buffer), 0);

    close(fd);
}

static void contact_internal_tcp(const char *address)
{
    struct sockaddr_in destination;
    char message[] = "status probe\n";
    int fd;

    memset(&destination, 0, sizeof(destination));
    destination.sin_family = AF_INET;
    destination.sin_port = htons(HTTP_PORT);

    if (inet_pton(AF_INET, address, &destination.sin_addr) != 1)
        return;

    fd = connect_tcp_with_timeout(&destination);
    if (fd < 0)
        return;

    if (wait_fd(fd, 1, 500) > 0)
        (void)send(fd, message, sizeof(message) - 1, MSG_NOSIGNAL);

    close(fd);
}

static void update_files(unsigned iteration, uint32_t checksum)
{
    FILE *log_file;
    FILE *state_file;
    FILE *read_file;
    char line[256];
    unsigned long value;
    unsigned long count = 0;
    unsigned long total = 0;

    log_file = fopen("/tmp/iot_gateway.log", "a");
    if (log_file != NULL) {
        fprintf(log_file, "iteration=%u checksum=%08x\n",
                iteration, (unsigned)checksum);
        fclose(log_file);
    }

    read_file = fopen("/tmp/iot_gateway.log", "r");
    if (read_file != NULL) {
        while (fgets(line, sizeof(line), read_file) != NULL) {
            char *p = strstr(line, "checksum=");
            if (p != NULL) {
                value = strtoul(p + 9, NULL, 16);
                total += value & 0xffffUL;
                ++count;
            }
        }
        fclose(read_file);
    }

    state_file = fopen("/tmp/iot_gateway.state", "w");
    if (state_file != NULL) {
        fprintf(state_file, "iterations=%u\nsamples=%lu\nmean_low16=%lu\n",
                iteration, count, count ? total / count : 0UL);
        fclose(state_file);
    }

    if (iteration == 12) {
        (void)rename("/tmp/iot_gateway.log", "/tmp/iot_gateway.log.1");
    } else if (iteration == 20) {
        (void)unlink("/tmp/iot_gateway.log.1");
    }
}

static unsigned long elapsed_seconds(const struct timespec *start)
{
    struct timespec now;
    unsigned long seconds;

    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
        return 0;

    seconds = (unsigned long)(now.tv_sec - start->tv_sec);
    if (now.tv_nsec < start->tv_nsec && seconds > 0)
        --seconds;

    return seconds;
}

int main(void)
{
    static const char *internal_addresses[] = {
        "172.50.0.1",
        "172.50.0.2",
        "192.168.1.1"
    };
    static const char *external_hosts[] = {
        "www.google.com",
        "www.bing.com",
        "example.com"
    };
    struct timespec start;
    unsigned iteration = 0;
    size_t i;

    signal(SIGPIPE, SIG_IGN);

    if (clock_gettime(CLOCK_MONOTONIC, &start) != 0)
        return 0;

    while (elapsed_seconds(&start) < RUN_SECONDS) {
        unsigned char sample[64];
        uint32_t checksum;

        ++iteration;
        memset(sample, 0, sizeof(sample));
        memcpy(sample, &iteration, sizeof(iteration));
        memcpy(sample + 8, internal_addresses[iteration % 3],
               strlen(internal_addresses[iteration % 3]));
        checksum = checksum_bytes(sample, sizeof(sample));

        for (i = 0; i < 3; ++i)
            (void)send_udp_telemetry(internal_addresses[i], iteration);

        contact_internal_tcp("172.50.0.2");

        if ((iteration % 4) == 1) {
            for (i = 0; i < 3; ++i) {
                struct in_addr address;

                if (dns_lookup_a(external_hosts[i], &address) == 0)
                    http_get_address(&address, external_hosts[i]);
            }
        }

        update_files(iteration, checksum);

        if (elapsed_seconds(&start) < RUN_SECONDS)
            sleep(4);
    }

    return 0;
}
