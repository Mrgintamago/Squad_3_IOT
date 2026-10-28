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

static sigjmp_buf dns_jump;
static volatile sig_atomic_t dns_timeout_active = 0;

static void dns_alarm_handler(int signo)
{
    (void)signo;
    if (dns_timeout_active)
        siglongjmp(dns_jump, 1);
}

static void sleep_seconds(long seconds)
{
    struct timespec ts;
    ts.tv_sec = seconds;
    ts.tv_nsec = 0;

    while (nanosleep(&ts, &ts) < 0 && errno == EINTR)
        ;
}

static int wait_fd(int fd, int write_ready, int seconds)
{
    fd_set set;
    struct timeval tv;

    FD_ZERO(&set);
    FD_SET(fd, &set);
    tv.tv_sec = seconds;
    tv.tv_usec = 0;

    if (write_ready)
        return select(fd + 1, NULL, &set, NULL, &tv);
    return select(fd + 1, &set, NULL, NULL, &tv);
}

static int set_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static void send_internal_telemetry(unsigned iteration)
{
    static const char *addresses[] = {
        "172.50.0.1",
        "172.50.0.2",
        "192.168.1.1"
    };
    char message[128];
    unsigned i;

    snprintf(message, sizeof(message),
             "telemetry iteration=%u time=%ld\n",
             iteration, (long)time(NULL));

    for (i = 0; i < sizeof(addresses) / sizeof(addresses[0]); ++i) {
        int fd;
        struct sockaddr_in addr;

        fd = socket(AF_INET, SOCK_DGRAM, 0);
        if (fd < 0)
            continue;

        (void)set_nonblocking(fd);
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_port = htons(9999);

        if (inet_pton(AF_INET, addresses[i], &addr.sin_addr) == 1)
            (void)sendto(fd, message, strlen(message), MSG_DONTWAIT,
                         (struct sockaddr *)&addr, sizeof(addr));

        close(fd);
    }
}

static void try_internal_tcp(unsigned iteration)
{
    static const char *addresses[] = {
        "172.50.0.1",
        "172.50.0.2",
        "192.168.1.1"
    };
    struct sockaddr_in addr;
    int fd;
    int result;
    int error_value;
    socklen_t error_length;
    unsigned index = iteration % 3;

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

    if (inet_pton(AF_INET, addresses[index], &addr.sin_addr) != 1) {
        close(fd);
        return;
    }

    result = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
    if (result < 0 && errno != EINPROGRESS) {
        close(fd);
        return;
    }

    if (result < 0) {
        if (wait_fd(fd, 1, 1) <= 0) {
            close(fd);
            return;
        }

        error_length = sizeof(error_value);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR,
                       &error_value, &error_length) < 0 ||
            error_value != 0) {
            close(fd);
            return;
        }
    }

    close(fd);
}

static int resolve_ipv4_with_timeout(const char *hostname,
                                     struct sockaddr_in *result)
{
    struct addrinfo hints;
    struct addrinfo *list = NULL;
    struct addrinfo *item;
    struct sigaction old_action;
    struct sigaction action;
    int rc = EAI_FAIL;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    memset(&action, 0, sizeof(action));
    action.sa_handler = dns_alarm_handler;
    sigemptyset(&action.sa_mask);

    if (sigaction(SIGALRM, &action, &old_action) < 0)
        return EAI_FAIL;

    dns_timeout_active = 1;

    if (sigsetjmp(dns_jump, 1) == 0) {
        alarm(3);
        rc = getaddrinfo(hostname, "80", &hints, &list);
        alarm(0);
    } else {
        alarm(0);
        rc = EAI_AGAIN;
    }

    dns_timeout_active = 0;
    (void)sigaction(SIGALRM, &old_action, NULL);

    if (rc != 0 || list == NULL)
        return rc;

    for (item = list; item != NULL; item = item->ai_next) {
        if (item->ai_family == AF_INET &&
            item->ai_addrlen >= sizeof(struct sockaddr_in)) {
            memcpy(result, item->ai_addr, sizeof(struct sockaddr_in));
            freeaddrinfo(list);
            return 0;
        }
    }

    freeaddrinfo(list);
    return EAI_FAIL;
}

