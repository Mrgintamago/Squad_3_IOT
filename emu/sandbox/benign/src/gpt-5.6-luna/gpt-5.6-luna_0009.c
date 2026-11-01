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
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define CONFIG_FILE "/tmp/iot_task.conf"
#define CONFIG_TMP  "/tmp/iot_task.conf.tmp"
#define LOG_FILE    "/tmp/iot_task.log"
#define LOG_OLD     "/tmp/iot_task.log.1"
#define STATE_FILE  "/tmp/iot_task.state"
#define RUN_SECONDS 120

static sigjmp_buf dns_jump;
static volatile sig_atomic_t dns_active = 0;

static void dns_alarm_handler(int signo)
{
    (void)signo;
    if (dns_active)
        siglongjmp(dns_jump, 1);
}

static long long monotonic_seconds(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return (long long)time(NULL);

    return (long long)ts.tv_sec;
}

static void sleep_seconds(unsigned int seconds)
{
    struct timespec req;
    struct timespec rem;

    req.tv_sec = (time_t)seconds;
    req.tv_nsec = 0;

    while (nanosleep(&req, &rem) != 0 && errno == EINTR)
        req = rem;
}

static uint32_t checksum_bytes(const unsigned char *data, size_t length)
{
    uint32_t hash = 2166136261u;
    size_t i;

    for (i = 0; i < length; ++i) {
        hash ^= data[i];
        hash *= 16777619u;
    }

    return hash;
}

static void update_configuration(unsigned int iteration)
{
    FILE *in;
    FILE *out;
    char buffer[512];
    char contents[2048];
    size_t used = 0;
    uint32_t sum;
    int reading_count = 0;

    in = fopen(CONFIG_FILE, "r");
    if (in != NULL) {
        while (fgets(buffer, sizeof(buffer), in) != NULL) {
            size_t n = strlen(buffer);

            if (n < sizeof(contents) - used - 1) {
                memcpy(contents + used, buffer, n);
                used += n;
                contents[used] = '\0';
            }

            if (strstr(buffer, "reading=") != NULL)
                ++reading_count;
        }
        fclose(in);
    }

    if (used == 0) {
        const char *initial = "device=embedded-node\nreading=0\n";
        size_t n = strlen(initial);

        memcpy(contents, initial, n);
        used = n;
        contents[used] = '\0';
    }

    sum = checksum_bytes((const unsigned char *)contents, used);

    out = fopen(CONFIG_TMP, "w");
    if (out != NULL) {
        fprintf(out, "device=embedded-node\n");
        fprintf(out, "iteration=%u\n", iteration);
        fprintf(out, "reading=%d\n", reading_count + 1);
        fprintf(out, "checksum=%08x\n", sum);
        fflush(out);
        fclose(out);
        (void)rename(CONFIG_TMP, CONFIG_FILE);
    } else {
        (void)unlink(CONFIG_TMP);
    }

    in = fopen(CONFIG_FILE, "r");
    if (in != NULL) {
        size_t total = 0;
        while (total < sizeof(buffer) - 1 &&
               fgets(buffer + total, sizeof(buffer) - total, in) != NULL)
            total = strlen(buffer);
        fclose(in);
    }
}

static void update_files(unsigned int iteration)
{
    FILE *log;
    FILE *state;
    FILE *readback;
    char buffer[256];
    unsigned long total = 0;
    unsigned long lines = 0;

    log = fopen(LOG_FILE, "a");
    if (log != NULL) {
        fprintf(log, "iteration=%u time=%ld status=active\n",
                iteration, (long)time(NULL));
        fclose(log);
    }

    state = fopen(STATE_FILE, "w");
    if (state != NULL) {
        fprintf(state, "last_iteration=%u\n", iteration);
        fprintf(state, "sample=%u\n", (iteration * 37u) % 1000u);
        fclose(state);
    }

    readback = fopen(LOG_FILE, "r");
    if (readback != NULL) {
        while (fgets(buffer, sizeof(buffer), readback) != NULL) {
            total += strlen(buffer);
            ++lines;
        }
        fclose(readback);
    }

    log = fopen(LOG_FILE, "a");
    if (log != NULL) {
        fprintf(log, "statistics bytes=%lu lines=%lu checksum=%08x\n",
                total, lines,
                checksum_bytes((const unsigned char *)buffer, strlen(buffer)));
        fclose(log);
    }

    if (iteration != 0 && iteration % 8u == 0u) {
        (void)unlink(LOG_OLD);
        (void)rename(LOG_FILE, LOG_OLD);
    }

    if (iteration != 0 && iteration % 24u == 0u)
        (void)unlink(LOG_OLD);
}

