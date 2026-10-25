#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <time.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <netinet/in.h>

#define RUN_SECONDS 120
#define ITERATION_SECONDS 5
#define CONNECT_TIMEOUT_MS 600
#define IO_TIMEOUT_MS 700

static uint32_t checksum32(const unsigned char *data, size_t length)
{
    uint32_t value = 2166136261u;
    size_t i;

    for (i = 0; i < length; ++i) {
        value ^= data[i];
        value *= 16777619u;
        value ^= value >> 13;
    }

    return value;
}

static long long monotonic_milliseconds(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;

    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

static void sleep_until_milliseconds(long long target)
{
    for (;;) {
        long long now = monotonic_milliseconds();
        long long remaining = target - now;
        struct timespec delay;

        if (remaining <= 0)
            return;

        delay.tv_sec = (time_t)(remaining / 1000);
        delay.tv_nsec = (long)((remaining % 1000) * 1000000L);
        if (nanosleep(&delay, NULL) == 0)
            return;
        if (errno != EINTR)
            return;
    }
}

static int wait_for_socket(int fd, int write_ready, int milliseconds)
{
    fd_set set;
    struct timeval tv;
    int result;

    FD_ZERO(&set);
    FD_SET(fd, &set);
    tv.tv_sec = milliseconds / 1000;
    tv.tv_usec = (milliseconds % 1000) * 1000;

    if (write_ready)
        result = select(fd + 1, NULL, &set, NULL, &tv);
    else
        result = select(fd + 1, &set, NULL, NULL, &tv);

    return result > 0 && FD_ISSET(fd, &set);
}

static int connect_with_timeout(const struct sockaddr *address,
                                socklen_t address_length,
                                int milliseconds)
{
    int fd;
    int flags;
    int error = 0;
    socklen_t error_length = sizeof(error);

    fd = socket(address->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        return -1;
    }

    if (connect(fd, address, address_length) == 0)
        return fd;

    if (errno != EINPROGRESS ||
        !wait_for_socket(fd, 1, milliseconds) ||
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &error_length) < 0 ||
        error != 0) {
        close(fd);
        return -1;
    }

    return fd;
}

static void send_internal_telemetry(int iteration, uint32_t sensor_sum)
{
    const char *targets[] = {"172.50.0.1", "172.50.0.2"};
    int i;

    for (i = 0; i < 2; ++i) {
        int fd;
        struct sockaddr_in destination;
        char packet[128];
        int length;

        fd = socket(AF_INET, SOCK_DGRAM, 0);
        if (fd < 0)
            continue;

        memset(&destination, 0, sizeof(destination));
        destination.sin_family = AF_INET;
        destination.sin_port = htons(9999);

        if (inet_pton(AF_INET, targets[i], &destination.sin_addr) != 1) {
            close(fd);
            continue;
        }

        length = snprintf(packet, sizeof(packet),
                          "sensor=%d,sequence=%d,checksum=%08x\n",
                          420 + (iteration % 17), iteration, sensor_sum);

        if (length > 0 && (size_t)length < sizeof(packet))
            (void)sendto(fd, packet, (size_t)length, 0,
                         (struct sockaddr *)&destination,
                         sizeof(destination));

        close(fd);
    }
}

static void contact_internal_gateway(uint32_t sensor_sum)
{
    struct sockaddr_in address;
    int fd;
    char message[96];
    int length;

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(80);

    if (inet_pton(AF_INET, "192.168.1.1", &address.sin_addr) != 1)
        return;

    fd = connect_with_timeout((struct sockaddr *)&address, sizeof(address),
                              CONNECT_TIMEOUT_MS);
    if (fd < 0)
        return;

    length = snprintf(message, sizeof(message),
                      "GET /device-status?checksum=%08x HTTP/1.0\r\n"
                      "Host: 192.168.1.1\r\n"
                      "Connection: close\r\n\r\n",
                      sensor_sum);

    if (length > 0 && (size_t)length < sizeof(message)) {
        if (wait_for_socket(fd, 1, IO_TIMEOUT_MS))
            (void)send(fd, message, (size_t)length, MSG_NOSIGNAL);
    }

    close(fd);
}