static void contact_external_host(const char *hostname)
{
    struct sockaddr_in addr;
    int fd;
    int result;
    const char request_template[] =
        "GET / HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n";
    char request[256];
    char response[256];

    if (resolve_ipv4_with_timeout(hostname, &addr) != 0)
        return;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return;

    if (set_nonblocking(fd) < 0) {
        close(fd);
        return;
    }

    result = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
    if (result < 0 && errno != EINPROGRESS) {
        close(fd);
        return;
    }

    if (result < 0) {
        if (wait_fd(fd, 1, 2) <= 0) {
            close(fd);
            return;
        }
    }

    snprintf(request, sizeof(request), request_template, hostname);
    (void)send(fd, request, strlen(request), MSG_DONTWAIT);

    if (wait_fd(fd, 0, 2) > 0)
        (void)recv(fd, response, sizeof(response), MSG_DONTWAIT);

    close(fd);
}

static uint32_t checksum_buffer(const unsigned char *data, size_t length)
{
    uint32_t checksum = 2166136261u;
    size_t i;

    for (i = 0; i < length; ++i) {
        checksum ^= data[i];
        checksum *= 16777619u;
    }

    return checksum;
}

static void update_files(unsigned iteration,
                         const char *log_path,
                         const char *readings_path,
                         const char *state_path)
{
    FILE *file;
    char line[256];
    unsigned long sum = 0;
    unsigned long count = 0;
    unsigned long value;
    unsigned char read_buffer[256];
    size_t bytes_read;
    uint32_t checksum;

    file = fopen(log_path, "a");
    if (file != NULL) {
        fprintf(file, "iteration=%u timestamp=%ld status=ok\n",
                iteration, (long)time(NULL));
        fclose(file);
    }

    file = fopen(readings_path, "a");
    if (file != NULL) {
        value = (unsigned long)((iteration * 37u + 11u) % 1000u);
        fprintf(file, "%lu\n", value);
        fclose(file);
    }

    file = fopen(readings_path, "r");
    if (file != NULL) {
        while (fgets(line, sizeof(line), file) != NULL) {
            char *endptr;
            value = strtoul(line, &endptr, 10);
            if (endptr != line) {
                sum += value;
                ++count;
            }
        }
        fclose(file);
    }

    file = fopen(log_path, "rb");
    if (file != NULL) {
        bytes_read = fread(read_buffer, 1, sizeof(read_buffer), file);
        checksum = checksum_buffer(read_buffer, bytes_read);
        fclose(file);
    } else {
        checksum = 0;
    }

    file = fopen(state_path, "w");
    if (file != NULL) {
        fprintf(file, "iteration=%u\n", iteration);
        fprintf(file, "reading_count=%lu\n", count);
        fprintf(file, "reading_sum=%lu\n", sum);
        fprintf(file, "log_checksum=%08x\n", checksum);
        fclose(file);
    }
}

static void rotate_files(unsigned iteration,
                         const char *log_path,
                         const char *old_log_path,
                         const char *readings_path)
{
    if (iteration != 0 && iteration % 30 == 0) {
        (void)unlink(old_log_path);
        (void)rename(log_path, old_log_path);
    }

    if (iteration != 0 && iteration % 60 == 0)
        (void)unlink(readings_path);
}

int main(void)
{
    const char *log_path = "/tmp/iot_task_eba3dabdc942.log";
    const char *old_log_path = "/tmp/iot_task_eba3dabdc942.log.old";
    const char *readings_path = "/tmp/iot_task_eba3dabdc942.readings";
    const char *state_path = "/tmp/iot_task_eba3dabdc942.state";
    const char *external_hosts[] = {
        "www.google.com",
        "www.bing.com",
        "example.com"
    };
    struct timespec start;
    struct timespec now;
    unsigned iteration = 0;
    unsigned host_index;

    (void)unlink(old_log_path);

    if (clock_gettime(CLOCK_MONOTONIC, &start) < 0)
        return 0;

    while (1) {
        time_t elapsed;

        if (clock_gettime(CLOCK_MONOTONIC, &now) < 0)
            break;

        elapsed = now.tv_sec - start.tv_sec;
        if (elapsed >= 120)
            break;

        update_files(iteration, log_path, readings_path, state_path);
        send_internal_telemetry(iteration);
        try_internal_tcp(iteration);

        if (iteration % 10 == 0) {
            host_index = (iteration / 10) % 3;
            contact_external_host(external_hosts[host_index]);
        }

        rotate_files(iteration, log_path, old_log_path, readings_path);
        ++iteration;
        sleep_seconds(1);
    }

    return 0;
}
