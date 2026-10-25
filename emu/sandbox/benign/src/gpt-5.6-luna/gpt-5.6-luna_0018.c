/*
 * Benign embedded-IoT style heartbeat and telemetry task.
 * C99, POSIX sockets, suitable for OpenWrt/musl.
 */

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS 120
#define ITERATION_SECONDS 5
#define DNS_TIMEOUT_SECONDS 2
#define IO_TIMEOUT_SECONDS 2
#define HTTP_PORT 80
#define HEARTBEAT_PORT 4567

static int set_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static int wait_fd(int fd, int writing, int seconds, int useconds)
{
    fd_set set;
    struct timeval tv;
    int rc;

    FD_ZERO(&set);
    FD_SET(fd, &set);
    tv.tv_sec = seconds;
    tv.tv_usec = useconds;

    if (writing)
        rc = select(fd + 1, NULL, &set, NULL, &tv);
    else
        rc = select(fd + 1, &set, NULL, NULL, &tv);

    return rc > 0 ? 0 : -1;
}

static uint32_t checksum_bytes(const unsigned char *data, size_t length)
{
    uint32_t value = 2166136261U;
    size_t i;

    for (i = 0; i < length; ++i) {
        value ^= data[i];
        value *= 16777619U;
        value = (value << 5) | (value >> 27);
    }

    return value;
}

static int read_dns_server(struct in_addr *server)
{
    FILE *fp;
    char line[256];

    fp = fopen("/etc/resolv.conf", "r");
    if (fp != NULL) {
        while (fgets(line, sizeof(line), fp) != NULL) {
            char address[64];

            if (sscanf(line, " nameserver %63s", address) == 1 ||
                sscanf(line, "nameserver %63s", address) == 1) {
                if (inet_aton(address, server) != 0) {
                    fclose(fp);
                    return 0;
                }
            }
        }
        fclose(fp);
    }

    if (inet_aton("192.168.1.1", server) == 0)
        return -1;

    return 0;
}

static int append_dns_name(unsigned char *packet, size_t packet_size,
                           size_t *offset, const char *name)
{
    const char *start = name;

    while (*start != '\0') {
        const char *dot = strchr(start, '.');
        size_t label_len = dot ? (size_t)(dot - start) : strlen(start);

        if (label_len == 0 || label_len > 63 ||
            *offset + label_len + 1 >= packet_size)
            return -1;

        packet[(*offset)++] = (unsigned char)label_len;
        memcpy(packet + *offset, start, label_len);
        *offset += label_len;

        if (dot == NULL)
            break;
        start = dot + 1;
    }

    if (*offset >= packet_size)
        return -1;

    packet[(*offset)++] = 0;
    return 0;
}

static int skip_dns_name(const unsigned char *packet, size_t length,
                         size_t *offset)
{
    size_t pos = *offset;
    size_t guard = 0;

    while (pos < length && guard++ < length) {
        unsigned char c = packet[pos];

        if (c == 0) {
            pos++;
            *offset = pos;
            return 0;
        }

        if ((c & 0xc0) == 0xc0) {
            if (pos + 1 >= length)
                return -1;
            *offset = pos + 2;
            return 0;
        }

        if (c > 63 || pos + 1 + c > length)
            return -1;

        pos += (size_t)c + 1;
    }

    return -1;
}

