#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <setjmp.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <netinet/in.h>

static sigjmp_buf resolver_jump;

static void alarm_handler(int signo)
{
    (void)signo;
    siglongjmp(resolver_jump, 1);
}

static double elapsed_seconds(const struct timespec *start)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)(now.tv_sec - start->tv_sec) +
           (double)(now.tv_nsec - start->tv_nsec) / 1000000000.0;
}

static int wait_for_fd(int fd, int writable, int seconds)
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

static int set_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static int timed_resolve(const char *host, const char *service,
                         struct addrinfo **result)
{
    struct addrinfo hints;
    int rc;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    if (sigsetjmp(resolver_jump, 1) != 0) {
        alarm(0);
        *result = NULL;
        return EAI_AGAIN;
    }

    alarm(3);
    rc = getaddrinfo(host, service, &hints, result);
    alarm(0);
    return rc;
}

static void send_internal_udp(const char *ip, const char *payload)
{
    int fd;
    struct sockaddr_in addr;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(4567);

    if (inet_pton(AF_INET, ip, &addr.sin_addr) == 1)
        (void)sendto(fd, payload, strlen(payload), MSG_DONTWAIT,
                     (struct sockaddr *)&addr, sizeof(addr));

    close(fd);
}

static void try_internal_tcp(const char *ip)
{
    int fd;
    int result;
    struct sockaddr_in addr;
    socklen_t result_len = sizeof(result);

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return;

    if (set_nonblocking(fd) < 0) {
        close(fd);
        return;
    }

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(80);

    if (inet_pton(AF_INET, ip, &addr.sin_addr) != 1) {
        close(fd);
        return;
    }

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 &&
        errno != EINPROGRESS) {
        close(fd);
        return;
    }

    if (wait_for_fd(fd, 1, 2) == 0)
        (void)getsockopt(fd, SOL_SOCKET, SO_ERROR, &result, &result_len);

    close(fd);
}

static void contact_external_http(const char *host)
{
    struct addrinfo *list = NULL;
    struct addrinfo *ai;
    char request[256];

    if (timed_resolve(host, "80", &list) != 0 || list == NULL)
        return;

    snprintf(request, sizeof(request),
             "GET / HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n",
             host);

    for (ai = list; ai != NULL; ai = ai->ai_next) {
        int fd;
        int rc;
        int error = 0;
        socklen_t error_len = sizeof(error);
        ssize_t sent;
        char response[256];

        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;

        if (set_nonblocking(fd) < 0) {
            close(fd);
            continue;
        }

        rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
        if (rc < 0 && errno != EINPROGRESS) {
            close(fd);
            continue;
        }

        if (rc < 0 && wait_for_fd(fd, 1, 2) < 0) {
            close(fd);
            continue;
        }

        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &error_len) < 0 ||
            error != 0) {
            close(fd);
            continue;
        }

        if (wait_for_fd(fd, 1, 2) == 0) {
            sent = send(fd, request, strlen(request), MSG_DONTWAIT);
            (void)sent;
        }

        if (wait_for_fd(fd, 0, 2) == 0)
            (void)recv(fd, response, sizeof(response), MSG_DONTWAIT);

        close(fd);
        break;
    }

    freeaddrinfo(list);
}

static uint32_t checksum_bytes(const unsigned char *data, size_t length)
{
    uint32_t value = 2166136261u;
    size_t i;

    for (i = 0; i < length; ++i) {
        value ^= data[i];
        value *= 16777619u;
        value = (value << 5) | (value >> 27);
    }

    return value;
}

