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

#define CONFIG_FILE "/tmp/iot_config.cfg"
#define CONFIG_TMP  "/tmp/iot_config.tmp"
#define LOG_FILE    "/tmp/iot_task.log"
#define LOG_OLD     "/tmp/iot_task.log.old"
#define READINGS    "/tmp/iot_readings.dat"
#define STATE_FILE  "/tmp/iot_state.dat"

#define RUN_SECONDS 120
#define ITERATIONS  12
#define BUFFER_SIZE 4096

static uint32_t checksum_bytes(const unsigned char *data, size_t len)
{
    uint32_t value = 2166136261u;
    size_t i;

    for (i = 0; i < len; ++i) {
        value ^= data[i];
        value *= 16777619u;
        value = (value << 5) | (value >> 27);
    }
    return value;
}

static void sleep_until(const struct timespec *deadline)
{
    struct timespec now;
    struct timespec remaining;

    for (;;) {
        if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
            return;

        remaining.tv_sec = deadline->tv_sec - now.tv_sec;
        remaining.tv_nsec = deadline->tv_nsec - now.tv_nsec;

        if (remaining.tv_nsec < 0) {
            remaining.tv_sec--;
            remaining.tv_nsec += 1000000000L;
        }

        if (remaining.tv_sec < 0 ||
            (remaining.tv_sec == 0 && remaining.tv_nsec <= 0))
            return;

        if (nanosleep(&remaining, NULL) == 0)
            return;

        if (errno != EINTR)
            return;
    }
}

static size_t read_config(char *buffer, size_t capacity)
{
    FILE *fp;
    size_t count;

    if (capacity == 0)
        return 0;

    fp = fopen(CONFIG_FILE, "r");
    if (fp == NULL) {
        snprintf(buffer, capacity,
                 "device=embedded-linux\n"
                 "mode=configuration-sync\n"
                 "interval=10\n");
        return strlen(buffer);
    }

    count = fread(buffer, 1, capacity - 1, fp);
    fclose(fp);
    buffer[count] = '\0';
    return count;
}

static void update_config(int iteration, uint32_t previous_sum)
{
    char config[BUFFER_SIZE];
    char updated[BUFFER_SIZE];
    char line[128];
    size_t used;
    int written;
    FILE *fp;

    used = read_config(config, sizeof(config));

    written = snprintf(line, sizeof(line),
                       "last_iteration=%d\nlast_checksum=%u\n",
                       iteration, (unsigned int)previous_sum);
    if (written < 0)
        return;

    if (used + (size_t)written >= sizeof(updated))
        used = sizeof(updated) - (size_t)written - 1;

    memcpy(updated, config, used);
    memcpy(updated + used, line, (size_t)written);
    updated[used + (size_t)written] = '\0';

    fp = fopen(CONFIG_TMP, "w");
    if (fp == NULL)
        return;

    if (fwrite(updated, 1, used + (size_t)written, fp) ==
        used + (size_t)written) {
        fflush(fp);
        fsync(fileno(fp));
        fclose(fp);
        rename(CONFIG_TMP, CONFIG_FILE);
    } else {
        fclose(fp);
        unlink(CONFIG_TMP);
    }
}

static void append_task_files(int iteration, uint32_t config_sum)
{
    FILE *log_fp;
    FILE *reading_fp;
    FILE *state_fp;
    FILE *readback_fp;
    char line[256];
    char readback[BUFFER_SIZE];
    size_t read_count;
    time_t now;
    uint32_t reading_sum;

    now = time(NULL);
    reading_sum = config_sum ^ (uint32_t)(iteration * 2654435761u);

    log_fp = fopen(LOG_FILE, "a");
    if (log_fp != NULL) {
        fprintf(log_fp, "time=%ld iteration=%d config_checksum=%u reading=%u\n",
                (long)now, iteration, (unsigned int)config_sum,
                (unsigned int)reading_sum);
        fclose(log_fp);
    }

    reading_fp = fopen(READINGS, "a");
    if (reading_fp != NULL) {
        fprintf(reading_fp, "%d %u %ld\n", iteration,
                (unsigned int)reading_sum, (long)now);
        fclose(reading_fp);
    }

    readback_fp = fopen(READINGS, "r");
    if (readback_fp != NULL) {
        read_count = fread(readback, 1, sizeof(readback) - 1, readback_fp);
        readback[read_count] = '\0';
        fclose(readback_fp);
        (void)checksum_bytes((const unsigned char *)readback, read_count);
    }

    state_fp = fopen(STATE_FILE, "w");
    if (state_fp != NULL) {
        snprintf(line, sizeof(line),
                 "iteration=%d\nconfig_checksum=%u\nreading_checksum=%u\n",
                 iteration, (unsigned int)config_sum,
                 (unsigned int)reading_sum);
        fputs(line, state_fp);
        fclose(state_fp);
    }
}

static void rotate_files(int iteration)
{
    if (iteration % 4 == 3) {
        unlink(LOG_OLD);
        rename(LOG_FILE, LOG_OLD);
    }

    if (iteration % 8 == 7)
        unlink(READINGS);
}

