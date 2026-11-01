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
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS 120
#define DNS_PORT 53
#define HTTP_PORT 80

static uint32_t crc32_data(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xffffffffU;
    size_t i;
    int bit;

    for (i = 0; i < len; ++i) {
        crc ^= data[i];
        for (bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320U & (-(int)(crc & 1U)));
    }
    return crc ^ 0xffffffffU;
}

static int set_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static int wait_fd(int fd, int write_ready, int seconds)
{
    fd_set set;
    struct timeval tv;

    FD_ZERO(&set);
    FD_SET(fd, &set);
    tv.tv_sec = seconds;
    tv.tv_usec = 0;

    return select(fd + 1,
                  write_ready ? NULL : &set,
                  write_ready ? &set : NULL,
                  NULL, &tv);
}

static int connect_with_timeout(struct sockaddr_in *address, int seconds)
{
    int fd;
    int result;
    int error;
    socklen_t error_len = sizeof(error);

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    if (set_nonblocking(fd) < 0) {
        close(fd);
        return -1;
    }

    result = connect(fd, (struct sockaddr *)address, sizeof(*address));
    if (result < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (result < 0) {
        result = wait_fd(fd, 1, seconds);
        if (result <= 0) {
            close(fd);
            return -1;
        }

        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &error_len) < 0 ||
            error != 0) {
            close(fd);
            return -1;
        }
    }

    return fd;
}

static int send_all_timeout(int fd, const char *data, size_t length)
{
    size_t sent = 0;

    while (sent < length) {
        ssize_t n;
        int ready = wait_fd(fd, 1, 1);

        if (ready <= 0)
            return -1;

        n = send(fd, data + sent, length - sent, 0);
        if (n > 0) {
            sent += (size_t)n;
        } else if (n < 0 && (errno == EINTR || errno == EAGAIN ||
                             errno == EWOULDBLOCK)) {
            continue;
        } else {
            return -1;
        }
    }

    return 0;
}

static int dns_skip_name(const unsigned char *packet, size_t length, size_t *pos)
{
    size_t p = *pos;

    while (p < length) {
        unsigned int label = packet[p];

        if (label == 0) {
            *pos = p + 1;
            return 0;
        }

        if ((label & 0xc0U) == 0xc0U) {
            if (p + 1 >= length)
                return -1;
            *pos = p + 2;
            return 0;
        }

        if ((label & 0xc0U) != 0 || label > 63 ||
            p + 1 + label > length)
            return -1;

        p += 1 + label;
    }

    return -1;
}

static int get_nameserver(struct sockaddr_in *server)
{
    FILE *file;
    char line[256];
    char address[64];

    memset(server, 0, sizeof(*server));
    server->sin_family = AF_INET;
    server->sin_port = htons(DNS_PORT);

    file = fopen("/etc/resolv.conf", "r");
    if (file != NULL) {
        while (fgets(line, sizeof(line), file) != NULL) {
            if (sscanf(line, " nameserver %63s", address) == 1 ||
                sscanf(line, "nameserver %63s", address) == 1) {
                if (inet_pton(AF_INET, address, &server->sin_addr) == 1) {
                    fclose(file);
                    return 0;
                }
            }
        }
        fclose(file);
    }

    if (inet_pton(AF_INET, "192.168.1.1", &server->sin_addr) != 1)
        return -1;

    return 0;
}