static int dns_lookup_ipv4(const char *hostname, struct in_addr *result)
{
    unsigned char query[512];
    unsigned char response[1024];
    struct sockaddr_in dns_addr;
    struct in_addr dns_server;
    size_t offset;
    size_t i;
    int sock;
    int received;
    uint16_t answer_count;
    uint16_t question_count;
    uint16_t transaction_id;
    struct timeval tv;

    if (read_dns_server(&dns_server) < 0)
        return -1;

    memset(query, 0, sizeof(query));
    transaction_id = (uint16_t)((unsigned int)time(NULL) ^
                                (unsigned int)getpid() ^
                                0xa29657dbU);

    query[0] = (unsigned char)(transaction_id >> 8);
    query[1] = (unsigned char)(transaction_id & 0xff);
    query[2] = 0x01;
    query[5] = 0x01;

    offset = 12;
    if (append_dns_name(query, sizeof(query), &offset, hostname) < 0)
        return -1;

    if (offset + 4 > sizeof(query))
        return -1;

    query[offset++] = 0;
    query[offset++] = 1;
    query[offset++] = 0;
    query[offset++] = 1;

    memset(&dns_addr, 0, sizeof(dns_addr));
    dns_addr.sin_family = AF_INET;
    dns_addr.sin_port = htons(53);
    dns_addr.sin_addr = dns_server;

    sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0)
        return -1;

    if (set_nonblocking(sock) < 0) {
        close(sock);
        return -1;
    }

    if (sendto(sock, query, offset, 0,
               (struct sockaddr *)&dns_addr, sizeof(dns_addr)) < 0 &&
        errno != EAGAIN && errno != EWOULDBLOCK) {
        close(sock);
        return -1;
    }

    tv.tv_sec = DNS_TIMEOUT_SECONDS;
    tv.tv_usec = 0;

    {
        fd_set read_set;
        FD_ZERO(&read_set);
        FD_SET(sock, &read_set);

        if (select(sock + 1, &read_set, NULL, NULL, &tv) <= 0) {
            close(sock);
            return -1;
        }
    }

    received = (int)recv(sock, response, sizeof(response), 0);
    close(sock);

    if (received < 12)
        return -1;

    if ((uint16_t)(((uint16_t)response[0] << 8) | response[1]) !=
        transaction_id)
        return -1;

    if ((response[2] & 0x80) == 0 || (response[3] & 0x0f) != 0)
        return -1;

    question_count = (uint16_t)(((uint16_t)response[4] << 8) | response[5]);
    answer_count = (uint16_t)(((uint16_t)response[6] << 8) | response[7]);

    if (question_count == 0)
        return -1;

    offset = 12;

    for (i = 0; i < question_count; ++i) {
        if (skip_dns_name(response, (size_t)received, &offset) < 0 ||
            offset + 4 > (size_t)received)
            return -1;
        offset += 4;
    }

    for (i = 0; i < answer_count; ++i) {
        uint16_t type;
        uint16_t class_code;
        uint16_t data_length;

        if (skip_dns_name(response, (size_t)received, &offset) < 0 ||
            offset + 10 > (size_t)received)
            return -1;

        type = (uint16_t)(((uint16_t)response[offset] << 8) |
                           response[offset + 1]);
        class_code = (uint16_t)(((uint16_t)response[offset + 2] << 8) |
                                response[offset + 3]);
        data_length = (uint16_t)(((uint16_t)response[offset + 8] << 8) |
                                  response[offset + 9]);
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

static int send_heartbeat(const char *address, unsigned long sequence)
{
    int sock;
    int got_reply = 0;
    struct sockaddr_in target;
    struct timeval tv;
    fd_set read_set;
    char message[128];
    char reply[64];

    memset(&target, 0, sizeof(target));
    target.sin_family = AF_INET;
    target.sin_port = htons(HEARTBEAT_PORT);

    if (inet_aton(address, &target.sin_addr) == 0)
        return 0;

    sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0)
        return 0;

    if (set_nonblocking(sock) < 0) {
        close(sock);
        return 0;
    }

    snprintf(message, sizeof(message),
             "heartbeat seq=%lu checksum=%08lx\n",
             sequence,
             (unsigned long)checksum_bytes(
                 (const unsigned char *)address, strlen(address)));

    if (sendto(sock, message, strlen(message), 0,
               (struct sockaddr *)&target, sizeof(target)) >= 0) {
        FD_ZERO(&read_set);
        FD_SET(sock, &read_set);
        tv.tv_sec = 0;
        tv.tv_usec = 250000;

        if (select(sock + 1, &read_set, NULL, NULL, &tv) > 0) {
            if (recv(sock, reply, sizeof(reply), 0) > 0)
                got_reply = 1;
        }
    }

    close(sock);
    return got_reply;
}

static void tcp_probe(const char *address)
{
    int sock;
    int flags;
    int error_code;
    socklen_t error_length;
    struct sockaddr_in target;

    memset(&target, 0, sizeof(target));
    target.sin_family = AF_INET;
    target.sin_port = htons(80);

    if (inet_aton(address, &target.sin_addr) == 0)
        return;

    sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0)
        return;

    if (set_nonblocking(sock) < 0) {
        close(sock);
        return;
    }

    flags = connect(sock, (struct sockaddr *)&target, sizeof(target));
    if (flags < 0 && errno != EINPROGRESS && errno != EWOULDBLOCK) {
        close(sock);
        return;
    }

    if (flags < 0) {
        if (wait_fd(sock, 1, IO_TIMEOUT_SECONDS, 0) < 0) {
            close(sock);
            return;
        }

        error_length = sizeof(error_code);
        if (getsockopt(sock, SOL_SOCKET, SO_ERROR,
                       &error_code, &error_length) < 0 ||
            error_code != 0) {
            close(sock);
            return;
        }
    }

    close(sock);
}

