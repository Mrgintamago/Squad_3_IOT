#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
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
#define MAX_MESSAGES 16
#define MESSAGE_SIZE 192

static int wait_fd(int fd, int writable, int seconds)
{
    fd_set set;
    struct timeval tv;

    FD_ZERO(&set);
    FD_SET(fd, &set);
    tv.tv_sec = seconds;
    tv.tv_usec = 0;

    if (select(fd + 1, writable ? NULL : &set,
               writable ? &set : NULL, NULL, &tv) > 0)
        return 1;
    return 0;
}

static uint32_t checksum_bytes(const unsigned char *data, size_t len)
{
    uint32_t value = 2166136261u;
    size_t i;

    for (i = 0; i < len; ++i) {
        value ^= data[i];
        value *= 16777619u;
        value ^= value >> 13;
    }
    return value;
}

static void append_text(const char *path, const char *text)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (fd >= 0) {
        size_t left = strlen(text);
        const char *p = text;

        while (left > 0) {
            ssize_t n = write(fd, p, left);
            if (n <= 0)
                break;
            p += n;
            left -= (size_t)n;
        }
        close(fd);
    }
}

static void write_state(unsigned long iteration, uint32_t checksum)
{
    char buffer[128];
    int fd;
    int length;

    fd = open("/tmp/iot_task_23c23ad08ff8.state",
              O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0)
        return;

    length = snprintf(buffer, sizeof(buffer),
                      "iteration=%lu\nchecksum=%u\n",
                      iteration, checksum);
    if (length > 0)
        (void)write(fd, buffer, (size_t)length);
    close(fd);
}

static void read_back_files(void)
{
    int fd;
    char buffer[256];

    fd = open("/tmp/iot_task_23c23ad08ff8.log", O_RDONLY);
    if (fd >= 0) {
        (void)read(fd, buffer, sizeof(buffer));
        close(fd);
    }

    fd = open("/tmp/iot_task_23c23ad08ff8.readings", O_RDONLY);
    if (fd >= 0) {
        (void)read(fd, buffer, sizeof(buffer));
        close(fd);
    }

    fd = open("/tmp/iot_task_23c23ad08ff8.state", O_RDONLY);
    if (fd >= 0) {
        (void)read(fd, buffer, sizeof(buffer));
        close(fd);
    }
}

static void rotate_files(void)
{
    (void)unlink("/tmp/iot_task_23c23ad08ff8.log.1");
    (void)rename("/tmp/iot_task_23c23ad08ff8.log",
                "/tmp/iot_task_23c23ad08ff8.log.1");

    (void)unlink("/tmp/iot_task_23c23ad08ff8.readings.1");
    (void)rename("/tmp/iot_task_23c23ad08ff8.readings",
                "/tmp/iot_task_23c23ad08ff8.readings.1");
}

static void send_udp_ipv4(const char *address, unsigned short port,
                          const void *data, size_t length)
{
    int fd;
    struct sockaddr_in destination;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&destination, 0, sizeof(destination));
    destination.sin_family = AF_INET;
    destination.sin_port = htons(port);

    if (inet_pton(AF_INET, address, &destination.sin_addr) == 1)
        (void)sendto(fd, data, length, 0,
                     (struct sockaddr *)&destination,
                     sizeof(destination));

    close(fd);
}

static void contact_tcp_ipv4(const char *address, unsigned short port,
                             const char *request)
{
    int fd;
    int flags;
    int connected = 0;
    int error_value;
    socklen_t error_length;
    struct sockaddr_in destination;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0)
        (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    memset(&destination, 0, sizeof(destination));
    destination.sin_family = AF_INET;
    destination.sin_port = htons(port);

    if (inet_pton(AF_INET, address, &destination.sin_addr) != 1) {
        close(fd);
        return;
    }

    if (connect(fd, (struct sockaddr *)&destination,
                sizeof(destination)) == 0) {
        connected = 1;
    } else if (errno == EINPROGRESS && wait_fd(fd, 1, 1)) {
        error_length = sizeof(error_value);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR,
                       &error_value, &error_length) == 0 &&
            error_value == 0)
            connected = 1;
    }

    if (connected && request != NULL)
        (void)send(fd, request, strlen(request), 0);

    close(fd);
}

static void internal_network_activity(const char *payload)
{
    static const char *addresses[] = {
        "172.50.0.1",
        "172.50.0.2",
        "192.168.1.1"
    };
    size_t i;

    for (i = 0; i < sizeof(addresses) / sizeof(addresses[0]); ++i) {
        send_udp_ipv4(addresses[i], 1883, payload, strlen(payload));
        contact_tcp_ipv4(addresses[i], 80,
                         "GET /telemetry HTTP/1.0\r\nHost: device\r\n\r\n");
    }
}