static int resolve_ipv4(const char *hostname, struct sockaddr_in *result)
{
    unsigned char query[512];
    unsigned char response[1024];
    struct sockaddr_in dns_server;
    unsigned int transaction_id;
    size_t position;
    size_t name_start;
    size_t host_len;
    size_t i;
    int fd;
    ssize_t response_length;
    uint16_t questions;
    uint16_t answers;
    struct timeval timeout;
    fd_set read_set;

    if (get_nameserver(&dns_server) < 0)
        return -1;

    host_len = strlen(hostname);
    if (host_len == 0 || host_len > 240)
        return -1;

    memset(query, 0, sizeof(query));
    transaction_id = (unsigned int)(time(NULL) ^ (unsigned int)getpid() ^
                                    (unsigned int)(uintptr_t)hostname);

    query[0] = (unsigned char)(transaction_id >> 8);
    query[1] = (unsigned char)transaction_id;
    query[2] = 0x01;
    query[5] = 0x01;

    position = 12;
    name_start = 0;

    for (i = 0; i <= host_len; ++i) {
        if (hostname[i] == '.' || hostname[i] == '\0') {
            size_t label_length = i - name_start;
            if (label_length == 0 || label_length > 63 ||
                position + label_length + 1 >= sizeof(query))
                return -1;
            query[position++] = (unsigned char)label_length;
            memcpy(query + position, hostname + name_start, label_length);
            position += label_length;
            name_start = i + 1;
        }
    }

    query[position++] = 0;
    query[position++] = 0;
    query[position++] = 1;
    query[position++] = 0;
    query[position++] = 1;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;

    if (set_nonblocking(fd) < 0) {
        close(fd);
        return -1;
    }

    if (sendto(fd, query, position, 0,
               (struct sockaddr *)&dns_server, sizeof(dns_server)) < 0) {
        close(fd);
        return -1;
    }

    FD_ZERO(&read_set);
    FD_SET(fd, &read_set);
    timeout.tv_sec = 2;
    timeout.tv_usec = 0;

    if (select(fd + 1, &read_set, NULL, NULL, &timeout) <= 0) {
        close(fd);
        return -1;
    }

    response_length = recvfrom(fd, response, sizeof(response), 0, NULL, NULL);
    close(fd);

    if (response_length < 12)
        return -1;

    if (((unsigned int)response[0] << 8 | response[1]) !=
        (transaction_id & 0xffffU))
        return -1;

    if ((response[2] & 0x80U) == 0)
        return -1;

    questions = (uint16_t)((response[4] << 8) | response[5]);
    answers = (uint16_t)((response[6] << 8) | response[7]);
    position = 12;

    for (i = 0; i < questions; ++i) {
        if (dns_skip_name(response, (size_t)response_length, &position) < 0 ||
            position + 4 > (size_t)response_length)
            return -1;
        position += 4;
    }

    for (i = 0; i < answers; ++i) {
        uint16_t type;
        uint16_t class_code;
        uint16_t data_length;

        if (dns_skip_name(response, (size_t)response_length, &position) < 0 ||
            position + 10 > (size_t)response_length)
            return -1;

        type = (uint16_t)((response[position] << 8) | response[position + 1]);
        class_code = (uint16_t)((response[position + 2] << 8) |
                                response[position + 3]);
        data_length = (uint16_t)((response[position + 8] << 8) |
                                 response[position + 9]);
        position += 10;

        if (position + data_length > (size_t)response_length)
            return -1;

        if (type == 1 && class_code == 1 && data_length == 4) {
            memset(result, 0, sizeof(*result));
            result->sin_family = AF_INET;
            result->sin_port = htons(HTTP_PORT);
            memcpy(&result->sin_addr, response + position, 4);
            return 0;
        }

        position += data_length;
    }

    return -1;
}

static void contact_http_host(const char *hostname)
{
    struct sockaddr_in address;
    char request[256];
    char response[512];
    int fd;
    int ready;
    ssize_t count;

    if (resolve_ipv4(hostname, &address) < 0)
        return;

    fd = connect_with_timeout(&address, 2);
    if (fd < 0)
        return;

    snprintf(request, sizeof(request),
             "GET / HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n",
             hostname);

    if (send_all_timeout(fd, request, strlen(request)) == 0) {
        ready = wait_fd(fd, 0, 1);
        if (ready > 0)
            count = recv(fd, response, sizeof(response), 0);
        else
            count = -1;
        (void)count;
    }

    close(fd);
}

