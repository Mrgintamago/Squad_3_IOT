#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <setjmp.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <netinet/in.h>

#define LOG_FILE "/tmp/iot_task.log"
#define READINGS_FILE "/tmp/iot_readings.dat"
#define STATE_FILE "/tmp/iot_state.dat"
#define ROTATED_FILE "/tmp/iot_task.log.old"

static sigjmp_buf dns_jump;

static void dns_alarm_handler(int signo)
{
    (void)signo;
    siglongjmp(dns_jump, 1);
}

static int set_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static int wait_fd(int fd, int writable, int seconds)
{
    fd_set set;
    struct timeval tv;

    FD_ZERO(&set);
    FD_SET(fd, &set);
    tv.tv_sec = seconds;
    tv.tv_usec = 0;

    if (select(fd + 1, writable ? NULL : &set,
               writable ? &set : NULL, NULL, &tv) <= 0)
        return -1;

    return 0;
}

static int connect_timeout(const struct sockaddr *addr, socklen_t length,
                           int seconds)
{
    int fd;
    int result;
    socklen_t result_length;

    fd = socket(addr->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    if (set_nonblocking(fd) < 0) {
        close(fd);
        return -1;
    }

    result = connect(fd, addr, length);
    if (result < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (result < 0) {
        if (wait_fd(fd, 1, seconds) < 0) {
            close(fd);
            return -1;
        }

        result = 0;
        result_length = sizeof(result);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR,
                       &result, &result_length) < 0 ||
            result != 0) {
            close(fd);
            return -1;
        }
    }

    return fd;
}

static struct addrinfo *resolve_with_timeout(const char *host,
                                             const char *service,
                                             int *status)
{
    struct addrinfo hints;
    struct addrinfo *result = NULL;
    struct sigaction action;
    struct sigaction old_action;

    memset(&hints, 0, sizeof(hints));
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_family = AF_UNSPEC;

    memset(&action, 0, sizeof(action));
    action.sa_handler = dns_alarm_handler;
    sigemptyset(&action.sa_mask);

    if (sigaction(SIGALRM, &action, &old_action) < 0) {
        *status = EAI_SYSTEM;
        return NULL;
    }

    if (sigsetjmp(dns_jump, 1) != 0) {
        alarm(0);
        sigaction(SIGALRM, &old_action, NULL);
        *status = EAI_AGAIN;
        return NULL;
    }

    alarm(3);
    *status = getaddrinfo(host, service, &hints, &result);
    alarm(0);
    sigaction(SIGALRM, &old_action, NULL);
    return result;
}

static void send_udp_telemetry(const char *address, unsigned short port,
                               const char *message)
{
    int fd;
    struct sockaddr_in target;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&target, 0, sizeof(target));
    target.sin_family = AF_INET;
    target.sin_port = htons(port);

    if (inet_pton(AF_INET, address, &target.sin_addr) == 1)
        (void)sendto(fd, message, strlen(message), 0,
                     (struct sockaddr *)&target, sizeof(target));

    close(fd);
}

static void contact_internal_tcp(const char *address, unsigned short port,
                                 const char *message)
{
    int fd;
    struct sockaddr_in target;
    size_t sent = 0;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return;

    if (set_nonblocking(fd) < 0) {
        close(fd);
        return;
    }

    memset(&target, 0, sizeof(target));
    target.sin_family = AF_INET;
    target.sin_port = htons(port);

    if (inet_pton(AF_INET, address, &target.sin_addr) != 1) {
        close(fd);
        return;
    }

    if (connect((int)fd, (struct sockaddr *)&target, sizeof(target)) < 0 &&
        errno != EINPROGRESS) {
        close(fd);
        return;
    }

    if (wait_fd(fd, 1, 2) == 0) {
        while (sent < strlen(message)) {
            ssize_t n = send(fd, message + sent, strlen(message) - sent, 0);
            if (n > 0) {
                sent += (size_t)n;
            } else if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
                if (wait_fd(fd, 1, 1) < 0)
                    break;
            } else {
                break;
            }
        }
    }

    close(fd);
}

static void contact_external_http(const char *host, const char *path)
{
    struct addrinfo *addresses;
    struct addrinfo *current;
    int status;
    int fd = -1;
    char request[256];
    char buffer[512];

    addresses = resolve_with_timeout(host, "80", &status);
    if (addresses == NULL)
        return;

    for (current = addresses; current != NULL; current = current->ai_next) {
        fd = connect_timeout(current->ai_addr, current->ai_addrlen, 2);
        if (fd >= 0)
            break;
    }

    if (fd >= 0) {
        int length;
        size_t sent = 0;

        length = snprintf(request, sizeof(request),
                          "GET %s HTTP/1.0\r\nHost: %s\r\n"
                          "Connection: close\r\n\r\n", path, host);

        while (sent < (size_t)length) {
            ssize_t n;

            if (wait_fd(fd, 1, 2) < 0)
                break;

            n = send(fd, request + sent, (size_t)length - sent, 0);
            if (n > 0)
                sent += (size_t)n;
            else if (n < 0 && errno == EINTR)
                continue;
            else
                break;
        }

        if (sent == (size_t)length && wait_fd(fd, 0, 2) == 0)
            (void)recv(fd, buffer, sizeof(buffer), 0);

        close(fd);
    }

    freeaddrinfo(addresses);
}

