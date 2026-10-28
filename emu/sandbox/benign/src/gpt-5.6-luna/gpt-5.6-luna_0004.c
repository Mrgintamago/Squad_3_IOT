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

#define LOG_FILE "/tmp/iot_gateway.log"
#define OLD_LOG_FILE "/tmp/iot_gateway.log.old"
#define STATE_FILE "/tmp/iot_gateway.state"

static sigjmp_buf dns_jump;
static volatile sig_atomic_t dns_active = 0;

static void dns_alarm_handler(int signo)
{
    (void)signo;
    if (dns_active)
        siglongjmp(dns_jump, 1);
}

static double elapsed_seconds(const struct timespec *start)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)(now.tv_sec - start->tv_sec) +
           (double)(now.tv_nsec - start->tv_nsec) / 1000000000.0;
}

static uint32_t next_value(uint32_t *state)
{
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static uint32_t make_statistics(int iteration, int *minimum, int *maximum)
{
    uint32_t state = 0x79867fd7u ^ (uint32_t)iteration;
    uint32_t checksum = 0;
    int min_value = 1000000;
    int max_value = -1000000;
    long total = 0;
    int i;

    for (i = 0; i < 256; ++i) {
        int value = (int)(next_value(&state) % 1000u);
        total += value;
        if (value < min_value)
            min_value = value;
        if (value > max_value)
            max_value = value;
        checksum = (checksum << 5) ^ (checksum >> 27) ^ (uint32_t)value;
    }

    *minimum = min_value;
    *maximum = max_value;
    checksum ^= (uint32_t)(total / 256);
    return checksum;
}

static void append_reading(int iteration)
{
    FILE *fp;
    FILE *rp;
    char line[256];
    int minimum, maximum;
    uint32_t checksum;
    long average;

    checksum = make_statistics(iteration, &minimum, &maximum);
    average = (long)((minimum + maximum) / 2);

    fp = fopen(LOG_FILE, "a");
    if (fp != NULL) {
        fprintf(fp,
                "iteration=%d average=%ld min=%d max=%d checksum=%08lx\n",
                iteration, average, minimum, maximum,
                (unsigned long)checksum);
        fclose(fp);
    }

    rp = fopen(LOG_FILE, "r");
    if (rp != NULL) {
        int lines = 0;
        while (lines < 8 && fgets(line, sizeof(line), rp) != NULL) {
            unsigned long parsed_checksum;
            int parsed_iteration;
            if (sscanf(line, "iteration=%d", &parsed_iteration) == 1 &&
                sscanf(line, "%*[^c]checksum=%lx", &parsed_checksum) == 1) {
                checksum ^= (uint32_t)parsed_checksum;
            }
            ++lines;
        }
        fclose(rp);
    }

    fp = fopen(STATE_FILE, "w");
    if (fp != NULL) {
        fprintf(fp, "last_iteration=%d\ncombined_checksum=%08lx\n",
                iteration, (unsigned long)checksum);
        fclose(fp);
    }

    fp = fopen(STATE_FILE, "r");
    if (fp != NULL) {
        while (fgets(line, sizeof(line), fp) != NULL) {
            (void)strlen(line);
        }
        fclose(fp);
    }
}

static void rotate_files(void)
{
    (void)unlink(OLD_LOG_FILE);
    (void)rename(LOG_FILE, OLD_LOG_FILE);
}

static void send_internal_udp(const char *address, int iteration)
{
    int fd;
    struct sockaddr_in target;
    char payload[128];
    ssize_t length;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&target, 0, sizeof(target));
    target.sin_family = AF_INET;
    target.sin_port = htons(5683);

    if (inet_pton(AF_INET, address, &target.sin_addr) != 1) {
        close(fd);
        return;
    }

    length = snprintf(payload, sizeof(payload),
                      "coap-like status iteration=%d uptime=%d\n",
                      iteration, iteration * 5);
    if (length > 0 && (size_t)length < sizeof(payload))
        (void)sendto(fd, payload, (size_t)length, 0,
                     (struct sockaddr *)&target, sizeof(target));

    close(fd);
}

