#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <setjmp.h>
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
#define INTERVAL_SECONDS 10
#define CONNECT_TIMEOUT_SECONDS 2
#define IO_TIMEOUT_SECONDS 2

static jmp_buf dns_jump;
static volatile sig_atomic_t dns_alarm_fired;

static void dns_alarm_handler(int signo)
{
    (void)signo;
    dns_alarm_fired = 1;
    siglongjmp(dns_jump, 1);
}

static long long monotonic_us(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;

    return (long long)ts.tv_sec * 1000000LL + ts.tv_nsec / 1000LL;
}

static void sleep_seconds(double seconds)
{
    struct timespec req;

    if (seconds <= 0.0)
        return;

    req.tv_sec = (time_t)seconds;
    req.tv_nsec = (long)((seconds - (double)req.tv_sec) * 1000000000.0);
    if (req.tv_nsec < 0)
        req.tv_nsec = 0;

    while (nanosleep(&req, &req) != 0 && errno == EINTR)
        ;
}

static int resolve_with_timeout(const char *host, struct addrinfo **result)
{
    struct addrinfo hints;
    void (*old_handler)(int);
    int rc;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    *result = NULL;
    dns_alarm_fired = 0;
    old_handler = signal(SIGALRM, dns_alarm_handler);

    if (sigsetjmp(dns_jump, 1) != 0) {
        alarm(0);
        signal(SIGALRM, old_handler);
        return EAI_AGAIN;
    }

    alarm(3);
    rc = getaddrinfo(host, "80", &hints, result);
    alarm(0);
    signal(SIGALRM, old_handler);

    return rc;
}

static int connect_with_timeout(const struct sockaddr *address,
                                socklen_t address_length)
{
    int fd;
    int flags;
    int error_value;
    socklen_t error_length;
    fd_set write_set;
    struct timeval timeout;

    fd = socket(address->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        return -1;
    }

    if (connect(fd, address, address_length) == 0) {
        (void)fcntl(fd, F_SETFL, flags);
        return fd;
    }

    if (errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    FD_ZERO(&write_set);
    FD_SET(fd, &write_set);
    timeout.tv_sec = CONNECT_TIMEOUT_SECONDS;
    timeout.tv_usec = 0;

    if (select(fd + 1, NULL, &write_set, NULL, &timeout) <= 0) {
        close(fd);
        return -1;
    }

    error_length = sizeof(error_value);
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR,
                   &error_value, &error_length) != 0 ||
        error_value != 0) {
        close(fd);
        return -1;
    }

    (void)fcntl(fd, F_SETFL, flags);
    return fd;
}

static int http_request(const char *host, int *status_code, long long *latency_us)
{
    struct addrinfo *results;
    struct addrinfo *item;
    char request[256];
    char response[1024];
    int fd;
    int received;
    int success = 0;
    int parsed_status = 0;
    struct timeval timeout;
    long long start;
    long long finish;

    *status_code = 0;
    *latency_us = 0;

    if (resolve_with_timeout(host, &results) != 0)
        return -1;

    snprintf(request, sizeof(request),
             "GET / HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n"
             "User-Agent: openwrt-latency-task/1.0\r\n\r\n", host);

    for (item = results; item != NULL; item = item->ai_next) {
        fd = connect_with_timeout(item->ai_addr, item->ai_addrlen);
        if (fd < 0)
            continue;

        timeout.tv_sec = IO_TIMEOUT_SECONDS;
        timeout.tv_usec = 0;
        (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO,
                         &timeout, sizeof(timeout));
        (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO,
                         &timeout, sizeof(timeout));

        start = monotonic_us();

        if (send(fd, request, strlen(request), 0) >= 0) {
            received = (int)recv(fd, response, sizeof(response) - 1, 0);
            finish = monotonic_us();

            if (received > 0) {
                response[received] = '\0';
                if (sscanf(response, "HTTP/%*s %d", &parsed_status) == 1) {
                    *status_code = parsed_status;
                    success = 1;
                } else {
                    success = 1;
                }
                *latency_us = finish - start;
            }
        }

        close(fd);
        if (success)
            break;
    }

    freeaddrinfo(results);
    return success ? 0 : -1;
}

static void send_internal_telemetry(int iteration, unsigned long checksum)
{
    const char *targets[] = {"172.50.0.1", "172.50.0.2"};
    int fd;
    size_t i;
    struct sockaddr_in destination;
    char payload[128];

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    snprintf(payload, sizeof(payload),
             "telemetry iteration=%d checksum=%lu seed=060324fa65cd",
             iteration, checksum);

    for (i = 0; i < sizeof(targets) / sizeof(targets[0]); ++i) {
        memset(&destination, 0, sizeof(destination));
        destination.sin_family = AF_INET;
        destination.sin_port = htons(9999);

        if (inet_pton(AF_INET, targets[i], &destination.sin_addr) == 1) {
            (void)sendto(fd, payload, strlen(payload), 0,
                         (struct sockaddr *)&destination,
                         sizeof(destination));
        }
    }

    close(fd);
}