static void contact_external_host(const char *host, uint32_t sensor_sum)
{
    struct addrinfo hints;
    struct addrinfo *results = NULL;
    struct addrinfo *entry;
    char service[] = "80";
    char request[256];
    char response[512];
    int request_length;
    int attempts = 0;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    if (getaddrinfo(host, service, &hints, &results) != 0)
        return;

    request_length = snprintf(
        request, sizeof(request),
        "GET / HTTP/1.0\r\nHost: %s\r\n"
        "User-Agent: embedded-sensor/1.0\r\n"
        "Connection: close\r\n\r\n",
        host);

    if (request_length <= 0 || (size_t)request_length >= sizeof(request)) {
        freeaddrinfo(results);
        return;
    }

    for (entry = results; entry != NULL && attempts < 2; entry = entry->ai_next) {
        int fd;
        long long deadline;

        ++attempts;
        fd = connect_with_timeout(entry->ai_addr, entry->ai_addrlen,
                                  CONNECT_TIMEOUT_MS);
        if (fd < 0)
            continue;

        if (wait_for_socket(fd, 1, IO_TIMEOUT_MS))
            (void)send(fd, request, (size_t)request_length, MSG_NOSIGNAL);

        deadline = monotonic_milliseconds() + IO_TIMEOUT_MS;
        while (monotonic_milliseconds() < deadline) {
            long long remaining = deadline - monotonic_milliseconds();
            int wait_ms = remaining > 250 ? 250 : (int)remaining;
            ssize_t count;

            if (wait_ms <= 0 || !wait_for_socket(fd, 0, wait_ms))
                break;

            count = recv(fd, response, sizeof(response), 0);
            if (count <= 0)
                break;

            sensor_sum ^= checksum32((const unsigned char *)response,
                                      (size_t)count);
        }

        close(fd);
        break;
    }

    freeaddrinfo(results);
}

static void update_files(int iteration, int sensor_value, uint32_t sensor_sum)
{
    FILE *log_file;
    FILE *state_file;
    char line[160];
    char read_buffer[256];
    size_t bytes_read;
    int parsed_value;
    unsigned int parsed_checksum;

    log_file = fopen("/tmp/iot_readings.log", "a");
    if (log_file != NULL) {
        int length = snprintf(line, sizeof(line),
                              "iteration=%d,sensor=%d,checksum=%08x\n",
                              iteration, sensor_value, sensor_sum);
        if (length > 0 && (size_t)length < sizeof(line))
            (void)fwrite(line, 1, (size_t)length, log_file);
        (void)fflush(log_file);
        fclose(log_file);
    }

    log_file = fopen("/tmp/iot_readings.log", "r");
    if (log_file != NULL) {
        bytes_read = fread(read_buffer, 1, sizeof(read_buffer) - 1, log_file);
        read_buffer[bytes_read] = '\0';
        (void)sscanf(read_buffer, "iteration=%*d,sensor=%d,checksum=%x",
                     &parsed_value, &parsed_checksum);
        fclose(log_file);
    }

    state_file = fopen("/tmp/iot_state.dat", "w");
    if (state_file != NULL) {
        (void)fprintf(state_file, "%d %08x\n", iteration, sensor_sum);
        (void)fclose(state_file);
    }

    if (iteration > 0 && iteration % 12 == 0) {
        (void)rename("/tmp/iot_readings.log", "/tmp/iot_readings.prev");
        (void)unlink("/tmp/iot_readings.prev");
    }
}

int main(void)
{
    long long start_time;
    int iteration = 0;

    (void)signal(SIGPIPE, SIG_IGN);
    start_time = monotonic_milliseconds();

    while (monotonic_milliseconds() - start_time < RUN_SECONDS * 1000LL) {
        char sensor_text[96];
        int sensor_value;
        unsigned int raw_checksum;
        uint32_t sensor_sum;
        unsigned long elapsed_seconds;
        int sample_count = 64;
        int samples[64];
        long total = 0;
        int minimum = 1000000;
        int maximum = -1000000;
        int i;

        elapsed_seconds = (unsigned long)
            ((monotonic_milliseconds() - start_time) / 1000LL);

        sensor_value = 400 + (int)((elapsed_seconds * 7UL +
                                    (unsigned long)iteration * 13UL) % 101UL);

        (void)snprintf(sensor_text, sizeof(sensor_text),
                       "temperature=%d,humidity=%d,sequence=%d",
                       sensor_value, 45 + (iteration % 9), iteration);

        raw_checksum = checksum32((const unsigned char *)sensor_text,
                                   strlen(sensor_text));

        if (sscanf(sensor_text, "temperature=%d", &sensor_value) != 1)
            sensor_value = 0;

        for (i = 0; i < sample_count; ++i) {
            samples[i] = sensor_value + ((i * 3 + iteration) % 11) - 5;
            total += samples[i];
            if (samples[i] < minimum)
                minimum = samples[i];
            if (samples[i] > maximum)
                maximum = samples[i];
        }

        sensor_sum = raw_checksum ^
                     (uint32_t)(total / sample_count) ^
                     (uint32_t)minimum ^
                     (uint32_t)maximum;

        update_files(iteration, sensor_value, sensor_sum);
        send_internal_telemetry(iteration, sensor_sum);
        contact_internal_gateway(sensor_sum);

        if (iteration % 4 == 0) {
            contact_external_host("www.google.com", sensor_sum);
            contact_external_host("www.bing.com", sensor_sum);
            contact_external_host("example.com", sensor_sum);
        }

        ++iteration;
        sleep_until_milliseconds(start_time +
                                 (long long)iteration *
                                 ITERATION_SECONDS * 1000LL);
    }

    return 0;
}
