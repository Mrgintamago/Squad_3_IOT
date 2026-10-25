#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <netinet/in.h>

#define RUN_SECONDS 120
#define UDP_PORT 9000
#define HTTP_PORT 80

static volatile sig_atomic_t dns_timed_out = 0;

static void alarm_handler(int sig)
{
    (void)sig;
    dns_timed_out = 1;
}

static long elapsed_seconds(const struct timespec *start)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (long)(now.tv_sec - start->tv_sec);
}

static int wait_fd(int fd, int write_ready, int seconds)
{
    fd_set set;
    struct timeval tv;

    FD_ZERO(&set);
    FD_SET(fd, &set);
    tv.tv_sec = seconds;
    tv.tv_usec = 0;

    if (select(fd + 1,
               write_ready ? NULL : &set,
               write_ready ? &set : NULL,
               NULL, &tv) > 0)
        return 1;

    return 0;
}

static unsigned long checksum_bytes(const unsigned char *data, size_t len)
{
    unsigned long value = 2166136261UL;
    size_t i;

    for (i = 0; i < len; ++i) {
        value ^= data[i];
        value *= 16777619UL;
        value ^= value >> 13;
    }

    return value;
}

static void cpu_work(unsigned long sequence)
{
    char text[128];
    unsigned long sum = 0;
    unsigned long checksum;
    char *p;
    long parsed;
    int i;

    snprintf(text, sizeof(text), "sequence=%lu temperature=%lu voltage=%lu",
             sequence, (sequence * 7UL) % 100UL,
             3000UL + (sequence % 100UL));

    checksum = checksum_bytes((const unsigned char *)text, strlen(text));

    p = strstr(text, "temperature=");
    if (p != NULL) {
        parsed = strtol(p + 12, NULL, 10);
        if (parsed > 0)
            sum += (unsigned long)parsed;
    }

    for (i = 0; i < 2500; ++i)
        sum = (sum * 33UL) ^ (checksum + (unsigned long)i);

    (void)sum;
}

static void write_log(const char *message)
{
    int fd;
    ssize_t unused;

    fd = open("/tmp/iot_task.log", O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (fd < 0)
        return;

    unused = write(fd, message, strlen(message));
    (void)unused;
    close(fd);
}

static void update_files(unsigned long sequence, unsigned long missed)
{
    int fd;
    char line[192];
    ssize_t n;
    char readback[256];

    snprintf(line, sizeof(line),
             "sequence=%lu missed_replies=%lu time=%ld\n",
             sequence, missed, (long)time(NULL));

    fd = open("/tmp/iot_task.readings", O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (fd >= 0) {
        n = write(fd, line, strlen(line));
        (void)n;
        close(fd);
    }

    fd = open("/tmp/iot_task.state", O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd >= 0) {
        n = write(fd, line, strlen(line));
        (void)n;
        close(fd);
    }

    fd = open("/tmp/iot_task.readings", O_RDONLY);
    if (fd >= 0) {
        n = read(fd, readback, sizeof(readback) - 1);
        if (n > 0) {
            readback[n] = '\0';
            (void)checksum_bytes((const unsigned char *)readback, (size_t)n);
        }
        close(fd);
    }
}

static void rotate_logs(void)
{
    unlink("/tmp/iot_task.log.1");
    rename("/tmp/iot_task.log", "/tmp/iot_task.log.1");
}

static void send_udp_heartbeats(int fd, unsigned long sequence,
                                unsigned long *missed)
{
    static const char *addresses[] = {
        "172.50.0.1",
        "172.50.0.2",
        "192.168.1.1"
    };
    char payload[128];
    int i;

    snprintf(payload, sizeof(payload),
             "heartbeat sequence=%lu time=%ld\n",
             sequence, (long)time(NULL));

    for (i = 0; i < 3; ++i) {
        struct sockaddr_in destination;
        char response[128];
        ssize_t sent;
        ssize_t received;

        memset(&destination, 0, sizeof(destination));
        destination.sin_family = AF_INET;
        destination.sin_port = htons(UDP_PORT);

        if (inet_pton(AF_INET, addresses[i], &destination.sin_addr) != 1) {
            ++(*missed);
            continue;
        }

        sent = sendto(fd, payload, strlen(payload), 0,
                      (struct sockaddr *)&destination,
                      sizeof(destination));

        if (sent < 0) {
            ++(*missed);
            continue;
        }

        if (!wait_fd(fd, 0, 1)) {
            ++(*missed);
            continue;
        }

        received = recvfrom(fd, response, sizeof(response), MSG_DONTWAIT,
                            NULL, NULL);
        if (received <= 0)
            ++(*missed);
    }
}

static void internal_tcp_attempt(void)
{
    int fd;
    int flags;
    int error;
    socklen_t error_length;
    struct sockaddr_in address;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        return;
    }

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(HTTP_PORT);

    if (inet_pton(AF_INET, "192.168.1.1", &address.sin_addr) != 1) {
        close(fd);
        return;
    }

    if (connect(fd, (struct sockaddr *)&address, sizeof(address)) < 0 &&
        errno != EINPROGRESS) {
        close(fd);
        return;
    }

    if (wait_fd(fd, 1, 1)) {
        error = 0;
        error_length = sizeof(error);
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &error_length);
    }

    close(fd);
}