static void append_reading(const char *line)
{
    int fd = open("/tmp/iot_readings.log",
                  O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (fd >= 0) {
        (void)write(fd, line, strlen(line));
        close(fd);
    }
}

static void append_telemetry(const char *line)
{
    int fd = open("/tmp/iot_telemetry.log",
                  O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (fd >= 0) {
        (void)write(fd, line, strlen(line));
        close(fd);
    }
}

static void update_state(unsigned long iteration, int temperature,
                         int humidity, uint32_t checksum)
{
    char state[160];
    int fd;
    int length;

    length = snprintf(state, sizeof(state),
                      "iteration=%lu\ntemperature=%d\nhumidity=%d\nchecksum=%u\n",
                      iteration, temperature, humidity, checksum);

    fd = open("/tmp/iot_state.tmp", O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd >= 0) {
        (void)write(fd, state, (size_t)length);
        close(fd);
        (void)rename("/tmp/iot_state.tmp", "/tmp/iot_state");
    }
}

static void read_back_files(void)
{
    int fd;
    char buffer[256];

    fd = open("/tmp/iot_readings.log", O_RDONLY);
    if (fd >= 0) {
        (void)read(fd, buffer, sizeof(buffer));
        close(fd);
    }

    fd = open("/tmp/iot_state", O_RDONLY);
    if (fd >= 0) {
        (void)read(fd, buffer, sizeof(buffer));
        close(fd);
    }
}

static void rotate_files(void)
{
    (void)unlink("/tmp/iot_telemetry.old");
    (void)rename("/tmp/iot_telemetry.log", "/tmp/iot_telemetry.old");
    (void)unlink("/tmp/iot_telemetry.old");
    (void)unlink("/tmp/iot_readings.old");
    (void)rename("/tmp/iot_readings.log", "/tmp/iot_readings.old");
    (void)unlink("/tmp/iot_readings.old");
}

int main(void)
{
    struct sigaction action;
    struct timespec start;
    unsigned long iteration = 0;
    int temperature = 20;
    int humidity = 50;
    int sum_temperature = 0;
    int sum_humidity = 0;
    int sample_count = 0;

    memset(&action, 0, sizeof(action));
    action.sa_handler = alarm_handler;
    sigemptyset(&action.sa_mask);
    (void)sigaction(SIGALRM, &action, NULL);

    srand(0x80a4410cu);
    clock_gettime(CLOCK_MONOTONIC, &start);

    while (elapsed_seconds(&start) < 120.0) {
        char telemetry[256];
        char reading[192];
        uint32_t checksum;
        int variation;

        variation = (rand() % 5) - 2;
        temperature += variation;
        if (temperature < -20)
            temperature = -20;
        if (temperature > 60)
            temperature = 60;

        humidity += (rand() % 7) - 3;
        if (humidity < 5)
            humidity = 5;
        if (humidity > 95)
            humidity = 95;

        sum_temperature += temperature;
        sum_humidity += humidity;
        sample_count++;

        snprintf(reading, sizeof(reading),
                 "sample=%lu temperature=%d humidity=%d\n",
                 iteration, temperature, humidity);
        checksum = checksum_bytes((const unsigned char *)reading,
                                  strlen(reading));

        snprintf(telemetry, sizeof(telemetry),
                 "device=simulated-iot sample=%lu temperature=%d humidity=%d "
                 "average_temperature=%d average_humidity=%d checksum=%u\n",
                 iteration, temperature, humidity,
                 sum_temperature / sample_count,
                 sum_humidity / sample_count, checksum);

        append_reading(reading);
        append_telemetry(telemetry);
        update_state(iteration, temperature, humidity, checksum);
        read_back_files();

        send_internal_udp("172.50.0.1", telemetry);
        send_internal_udp("172.50.0.2", telemetry);
        send_internal_udp("192.168.1.1", telemetry);

        if ((iteration % 5) == 0)
            try_internal_tcp("192.168.1.1");

        if ((iteration % 10) == 0) {
            contact_external_http("www.google.com");
            contact_external_http("www.bing.com");
            contact_external_http("example.com");
        }

        if ((iteration % 20) == 19)
            rotate_files();

        iteration++;
        sleep(2);
    }

    return 0;
}