static void internal_tcp_attempt(const char *address)
{
    int fd;
    int flags;
    int result;
    int socket_error = 0;
    socklen_t socket_error_length = sizeof(socket_error);
    struct sockaddr_in target;
    struct timeval timeout;
    fd_set write_set;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0)
        (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    memset(&target, 0, sizeof(target));
    target.sin_family = AF_INET;
    target.sin_port = htons(80);
    if (inet_pton(AF_INET, address, &target.sin_addr) != 1) {
        close(fd);
        return;
    }

    result = connect(fd, (struct sockaddr *)&target, sizeof(target));
    if (result < 0 && errno != EINPROGRESS) {
        close(fd);
        return;
    }

    if (result < 0) {
        FD_ZERO(&write_set);
        FD_SET(fd, &write_set);
        timeout.tv_sec = 1;
        timeout.tv_usec = 0;
        if (select(fd + 1, NULL, &write_set, NULL, &timeout) > 0)
            (void)getsockopt(fd, SOL_SOCKET, SO_ERROR,
                             &socket_error, &socket_error_length);
    }

    close(fd);
}

static int resolve_ipv4(const char *hostname, struct sockaddr_in *result)
{
    struct addrinfo hints;
    struct addrinfo *answers = NULL;
    int status;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (sigsetjmp(dns_jump, 1) != 0) {
        alarm(0);
        dns_active = 0;
        return -1;
    }

    dns_active = 1;
    alarm(4);
    status = getaddrinfo(hostname, "80", &hints, &answers);
    alarm(0);
    dns_active = 0;

    if (status != 0 || answers == NULL)
        return -1;

    memcpy(result, answers->ai_addr, sizeof(*result));
    freeaddrinfo(answers);
    return 0;
}

static void contact_http_host(const char *hostname)
{
    struct sockaddr_in target;
    int fd;
    int flags;
    int result;
    int socket_error = 0;
    socklen_t socket_error_length = sizeof(socket_error);
    fd_set write_set;
    fd_set read_set;
    struct timeval timeout;
    char request[256];
    char response[256];
    ssize_t request_length;

    if (resolve_ipv4(hostname, &target) != 0)
        return;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        return;
    }

    result = connect(fd, (struct sockaddr *)&target, sizeof(target));
    if (result < 0 && errno != EINPROGRESS) {
        close(fd);
        return;
    }

    if (result < 0) {
        FD_ZERO(&write_set);
        FD_SET(fd, &write_set);
        timeout.tv_sec = 2;
        timeout.tv_usec = 0;
        if (select(fd + 1, NULL, &write_set, NULL, &timeout) <= 0) {
            close(fd);
            return;
        }
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR,
                       &socket_error, &socket_error_length) < 0 ||
            socket_error != 0) {
            close(fd);
            return;
        }
    }

    request_length = snprintf(request, sizeof(request),
                              "GET / HTTP/1.0\r\nHost: %s\r\n"
                              "Connection: close\r\n\r\n", hostname);
    if (request_length > 0)
        (void)send(fd, request, (size_t)request_length, 0);

    FD_ZERO(&read_set);
    FD_SET(fd, &read_set);
    timeout.tv_sec = 1;
    timeout.tv_usec = 0;
    if (select(fd + 1, &read_set, NULL, NULL, &timeout) > 0)
        (void)recv(fd, response, sizeof(response), 0);

    close(fd);
}

int main(void)
{
    static const char *internal_addresses[] = {
        "172.50.0.1", "172.50.0.2", "192.168.1.1"
    };
    static const char *external_hosts[] = {
        "www.google.com", "www.bing.com", "example.com"
    };
    struct sigaction action;
    struct timespec start;
    int iteration = 0;
    int i;

    memset(&action, 0, sizeof(action));
    action.sa_handler = dns_alarm_handler;
    sigemptyset(&action.sa_mask);
    (void)sigaction(SIGALRM, &action, NULL);
    (void)signal(SIGPIPE, SIG_IGN);

    clock_gettime(CLOCK_MONOTONIC, &start);

    while (elapsed_seconds(&start) < 120.0) {
        append_reading(iteration);

        for (i = 0; i < 3; ++i)
            send_internal_udp(internal_addresses[i], iteration);

        if ((iteration % 4) == 0)
            internal_tcp_attempt("192.168.1.1");

        if ((iteration % 6) == 0) {
            for (i = 0; i < 3; ++i)
                contact_http_host(external_hosts[i]);
        }

        if (iteration != 0 && (iteration % 8) == 0)
            rotate_files();

        {
            struct timespec pause_time;
            pause_time.tv_sec = 5;
            pause_time.tv_nsec = 0;
            (void)nanosleep(&pause_time, NULL);
        }

        ++iteration;
    }

    alarm(0);
    return 0;
}