static int make_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);

    if (flags < 0)
        return -1;

    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static void send_internal_telemetry(int iteration, uint32_t config_sum)
{
    static const char *addresses[] = {
        "172.50.0.1",
        "172.50.0.2",
        "192.168.1.1"
    };
    int fd;
    int i;
    struct sockaddr_in destination;
    char message[160];
    int length;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    (void)make_nonblocking(fd);

    length = snprintf(message, sizeof(message),
                      "iot-telemetry seed=f954f6a1d2ee iteration=%d checksum=%u",
                      iteration, (unsigned int)config_sum);
    if (length < 0) {
        close(fd);
        return;
    }

    for (i = 0; i < 3; ++i) {
        memset(&destination, 0, sizeof(destination));
        destination.sin_family = AF_INET;
        destination.sin_port = htons(9000);

        if (inet_pton(AF_INET, addresses[i], &destination.sin_addr) == 1) {
            (void)sendto(fd, message, (size_t)length, 0,
                         (struct sockaddr *)&destination,
                         sizeof(destination));
        }
    }

    close(fd);
}

static int connect_with_timeout(const struct addrinfo *address, int seconds)
{
    int fd;
    int result;
    int error_value;
    socklen_t error_length;
    fd_set write_set;
    struct timeval timeout;

    fd = socket(address->ai_family, address->ai_socktype,
                address->ai_protocol);
    if (fd < 0)
        return -1;

    if (make_nonblocking(fd) != 0) {
        close(fd);
        return -1;
    }

    result = connect(fd, address->ai_addr, address->ai_addrlen);
    if (result == 0)
        return fd;

    if (errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    FD_ZERO(&write_set);
    FD_SET(fd, &write_set);
    timeout.tv_sec = seconds;
    timeout.tv_usec = 0;

    result = select(fd + 1, NULL, &write_set, NULL, &timeout);
    if (result <= 0) {
        close(fd);
        return -1;
    }

    error_value = 0;
    error_length = sizeof(error_value);
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error_value,
                   &error_length) != 0 || error_value != 0) {
        close(fd);
        return -1;
    }

    return fd;
}

static void contact_external_host(const char *hostname,
                                  int iteration,
                                  uint32_t config_sum)
{
    struct addrinfo hints;
    struct addrinfo *results;
    struct addrinfo *current;
    char request[512];
    char port[] = "80";
    char response[256];
    int fd;
    int request_length;
    int sent;
    fd_set read_set;
    struct timeval timeout;

    memset(&hints, 0, sizeof(hints));
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_family = AF_UNSPEC;

    results = NULL;
    if (getaddrinfo(hostname, port, &hints, &results) != 0)
        return;

    request_length = snprintf(
        request, sizeof(request),
        "GET /iot-sync?iteration=%d&checksum=%u HTTP/1.1\r\n"
        "Host: %s\r\n"
        "User-Agent: embedded-config-task/1.0\r\n"
        "Connection: close\r\n\r\n",
        iteration, (unsigned int)config_sum, hostname);

    if (request_length < 0) {
        freeaddrinfo(results);
        return;
    }

    fd = -1;
    for (current = results; current != NULL; current = current->ai_next) {
        fd = connect_with_timeout(current, 1);
        if (fd >= 0)
            break;
    }

    if (fd < 0) {
        freeaddrinfo(results);
        return;
    }

    sent = (int)send(fd, request, (size_t)request_length, 0);
    if (sent > 0) {
        FD_ZERO(&read_set);
        FD_SET(fd, &read_set);
        timeout.tv_sec = 1;
        timeout.tv_usec = 0;

        if (select(fd + 1, &read_set, NULL, NULL, &timeout) > 0)
            (void)recv(fd, response, sizeof(response), 0);
    }

    close(fd);
    freeaddrinfo(results);
}

static void perform_cpu_work(const char *config, size_t config_length,
                             int iteration)
{
    uint32_t sum;
    unsigned long value;
    size_t i;
    int digits;

    sum = checksum_bytes((const unsigned char *)config, config_length);
    value = 0;
    digits = 0;

    for (i = 0; i < config_length; ++i) {
        if (config[i] >= '0' && config[i] <= '9') {
            value = (value * 10UL + (unsigned long)(config[i] - '0')) %
                    1000003UL;
            ++digits;
        }
        sum ^= (uint32_t)((unsigned char)config[i] * (unsigned int)(i + 1));
        sum = (sum << 3) | (sum >> 29);
    }

    value = (value + (unsigned long)sum +
             (unsigned long)(iteration * 17)) % 1000003UL;

    if (digits == -1 || value == 1000004UL)
        unlink("/tmp/iot-unused");
}

int main(void)
{
    static const char *external_hosts[] = {
        "www.google.com",
        "www.bing.com",
        "example.com"
    };
    char config[BUFFER_SIZE];
    size_t config_length;
    uint32_t config_sum;
    struct timespec start;
    struct timespec deadline;
    int iteration;

    signal(SIGPIPE, SIG_IGN);

    if (clock_gettime(CLOCK_MONOTONIC, &start) != 0)
        return 0;

    for (iteration = 0; iteration < ITERATIONS; ++iteration) {
        config_length = read_config(config, sizeof(config));
        config_sum = checksum_bytes((const unsigned char *)config,
                                     config_length);

        perform_cpu_work(config, config_length, iteration);
        update_config(iteration, config_sum);
        append_task_files(iteration, config_sum);
        rotate_files(iteration);

        send_internal_telemetry(iteration, config_sum);

        contact_external_host(
            external_hosts[iteration % 3], iteration, config_sum);

        deadline = start;
        deadline.tv_sec += (time_t)((iteration + 1) *
                                    (RUN_SECONDS / ITERATIONS));
        sleep_until(&deadline);
    }

    return 0;
}