static void send_internal_telemetry(const char *payload, size_t length)
{
    const char *addresses[] = {
        "172.50.0.1",
        "172.50.0.2",
        "192.168.1.1"
    };
    size_t i;
    int fd;
    struct sockaddr_in destination;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    if (set_nonblocking(fd) < 0) {
        close(fd);
        return;
    }

    for (i = 0; i < sizeof(addresses) / sizeof(addresses[0]); ++i) {
        memset(&destination, 0, sizeof(destination));
        destination.sin_family = AF_INET;
        destination.sin_port = htons(9000);
        if (inet_pton(AF_INET, addresses[i], &destination.sin_addr) == 1)
            (void)sendto(fd, payload, length, 0,
                          (struct sockaddr *)&destination,
                          sizeof(destination));
    }

    close(fd);
}

static void attempt_internal_tcp(void)
{
    struct sockaddr_in address;
    int fd;

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(80);

    if (inet_pton(AF_INET, "172.50.0.2", &address.sin_addr) != 1)
        return;

    fd = connect_with_timeout(&address, 1);
    if (fd >= 0)
        close(fd);
}

static void update_files(int iteration, const char *line)
{
    int fd;
    char buffer[512];
    ssize_t count;
    int digit_count = 0;
    int byte_sum = 0;
    size_t i;
    char state[128];

    fd = open("/tmp/iot_readings.log",
              O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (fd >= 0) {
        (void)write(fd, line, strlen(line));
        close(fd);
    }

    fd = open("/tmp/iot_readings.log", O_RDONLY);
    if (fd >= 0) {
        count = read(fd, buffer, sizeof(buffer) - 1);
        if (count > 0) {
            buffer[count] = '\0';
            for (i = 0; i < (size_t)count; ++i) {
                if (buffer[i] >= '0' && buffer[i] <= '9')
                    ++digit_count;
                byte_sum += (unsigned char)buffer[i];
            }
        }
        close(fd);
    }

    snprintf(state, sizeof(state),
             "iteration=%d digits=%d byte_sum=%d\n",
             iteration, digit_count, byte_sum);

    fd = open("/tmp/iot_state.tmp",
              O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd >= 0) {
        (void)write(fd, state, strlen(state));
        close(fd);
    }

    if (iteration > 0 && iteration % 8 == 0) {
        (void)unlink("/tmp/iot_readings.old");
        (void)rename("/tmp/iot_readings.log",
                     "/tmp/iot_readings.old");
    }
}

int main(void)
{
    struct timespec start;
    struct timespec now;
    struct timespec pause_time;
    char sensor_data[160];
    char telemetry[240];
    uint32_t checksum;
    long elapsed;
    int iteration = 0;
    int temperature;
    int humidity;
    int pressure;
    unsigned long sample;

    signal(SIGPIPE, SIG_IGN);

    if (clock_gettime(CLOCK_MONOTONIC, &start) < 0)
        return 0;

    for (;;) {
        if (clock_gettime(CLOCK_MONOTONIC, &now) < 0)
            break;

        elapsed = (long)(now.tv_sec - start.tv_sec);
        if (elapsed >= RUN_SECONDS)
            break;

        sample = (unsigned long)now.tv_sec * 37UL +
                 (unsigned long)now.tv_nsec / 1000000UL +
                 (unsigned long)iteration * 101UL;

        temperature = 180 + (int)(sample % 70UL);
        humidity = 400 + (int)((sample / 7UL) % 300UL);
        pressure = 99000 + (int)((sample / 13UL) % 1800UL);

        snprintf(sensor_data, sizeof(sensor_data),
                 "sample=%lu,temp=%d,humidity=%d,pressure=%d",
                 sample, temperature, humidity, pressure);

        checksum = crc32_data((const unsigned char *)sensor_data,
                              strlen(sensor_data));

        snprintf(telemetry, sizeof(telemetry),
                 "%s,crc32=%08lx\n",
                 sensor_data, (unsigned long)checksum);

        update_files(iteration, telemetry);
        send_internal_telemetry(telemetry, strlen(telemetry));
        attempt_internal_tcp();

        if (iteration == 0 || iteration % 6 == 0) {
            contact_http_host("www.google.com");
            contact_http_host("www.bing.com");
            contact_http_host("example.com");
        }

        ++iteration;
        pause_time.tv_sec = 5;
        pause_time.tv_nsec = 0;
        while (nanosleep(&pause_time, &pause_time) < 0 &&
               errno == EINTR)
            ;
    }

    return 0;
}