static int wait_for_socket(int fd, int writing, int seconds)
{
    fd_set set;
    struct timeval tv;
    int result;

    FD_ZERO(&set);
    FD_SET(fd, &set);

    tv.tv_sec = seconds;
    tv.tv_usec = 0;

    if (writing)
        result = select(fd + 1, NULL, &set, NULL, &tv);
    else
        result = select(fd + 1, &set, NULL, NULL, &tv);

    return result > 0 && FD_ISSET(fd, &set);
}

static int connect_with_timeout(const struct sockaddr *address,
                                socklen_t address_length)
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

    if (errno != EINPROGRESS || !wait_for_socket(fd, 1, 2)) {
        close(fd);
        return -1;
    }

    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &error_length) != 0 ||
        error != 0) {
        close(fd);
        return -1;
    }

    return fd;
}

static void send_internal_udp(const char *ip, unsigned int iteration)
{
    int fd;
    int flags;
    struct sockaddr_in address;
    char message[128];

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0)
        (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(19000);
    if (inet_pton(AF_INET, ip, &address.sin_addr) != 1) {
        close(fd);
        return;
    }

    (void)snprintf(message, sizeof(message),
                   "telemetry iteration=%u checksum=%08x\n",
                   iteration,
                   checksum_bytes((const unsigned char *)ip, strlen(ip)));

    (void)sendto(fd, message, strlen(message), 0,
                 (struct sockaddr *)&address, sizeof(address));
    close(fd);
}

static void contact_internal_tcp(void)
{
    struct sockaddr_in address;
    int fd;
    const char message[] = "GET /device-status HTTP/1.0\r\nHost: gateway\r\n\r\n";

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(80);

    if (inet_pton(AF_INET, "192.168.1.1", &address.sin_addr) != 1)
        return;

    fd = connect_with_timeout((struct sockaddr *)&address, sizeof(address));
    if (fd < 0)
        return;

    if (wait_for_socket(fd, 1, 2))
        (void)send(fd, message, strlen(message), MSG_NOSIGNAL);

    close(fd);
}

static int resolve_host(const char *host, struct addrinfo **result)
{
    struct addrinfo hints;
    struct sigaction action;
    struct sigaction old_action;
    int status;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    memset(&action, 0, sizeof(action));
    action.sa_handler = dns_alarm_handler;
    sigemptyset(&action.sa_mask);

    if (sigaction(SIGALRM, &action, &old_action) != 0)
        return EAI_FAIL;

    dns_active = 1;
    if (sigsetjmp(dns_jump, 1) != 0) {
        dns_active = 0;
        alarm(0);
        (void)sigaction(SIGALRM, &old_action, NULL);
        return EAI_AGAIN;
    }

    alarm(3);
    status = getaddrinfo(host, "80", &hints, result);
    alarm(0);
    dns_active = 0;

    (void)sigaction(SIGALRM, &old_action, NULL);
    return status;
}

static void contact_external_host(const char *host)
{
    struct addrinfo *results = NULL;
    struct addrinfo *item;
    const char request_template[] =
        "GET / HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n";
    char request[512];
    int fd = -1;
    char response[512];

    if (resolve_host(host, &results) != 0)
        return;

    (void)snprintf(request, sizeof(request), request_template, host);

    for (item = results; item != NULL; item = item->ai_next) {
        fd = connect_with_timeout(item->ai_addr, (socklen_t)item->ai_addrlen);
        if (fd >= 0)
            break;
    }

    if (fd >= 0) {
        size_t sent = 0;

        while (sent < strlen(request)) {
            ssize_t n;

            if (!wait_for_socket(fd, 1, 2))
                break;

            n = send(fd, request + sent, strlen(request) - sent, MSG_NOSIGNAL);
            if (n <= 0)
                break;
            sent += (size_t)n;
        }

        if (wait_for_socket(fd, 0, 2))
            (void)recv(fd, response, sizeof(response), 0);

        close(fd);
    }

    freeaddrinfo(results);
}

int main(void)
{
    const char *external_hosts[] = {
        "www.google.com",
        "www.bing.com",
        "example.com"
    };
    const size_t external_count =
        sizeof(external_hosts) / sizeof(external_hosts[0]);
    long long start;
    unsigned int iteration = 0;

    start = monotonic_seconds();

    while (monotonic_seconds() - start < RUN_SECONDS) {
        update_configuration(iteration);
        update_files(iteration);

        send_internal_udp("172.50.0.1", iteration);
        send_internal_udp("172.50.0.2", iteration);
        contact_internal_tcp();

        if (iteration % 3u == 0u) {
            size_t i;
            for (i = 0; i < external_count; ++i)
                contact_external_host(external_hosts[i]);
        }

        ++iteration;
        sleep_seconds(5);
    }

    return 0;
}
