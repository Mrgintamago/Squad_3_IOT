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
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_ITERATIONS 24
#define ITERATION_DELAY 5
#define MESSAGE_COUNT 8
#define MESSAGE_SIZE 128

static int wait_for_fd(int fd, int writing, int seconds)
{
    fd_set set;
    struct timeval tv;

    FD_ZERO(&set);
    FD_SET(fd, &set);
    tv.tv_sec = seconds;
    tv.tv_usec = 0;

    for (;;) {
        int rc = select(fd + 1, writing ? NULL : &set,
                        writing ? &set : NULL, NULL, &tv);
        if (rc < 0 && errno == EINTR)
            continue;
        return rc;
    }
}

static int set_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static int connect_with_timeout(const struct sockaddr *address,
                               socklen_t address_length)
{
    int fd;
    int result;
    int error = 0;
    socklen_t error_length = sizeof(error);

    fd = socket(address->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    if (set_nonblocking(fd) < 0) {
        close(fd);
        return -1;
    }

    result = connect(fd, address, address_length);
    if (result == 0)
        return fd;

    if (errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    result = wait_for_fd(fd, 1, 2);
    if (result <= 0) {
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

static int send_all_with_timeout(int fd, const char *data, size_t length)
{
    size_t sent = 0;

    while (sent < length) {
        ssize_t n;

        if (wait_for_fd(fd, 1, 2) <= 0)
            return -1;

        n = send(fd, data + sent, length - sent, 0);
        if (n > 0) {
            sent += (size_t)n;
            continue;
        }
        if (n < 0 && errno == EINTR)
            continue;
        return -1;
    }

    return 0;
}

static void read_brief_response(int fd)
{
    char buffer[256];

    for (;;) {
        ssize_t n;

        if (wait_for_fd(fd, 0, 2) <= 0)
            break;

        n = recv(fd, buffer, sizeof(buffer), 0);
        if (n > 0)
            continue;
        if (n < 0 && errno == EINTR)
            continue;
        break;
    }
}

static void contact_external_host(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *results = NULL;
    struct addrinfo *current;
    char request[512];

    memset(&hints, 0, sizeof(hints));
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_family = AF_UNSPEC;

    if (getaddrinfo(host, "80", &hints, &results) != 0)
        return;

    snprintf(request, sizeof(request),
             "GET / HTTP/1.0\r\n"
             "Host: %s\r\n"
             "User-Agent: embedded-status/1.0\r\n"
             "Connection: close\r\n\r\n", host);

    for (current = results; current != NULL; current = current->ai_next) {
        int fd = connect_with_timeout(current->ai_addr,
                                      (socklen_t)current->ai_addrlen);
        if (fd < 0)
            continue;

        if (send_all_with_timeout(fd, request, strlen(request)) == 0)
            read_brief_response(fd);

        close(fd);
        break;
    }

    freeaddrinfo(results);
}

static void send_internal_udp(const char *address_text,
                              unsigned short port,
                              const char *payload)
{
    int fd;
    struct sockaddr_in address;
    struct timeval timeout;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(port);

    if (inet_pton(AF_INET, address_text, &address.sin_addr) != 1) {
        close(fd);
        return;
    }

    timeout.tv_sec = 1;
    timeout.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

    (void)sendto(fd, payload, strlen(payload), 0,
                 (const struct sockaddr *)&address, sizeof(address));
    close(fd);
}

static void try_internal_tcp(const char *address_text, unsigned short port,
                             const char *payload)
{
    struct sockaddr_in address;
    int fd;

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(port);

    if (inet_pton(AF_INET, address_text, &address.sin_addr) != 1)
        return;

    fd = connect_with_timeout((const struct sockaddr *)&address,
                              sizeof(address));
    if (fd < 0)
        return;

    (void)send_all_with_timeout(fd, payload, strlen(payload));
    close(fd);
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

static void make_paths(char *log_path, size_t log_size,
                       char *reading_path, size_t reading_size,
                       char *state_path, size_t state_size,
                       char *old_path, size_t old_size)
{
    long pid = (long)getpid();

    snprintf(log_path, log_size, "/tmp/iot_task_%ld.log", pid);
    snprintf(reading_path, reading_size, "/tmp/iot_task_%ld.readings", pid);
    snprintf(state_path, state_size, "/tmp/iot_task_%ld.state", pid);
    snprintf(old_path, old_size, "/tmp/iot_task_%ld.log.old", pid);
}

static void append_messages(const char *log_path, const char *reading_path,
                            int iteration, uint32_t *running_checksum)
{
    FILE *log_file;
    FILE *reading_file;
    int i;

    log_file = fopen(log_path, "a");
    reading_file = fopen(reading_path, "a");
    if (log_file == NULL || reading_file == NULL) {
        if (log_file != NULL)
            fclose(log_file);
        if (reading_file != NULL)
            fclose(reading_file);
        return;
    }

    for (i = 0; i < MESSAGE_COUNT; ++i) {
        int temperature = 20 + ((iteration * 7 + i * 3) % 13);
        int humidity = 40 + ((iteration * 11 + i * 5) % 35);
        char message[MESSAGE_SIZE];
        size_t length;
        uint32_t sum;

        snprintf(message, sizeof(message),
                 "reading=%d temperature=%d humidity=%d\n",
                 i, temperature, humidity);
        length = strlen(message);
        sum = checksum_bytes((const unsigned char *)message, length);
        *running_checksum ^= sum + (uint32_t)i;

        fputs(message, log_file);
        fprintf(reading_file, "%d,%d,%d,%08x\n",
                i, temperature, humidity, sum);
    }

    fflush(log_file);
    fflush(reading_file);
    fclose(log_file);
    fclose(reading_file);
}

static void read_and_process_files(const char *log_path,
                                   const char *reading_path,
                                   uint32_t *checksum,
                                   long *reading_count)
{
    FILE *file;
    char line[256];

    file = fopen(log_path, "r");
    if (file != NULL) {
        while (fgets(line, sizeof(line), file) != NULL) {
            *checksum ^= checksum_bytes((const unsigned char *)line,
                                         strlen(line));
        }
        fclose(file);
    }

    file = fopen(reading_path, "r");
    if (file != NULL) {
        while (fgets(line, sizeof(line), file) != NULL) {
            int id;
            int temperature;
            int humidity;
            unsigned int stored_sum;

            if (sscanf(line, "%d,%d,%d,%x",
                       &id, &temperature, &humidity, &stored_sum) == 4) {
                if (temperature >= -50 && temperature <= 100 &&
                    humidity >= 0 && humidity <= 100) {
                    *reading_count += 1;
                    *checksum ^= (uint32_t)(id + temperature + humidity);
                    *checksum ^= stored_sum;
                }
            }
        }
        fclose(file);
    }
}

static void update_state(const char *state_path, int iteration,
                         uint32_t checksum, long reading_count)
{
    FILE *file = fopen(state_path, "w");

    if (file == NULL)
        return;

    fprintf(file, "iteration=%d\nchecksum=%08x\nreadings=%ld\n",
            iteration, checksum, reading_count);
    fclose(file);
}

static void pause_seconds(int seconds)
{
    struct timespec request;
    struct timespec remaining;

    request.tv_sec = seconds;
    request.tv_nsec = 0;

    while (nanosleep(&request, &remaining) < 0 && errno == EINTR)
        request = remaining;
}

int main(void)
{
    char log_path[96];
    char reading_path[96];
    char state_path[96];
    char old_path[96];
    uint32_t checksum = 0;
    long reading_count = 0;
    int iteration;

    signal(SIGPIPE, SIG_IGN);

    make_paths(log_path, sizeof(log_path),
               reading_path, sizeof(reading_path),
               state_path, sizeof(state_path),
               old_path, sizeof(old_path));

    for (iteration = 0; iteration < RUN_ITERATIONS; ++iteration) {
        char payload[256];

        append_messages(log_path, reading_path, iteration, &checksum);
        read_and_process_files(log_path, reading_path,
                               &checksum, &reading_count);
        update_state(state_path, iteration, checksum, reading_count);

        snprintf(payload, sizeof(payload),
                 "device=local-task iteration=%d checksum=%08x readings=%ld",
                 iteration, checksum, reading_count);

        send_internal_udp("172.50.0.1", 1883, payload);
        send_internal_udp("172.50.0.2", 1883, payload);
        send_internal_udp("192.168.1.1", 1883, payload);

        if ((iteration % 6) == 0)
            try_internal_tcp("172.50.0.2", 1883, payload);

        if (iteration == 0 || iteration == 12) {
            contact_external_host("www.google.com");
            contact_external_host("www.bing.com");
            contact_external_host("example.com");
        }

        if (iteration == 8 || iteration == 16) {
            (void)rename(log_path, old_path);
            (void)unlink(old_path);
        }

        if (iteration + 1 < RUN_ITERATIONS)
            pause_seconds(ITERATION_DELAY);
    }

    return 0;
}