static void http_get_ipv4(struct in_addr address, const char *hostname)
{
    int sock;
    int connect_result;
    int error_code;
    socklen_t error_length;
    size_t sent;
    char request[256];
    char response[256];
    struct sockaddr_in target;

    memset(&target, 0, sizeof(target));
    target.sin_family = AF_INET;
    target.sin_port = htons(HTTP_PORT);
    target.sin_addr = address;

    sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0)
        return;

    if (set_nonblocking(sock) < 0) {
        close(sock);
        return;
    }

    connect_result = connect(sock, (struct sockaddr *)&target, sizeof(target));
    if (connect_result < 0 &&
        errno != EINPROGRESS && errno != EWOULDBLOCK) {
        close(sock);
        return;
    }

    if (connect_result < 0) {
        if (wait_fd(sock, 1, IO_TIMEOUT_SECONDS, 0) < 0) {
            close(sock);
            return;
        }

        error_length = sizeof(error_code);
        if (getsockopt(sock, SOL_SOCKET, SO_ERROR,
                       &error_code, &error_length) < 0 ||
            error_code != 0) {
            close(sock);
            return;
        }
    }

    snprintf(request, sizeof(request),
             "GET / HTTP/1.0\r\n"
             "Host: %s\r\n"
             "Connection: close\r\n\r\n", hostname);

    sent = 0;
    while (sent < strlen(request)) {
        ssize_t result;

        if (wait_fd(sock, 1, 1, 0) < 0)
            break;

        result = send(sock, request + sent, strlen(request) - sent, 0);
        if (result <= 0)
            break;
        sent += (size_t)result;
    }

    if (wait_fd(sock, 0, 1, 0) == 0)
        (void)recv(sock, response, sizeof(response), 0);

    close(sock);
}

static void update_files(unsigned long sequence, unsigned long missed)
{
    FILE *log_file;
    FILE *state_file;
    FILE *read_file;
    char line[256];
    unsigned char buffer[512];
    size_t total = 0;
    uint32_t digest = 2166136261U;

    log_file = fopen("/tmp/iot_telemetry.log", "a");
    if (log_file != NULL) {
        fprintf(log_file,
                "seq=%lu missed=%lu time=%lu\n",
                sequence, missed, (unsigned long)time(NULL));
        fclose(log_file);
    }

    state_file = fopen("/tmp/iot_state.dat", "w");
    if (state_file != NULL) {
        fprintf(state_file, "sequence=%lu\nmissed=%lu\n",
                sequence, missed);
        fclose(state_file);
    }

    read_file = fopen("/tmp/iot_telemetry.log", "r");
    if (read_file != NULL) {
        while (fgets(line, sizeof(line), read_file) != NULL) {
            size_t length = strlen(line);
            size_t i;

            for (i = 0; i < length; ++i) {
                digest ^= (unsigned char)line[i];
                digest *= 16777619U;
            }

            total += length;
            if (total > sizeof(buffer))
                total = sizeof(buffer);
        }
        fclose(read_file);
    }

    {
        FILE *reading_file = fopen("/tmp/iot_readings.dat", "ab");
        if (reading_file != NULL) {
            unsigned long sample = (unsigned long)(digest ^ sequence);
            fwrite(&sample, sizeof(sample), 1, reading_file);
            fclose(reading_file);
        }
    }

    read_file = fopen("/tmp/iot_readings.dat", "rb");
    if (read_file != NULL) {
        (void)fread(buffer, 1, sizeof(buffer), read_file);
        fclose(read_file);
    }

    if (sequence == 12) {
        (void)rename("/tmp/iot_telemetry.log", "/tmp/iot_telemetry.log.1");
        (void)remove("/tmp/iot_readings.dat");
    }

    if (sequence == 18)
        (void)remove("/tmp/iot_telemetry.log.1");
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

    unsigned long sequence;
    unsigned long missed = 0;
    time_t start_time;

    start_time = time(NULL);

    for (sequence = 0;
         sequence < (unsigned long)(RUN_SECONDS / ITERATION_SECONDS);
         ++sequence) {
        size_t i;
        int replied = 0;

        for (i = 0;
             i < sizeof(internal_addresses) / sizeof(internal_addresses[0]);
             ++i) {
            if (send_heartbeat(internal_addresses[i], sequence))
                replied++;
        }

        tcp_probe(internal_addresses[sequence %
                                     (sizeof(internal_addresses) /
                                      sizeof(internal_addresses[0]))]);

        if (replied == 0)
            missed++;
        else if (missed > 0)
            missed--;

        if ((sequence % 8) == 0) {
            size_t host_index = (sequence / 8) %
                                (sizeof(external_hosts) /
                                 sizeof(external_hosts[0]));
            struct in_addr resolved;

            if (dns_lookup_ipv4(external_hosts[host_index], &resolved) == 0)
                http_get_ipv4(resolved, external_hosts[host_index]);
        }

        update_files(sequence, missed);

        if (time(NULL) - start_time >= RUN_SECONDS)
            break;

        sleep(ITERATION_SECONDS);
    }

    return 0;
}