static void probe_internal_tcp(void)
{
    struct sockaddr_in destination;
    int fd;

    memset(&destination, 0, sizeof(destination));
    destination.sin_family = AF_INET;
    destination.sin_port = htons(80);

    if (inet_pton(AF_INET, "192.168.1.1", &destination.sin_addr) != 1)
        return;

    fd = connect_with_timeout((struct sockaddr *)&destination,
                              sizeof(destination));
    if (fd >= 0)
        close(fd);
}

static unsigned long read_and_checksum(const char *path)
{
    FILE *file;
    unsigned char buffer[256];
    size_t count;
    unsigned long checksum = 2166136261UL;
    size_t i;

    file = fopen(path, "rb");
    if (file == NULL)
        return 0;

    while ((count = fread(buffer, 1, sizeof(buffer), file)) != 0) {
        for (i = 0; i < count; ++i) {
            checksum ^= (unsigned long)buffer[i];
            checksum *= 16777619UL;
        }
    }

    fclose(file);
    return checksum;
}

static void rotate_log_if_needed(const char *log_path, const char *old_path)
{
    (void)unlink(old_path);
    (void)rename(log_path, old_path);
}

int main(void)
{
    const char *log_path = "/tmp/iot_latency.log";
    const char *old_log_path = "/tmp/iot_latency.log.1";
    const char *readings_path = "/tmp/iot_readings.dat";
    const char *state_path = "/tmp/iot_state.dat";
    const char *hosts[] = {"www.google.com", "www.bing.com", "example.com"};
    FILE *log_file;
    FILE *readings_file;
    FILE *state_file;
    long long total_latency_us = 0;
    long long minimum_latency_us = 0;
    long long maximum_latency_us = 0;
    unsigned long successful_requests = 0;
    int iteration;
    long long program_start;
    long long next_target;
    char readback[128];
    size_t read_count;

    log_file = fopen(log_path, "w");
    readings_file = fopen(readings_path, "w");
    state_file = fopen(state_path, "w");

    if (log_file != NULL)
        fclose(log_file);
    if (readings_file != NULL)
        fclose(readings_file);
    if (state_file != NULL)
        fclose(state_file);

    program_start = monotonic_us();

    for (iteration = 0; iteration < RUN_SECONDS / INTERVAL_SECONDS;
         ++iteration) {
        size_t host_index;
        unsigned long checksum;
        long long now;

        if (iteration != 0 && iteration % 4 == 0)
            rotate_log_if_needed(log_path, old_log_path);

        send_internal_telemetry(iteration, read_and_checksum(readings_path));
        probe_internal_tcp();

        log_file = fopen(log_path, "a");
        readings_file = fopen(readings_path, "a");
        state_file = fopen(state_path, "w");

        if (log_file != NULL) {
            fprintf(log_file, "iteration=%d start_us=%lld\n",
                    iteration, monotonic_us());
            fclose(log_file);
        }

        for (host_index = 0;
             host_index < sizeof(hosts) / sizeof(hosts[0]);
             ++host_index) {
            int status;
            long long latency;
            int result;

            result = http_request(hosts[host_index], &status, &latency);

            if (result == 0) {
                ++successful_requests;
                total_latency_us += latency;

                if (minimum_latency_us == 0 ||
                    latency < minimum_latency_us)
                    minimum_latency_us = latency;
                if (latency > maximum_latency_us)
                    maximum_latency_us = latency;
            }

            if (readings_file != NULL) {
                fprintf(readings_file,
                        "iteration=%d host=%s result=%d status=%d latency_us=%lld\n",
                        iteration, hosts[host_index], result, status, latency);
            }

            if (log_file == NULL)
                log_file = fopen(log_path, "a");

            if (log_file != NULL) {
                fprintf(log_file,
                        "host=%s result=%d status=%d latency_us=%lld\n",
                        hosts[host_index], result, status, latency);
                fclose(log_file);
                log_file = NULL;
            }
        }

        if (readings_file != NULL)
            fclose(readings_file);

        checksum = read_and_checksum(readings_path);

        if (state_file != NULL) {
            fprintf(state_file,
                    "iteration=%d successful=%lu total_latency_us=%lld "
                    "checksum=%lu\n",
                    iteration, successful_requests, total_latency_us, checksum);
            fclose(state_file);
        }

        readings_file = fopen(readings_path, "rb");
        if (readings_file != NULL) {
            read_count = fread(readback, 1, sizeof(readback) - 1, readings_file);
            readback[read_count] = '\0';
            fclose(readings_file);

            checksum = 2166136261UL;
            for (read_count = 0; readback[read_count] != '\0'; ++read_count) {
                checksum ^= (unsigned long)(unsigned char)readback[read_count];
                checksum *= 16777619UL;
            }
        }

        now = monotonic_us();
        next_target = program_start +
                      (long long)(iteration + 1) *
                      INTERVAL_SECONDS * 1000000LL;

        if (now < next_target)
            sleep_seconds((double)(next_target - now) / 1000000.0);
    }

    log_file = fopen(log_path, "a");
    if (log_file != NULL) {
        fprintf(log_file,
                "complete successful=%lu average_us=%lld min_us=%lld max_us=%lld\n",
                successful_requests,
                successful_requests ?
                    total_latency_us / (long long)successful_requests : 0,
                minimum_latency_us, maximum_latency_us);
        fclose(log_file);
    }

    return 0;
}