static struct addrinfo *resolve_host(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *result = NULL;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    dns_timed_out = 0;
    alarm(4);
    if (getaddrinfo(host, "80", &hints, &result) != 0)
        result = NULL;
    alarm(0);

    if (dns_timed_out && result != NULL) {
        freeaddrinfo(result);
        result = NULL;
    }

    return result;
}

static void external_http_request(const char *host)
{
    struct addrinfo *results;
    struct addrinfo *entry;
    int fd = -1;
    int flags;
    char request[256];
    char response[512];
    size_t sent_total = 0;
    ssize_t n;

    results = resolve_host(host);
    if (results == NULL)
        return;

    for (entry = results; entry != NULL; entry = entry->ai_next) {
        int error;
        socklen_t error_length;

        fd = socket(entry->ai_family, entry->ai_socktype, entry->ai_protocol);
        if (fd < 0)
            continue;

        flags = fcntl(fd, F_GETFL, 0);
        if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
            close(fd);
            fd = -1;
            continue;
        }

        if (connect(fd, entry->ai_addr, entry->ai_addrlen) < 0 &&
            errno != EINPROGRESS) {
            close(fd);
            fd = -1;
            continue;
        }

        if (!wait_fd(fd, 1, 2)) {
            close(fd);
            fd = -1;
            continue;
        }

        error = 0;
        error_length = sizeof(error);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &error_length) < 0 ||
            error != 0) {
            close(fd);
            fd = -1;
            continue;
        }

        break;
    }

    if (fd < 0) {
        freeaddrinfo(results);
        return;
    }

    snprintf(request, sizeof(request),
             "GET / HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n",
             host);

    while (sent_total < strlen(request)) {
        if (!wait_fd(fd, 1, 1))
            break;

        n = send(fd, request + sent_total,
                 strlen(request) - sent_total, MSG_NOSIGNAL);
        if (n <= 0)
            break;

        sent_total += (size_t)n;
    }

    if (wait_fd(fd, 0, 2)) {
        n = recv(fd, response, sizeof(response) - 1, MSG_DONTWAIT);
        if (n > 0) {
            response[n] = '\0';
            (void)checksum_bytes((const unsigned char *)response, (size_t)n);
        }
    }

    close(fd);
    freeaddrinfo(results);
}

int main(void)
{
    struct sigaction action;
    struct timespec start;
    struct timespec pause_time;
    int udp_fd;
    unsigned long sequence = 0;
    unsigned long missed = 0;
    long last_rotation = 0;
    long last_external = -20;

    memset(&action, 0, sizeof(action));
    action.sa_handler = alarm_handler;
    sigemptyset(&action.sa_mask);
    sigaction(SIGALRM, &action, NULL);

    udp_fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (udp_fd >= 0) {
        int flags = fcntl(udp_fd, F_GETFL, 0);
        if (flags >= 0)
            fcntl(udp_fd, F_SETFL, flags | O_NONBLOCK);
    }

    clock_gettime(CLOCK_MONOTONIC, &start);

    while (elapsed_seconds(&start) < RUN_SECONDS) {
        char log_line[192];
        long elapsed = elapsed_seconds(&start);

        ++sequence;
        cpu_work(sequence);

        if (udp_fd >= 0)
            send_udp_heartbeats(udp_fd, sequence, &missed);
        else
            missed += 3;

        if (sequence % 3 == 1)
            internal_tcp_attempt();

        if (elapsed - last_external >= 20) {
            external_http_request("www.google.com");
            external_http_request("www.bing.com");
            external_http_request("example.com");
            last_external = elapsed;
        }

        snprintf(log_line, sizeof(log_line),
                 "heartbeat=%lu missed=%lu elapsed=%ld\n",
                 sequence, missed, elapsed);
        write_log(log_line);
        update_files(sequence, missed);

        if (elapsed - last_rotation >= 40 && elapsed > 0) {
            rotate_logs();
            last_rotation = elapsed;
        }

        pause_time.tv_sec = 5;
        pause_time.tv_nsec = 0;
        while (nanosleep(&pause_time, &pause_time) < 0 && errno == EINTR)
            ;

        if (elapsed_seconds(&start) >= RUN_SECONDS)
            break;
    }

    if (udp_fd >= 0)
        close(udp_fd);

    return 0;
}