static void external_http_activity(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *result = NULL;
    struct addrinfo *current;
    char request[256];

    memset(&hints, 0, sizeof(hints));
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_family = AF_UNSPEC;

    if (getaddrinfo(host, "80", &hints, &result) != 0)
        return;

    snprintf(request, sizeof(request),
             "GET / HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n",
             host);

    for (current = result; current != NULL; current = current->ai_next) {
        int fd;
        int flags;
        int connected = 0;
        int error_value;
        socklen_t error_length;
        char buffer[256];

        fd = socket(current->ai_family, current->ai_socktype,
                    current->ai_protocol);
        if (fd < 0)
            continue;

        flags = fcntl(fd, F_GETFL, 0);
        if (flags >= 0)
            (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);

        if (connect(fd, current->ai_addr, current->ai_addrlen) == 0) {
            connected = 1;
        } else if (errno == EINPROGRESS && wait_fd(fd, 1, 2)) {
            error_length = sizeof(error_value);
            if (getsockopt(fd, SOL_SOCKET, SO_ERROR,
                           &error_value, &error_length) == 0 &&
                error_value == 0)
                connected = 1;
        }

        if (connected) {
            (void)send(fd, request, strlen(request), 0);
            if (wait_fd(fd, 0, 1))
                (void)recv(fd, buffer, sizeof(buffer), 0);
            close(fd);
            break;
        }

        close(fd);
    }

    freeaddrinfo(result);
}

static void add_message(char messages[MAX_MESSAGES][MESSAGE_SIZE],
                        int *count, unsigned long iteration,
                        int reading, uint32_t checksum)
{
    if (*count >= MAX_MESSAGES)
        return;

    snprintf(messages[*count], MESSAGE_SIZE,
             "id=%lu reading=%d checksum=%u\n",
             iteration, reading, checksum);
    ++(*count);
}

int main(void)
{
    char messages[MAX_MESSAGES][MESSAGE_SIZE];
    char batch[1024];
    char log_line[256];
    char reading_line[256];
    unsigned long iteration = 0;
    unsigned long started;
    unsigned long now;
    uint32_t running_checksum = 0;
    int message_count = 0;
    int rotation_counter = 0;

    (void)signal(SIGPIPE, SIG_IGN);

    started = (unsigned long)time(NULL);
    append_text("/tmp/iot_task_23c23ad08ff8.log",
                "task-started\n");

    while (1) {
        int reading;
        int parsed;
        int batch_length = 0;
        int i;
        struct timespec ts;

        now = (unsigned long)time(NULL);
        if (now >= started && now - started >= RUN_SECONDS)
            break;

        ++iteration;

        ts.tv_sec = (time_t)(iteration * 17UL);
        ts.tv_nsec = 0;
        reading = (int)((ts.tv_sec ^ (time_t)(iteration * 31UL)) % 1000);

        snprintf(reading_line, sizeof(reading_line),
                 "time=%lu iteration=%lu value=%d\n",
                 now, iteration, reading);
        append_text("/tmp/iot_task_23c23ad08ff8.readings",
                    reading_line);

        running_checksum = checksum_bytes(
            (const unsigned char *)reading_line,
            strlen(reading_line)) ^ running_checksum;

        parsed = 0;
        if (sscanf(reading_line, "time=%*lu iteration=%*lu value=%d",
                   &parsed) == 1) {
            int adjusted = parsed;
            if (adjusted < 0)
                adjusted = 0;
            running_checksum ^= (uint32_t)(adjusted * 2654435761u);
        }

        add_message(messages, &message_count, iteration, reading,
                    running_checksum);

        if (message_count >= 4 || iteration % 5 == 0) {
            for (i = 0; i < message_count; ++i) {
                size_t remaining = sizeof(batch) - (size_t)batch_length;
                int n = snprintf(batch + batch_length, remaining,
                                 "%s", messages[i]);
                if (n < 0 || (size_t)n >= remaining)
                    break;
                batch_length += n;
            }

            if (batch_length > 0)
                internal_network_activity(batch);

            message_count = 0;
        }

        snprintf(log_line, sizeof(log_line),
                 "iteration=%lu messages=%d checksum=%u\n",
                 iteration, message_count, running_checksum);
        append_text("/tmp/iot_task_23c23ad08ff8.log", log_line);
        write_state(iteration, running_checksum);

        if (iteration % 3 == 0) {
            external_http_activity("www.google.com");
            external_http_activity("www.bing.com");
            external_http_activity("example.com");
        }

        if (iteration % 6 == 0) {
            read_back_files();
            ++rotation_counter;
            if (rotation_counter >= 3) {
                rotate_files();
                rotation_counter = 0;
            }
        }

        sleep(5);
    }

    if (message_count > 0)
        internal_network_activity(messages[0]);

    read_back_files();
    append_text("/tmp/iot_task_23c23ad08ff8.log",
                "task-finished\n");

    return 0;
}