static uint32_t next_random(uint32_t *state)
{
    *state = (*state * 1664525U) + 1013904223U;
    return *state;
}

static unsigned compute_checksum(const char *text)
{
    unsigned checksum = 0;
    const unsigned char *p = (const unsigned char *)text;

    while (*p != '\0') {
        checksum = ((checksum << 5) - checksum) ^ *p;
        ++p;
    }

    return checksum;
}

static void process_sensor_data(int iteration, uint32_t *random_state,
                                double *temperature, double *humidity,
                                double *average_temperature)
{
    char record[128];
    double parsed_temperature;
    double parsed_humidity;
    unsigned checksum;
    static double total_temperature;
    static unsigned samples;

    *temperature = 18.0 +
                   (double)(next_random(random_state) % 1400U) / 100.0;
    *humidity = 35.0 +
                (double)(next_random(random_state) % 5000U) / 100.0;

    snprintf(record, sizeof(record), "T=%.2f,H=%.2f,I=%d",
             *temperature, *humidity, iteration);

    parsed_temperature = 0.0;
    parsed_humidity = 0.0;
    (void)sscanf(record, "T=%lf,H=%lf", &parsed_temperature,
                 &parsed_humidity);

    checksum = compute_checksum(record);
    checksum ^= (unsigned)(parsed_temperature * 100.0);
    checksum ^= (unsigned)(parsed_humidity * 100.0);

    total_temperature += parsed_temperature;
    ++samples;
    *average_temperature = total_temperature / (double)samples;

    if (checksum == 0xffffffffU)
        *average_temperature += 0.0;
}

static void append_and_read_files(int iteration, double temperature,
                                  double humidity, double average)
{
    FILE *log_file;
    FILE *readings_file;
    FILE *state_file;
    FILE *read_file;
    char line[256];

    log_file = fopen(LOG_FILE, "a");
    if (log_file != NULL) {
        fprintf(log_file,
                "iteration=%d temperature=%.2f humidity=%.2f average=%.2f\n",
                iteration, temperature, humidity, average);
        fflush(log_file);
        fclose(log_file);
    }

    readings_file = fopen(READINGS_FILE, "a");
    if (readings_file != NULL) {
        fprintf(readings_file, "%.2f %.2f\n", temperature, humidity);
        fclose(readings_file);
    }

    state_file = fopen(STATE_FILE, "w");
    if (state_file != NULL) {
        fprintf(state_file, "last_iteration=%d\n", iteration);
        fprintf(state_file, "last_temperature=%.2f\n", temperature);
        fprintf(state_file, "last_humidity=%.2f\n", humidity);
        fclose(state_file);
    }

    read_file = fopen(LOG_FILE, "r");
    if (read_file != NULL) {
        while (fgets(line, sizeof(line), read_file) != NULL) {
            size_t length = strlen(line);
            if (length > 0 && line[length - 1] == '\n')
                line[length - 1] = '\0';
        }
        fclose(read_file);
    }
}

static double elapsed_seconds(const struct timespec *start)
{
    struct timespec now;
    double seconds;

    if (clock_gettime(CLOCK_MONOTONIC, &now) < 0)
        return 120.0;

    seconds = (double)(now.tv_sec - start->tv_sec);
    seconds += (double)(now.tv_nsec - start->tv_nsec) / 1000000000.0;
    return seconds;
}

int main(void)
{
    struct timespec start;
    uint32_t random_state = 0x2ede4ccaU;
    int iteration = 0;
    int tcp_done = 0;
    int external_done = 0;

    if (clock_gettime(CLOCK_MONOTONIC, &start) < 0)
        return 0;

    while (elapsed_seconds(&start) < 120.0) {
        char telemetry[192];
        double temperature;
        double humidity;
        double average_temperature;

        ++iteration;
        process_sensor_data(iteration, &random_state, &temperature,
                            &humidity, &average_temperature);

        snprintf(telemetry, sizeof(telemetry),
                 "device=simulated-iot iteration=%d temperature=%.2f "
                 "humidity=%.2f average=%.2f\n",
                 iteration, temperature, humidity, average_temperature);

        send_udp_telemetry("172.50.0.1", 9000, telemetry);
        send_udp_telemetry("192.168.1.1", 9000, telemetry);

        if (!tcp_done) {
            contact_internal_tcp("172.50.0.2", 80, telemetry);
            tcp_done = 1;
        }

        if (!external_done) {
            contact_external_http("www.google.com", "/");
            contact_external_http("www.bing.com", "/");
            contact_external_http("example.com", "/");
            external_done = 1;
        }

        append_and_read_files(iteration, temperature, humidity,
                              average_temperature);

        if (iteration % 6 == 0) {
            (void)unlink(ROTATED_FILE);
            (void)rename(LOG_FILE, ROTATED_FILE);
        }

        if (elapsed_seconds(&start) < 120.0)
            sleep(5);
    }

    (void)unlink(LOG_FILE);
    (void)unlink(READINGS_FILE);
    (void)unlink(STATE_FILE);
    (void)unlink(ROTATED_FILE);

    return 0;
}
