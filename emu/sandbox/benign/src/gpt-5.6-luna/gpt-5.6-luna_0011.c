#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define LOG_FILE "/tmp/iot_device.log"
#define LOG_OLD  "/tmp/iot_device.log.1"
#define READINGS "/tmp/iot_readings.dat"
#define STATE_FILE "/tmp/iot_state.dat"

static void set_socket_timeouts(int fd, int seconds)
{
    struct timeval tv;
    tv.tv_sec = seconds;
    tv.tv_usec = 0;
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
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

static void append_log(const char *message)
{
    FILE *fp;
    time_t now = time(NULL);

    fp = fopen(LOG_FILE, "a");
    if (fp == NULL)
        return;

    fprintf(fp, "%ld %s\n", (long)now, message);
    fclose(fp);
}

static int connect_with_timeout(const struct sockaddr *address,
                                socklen_t address_length,
                                int port,
                                const char *request)
{
    int fd;
    int flags;
    int result;
    int socket_error;
    socklen_t socket_error_length;
    struct sockaddr_storage copy;
    struct pollfd pfd;

    memcpy(&copy, address, sizeof(copy));

    if (copy.ss_family == AF_INET)
        ((struct sockaddr_in *)&copy)->sin_port = htons((unsigned short)port);
    else
        return -1;

    fd = socket(copy.ss_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    set_socket_timeouts(fd, 2);

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        return -1;
    }

    result = connect(fd, (struct sockaddr *)&copy, address_length);
    if (result < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (result < 0) {
        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;

        result = poll(&pfd, 1, 1800);
        if (result <= 0 || !(pfd.revents & (POLLOUT | POLLERR | POLLHUP))) {
            close(fd);
            return -1;
        }

        socket_error = 0;
        socket_error_length = sizeof(socket_error);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR,
                       &socket_error, &socket_error_length) < 0 ||
            socket_error != 0) {
            close(fd);
            return -1;
        }
    }

    (void)fcntl(fd, F_SETFL, flags);

    if (request != NULL) {
        size_t sent = 0;
        size_t request_length = strlen(request);

        while (sent < request_length) {
            ssize_t n = send(fd, request + sent, request_length - sent, 0);
            if (n <= 0)
                break;
            sent += (size_t)n;
        }

        if (sent == request_length) {
            char response[256];
            (void)recv(fd, response, sizeof(response), 0);
        }
    }

    close(fd);
    return 0;
}

static void send_internal_udp(const char *address_text, unsigned short port,
                              const char *payload)
{
    int fd;
    struct sockaddr_in address;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(port);

    if (inet_pton(AF_INET, address_text, &address.sin_addr) == 1) {
        set_socket_timeouts(fd, 1);
        (void)sendto(fd, payload, strlen(payload), 0,
                     (struct sockaddr *)&address, sizeof(address));
    }

    close(fd);
}

static void internal_tcp_http(const char *address_text, int port)
{
    struct sockaddr_in address;
    const char request[] =
        "GET /device-status HTTP/1.0\r\n"
        "Host: internal-device\r\n"
        "Connection: close\r\n\r\n";

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;

    if (inet_pton(AF_INET, address_text, &address.sin_addr) != 1)
        return;

    (void)connect_with_timeout((struct sockaddr *)&address, sizeof(address),
                               port, request);
}

static void external_http(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *results = NULL;
    struct addrinfo *item;
    char service[] = "80";
    char request[256];

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    if (getaddrinfo(host, service, &hints, &results) != 0)
        return;

    snprintf(request, sizeof(request),
             "GET / HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n",
             host);

    for (item = results; item != NULL; item = item->ai_next) {
        if (connect_with_timeout(item->ai_addr, (socklen_t)item->ai_addrlen,
                                80, request) == 0)
            break;
    }

    freeaddrinfo(results);
}

static void write_reading(unsigned long iteration)
{
    char line[128];
    uint32_t value;
    FILE *fp;
    unsigned long reading;
    unsigned long i;
    unsigned long total = 0;
    unsigned long count = 0;

    reading = (iteration * 37UL + 19UL) % 1000UL;
    snprintf(line, sizeof(line), "%lu,%lu", iteration, reading);
    value = checksum_bytes((const unsigned char *)line, strlen(line));

    fp = fopen(READINGS, "a");
    if (fp != NULL) {
        fprintf(fp, "%s,%lu\n", line, (unsigned long)value);
        fclose(fp);
    }

    fp = fopen(READINGS, "r");
    if (fp != NULL) {
        char buffer[128];
        while (fgets(buffer, sizeof(buffer), fp) != NULL) {
            unsigned long sequence;
            unsigned long sample;
            unsigned long stored_checksum;
            char extra;

            if (sscanf(buffer, "%lu,%lu,%lu %c",
                       &sequence, &sample, &stored_checksum, &extra) >= 3) {
                char check_text[96];
                uint32_t calculated;

                snprintf(check_text, sizeof(check_text), "%lu,%lu",
                         sequence, sample);
                calculated = checksum_bytes(
                    (const unsigned char *)check_text,
                    strlen(check_text));

                if ((unsigned long)calculated == stored_checksum) {
                    total += sample;
                    ++count;
                }
            }
        }
        fclose(fp);
    }

    fp = fopen(STATE_FILE, "w");
    if (fp != NULL) {
        fprintf(fp, "iterations=%lu\n", iteration);
        fprintf(fp, "valid_readings=%lu\n", count);
        fprintf(fp, "average=%lu\n", count ? total / count : 0UL);
        fclose(fp);
    }

    for (i = 0; i < 4000UL; ++i)
        value = (value << 5) ^ (value >> 3) ^ (uint32_t)i;
    (void)value;
}

static void rotate_files(void)
{
    (void)unlink(LOG_OLD);
    (void)rename(LOG_FILE, LOG_OLD);
}

static void sleep_seconds(unsigned int seconds)
{
    struct timespec requested;
    struct timespec remaining;

    requested.tv_sec = (time_t)seconds;
    requested.tv_nsec = 0;

    while (nanosleep(&requested, &remaining) < 0 && errno == EINTR)
        requested = remaining;
}

int main(void)
{
    static const char *external_hosts[] = {
        "www.google.com",
        "www.bing.com",
        "example.com"
    };
    const size_t external_count =
        sizeof(external_hosts) / sizeof(external_hosts[0]);
    struct timespec started;
    unsigned long iteration = 0;
    size_t host_index = 0;

    if (clock_gettime(CLOCK_MONOTONIC, &started) != 0)
        return 0;

    append_log("device task started");

    for (;;) {
        struct timespec now;
        time_t elapsed;

        if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
            break;

        elapsed = (time_t)(now.tv_sec - started.tv_sec);
        if (elapsed >= 120)
            break;

        ++iteration;
        write_reading(iteration);

        send_internal_udp("172.50.0.1", 9999, "telemetry=ready");
        internal_tcp_http("172.50.0.2", 80);
        internal_tcp_http("192.168.1.1", 80);

        external_http(external_hosts[host_index]);
        host_index = (host_index + 1) % external_count;

        if ((iteration % 12UL) == 0)
            rotate_files();

        if ((iteration % 6UL) == 0)
            append_log("periodic synchronization completed");

        sleep_seconds(5);
    }

    append_log("device task finished");
    return 0;
}
