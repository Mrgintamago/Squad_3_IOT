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
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS 120
#define IO_TIMEOUT_SECONDS 3

static volatile sig_atomic_t alarm_seen = 0;

static void alarm_handler(int signo)
{
    (void)signo;
    alarm_seen = 1;
}

static long long monotonic_seconds(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return (long long)time(NULL);
    return (long long)ts.tv_sec;
}

static int wait_fd(int fd, int writing, int seconds)
{
    fd_set set;
    struct timeval tv;

    FD_ZERO(&set);
    FD_SET(fd, &set);
    tv.tv_sec = seconds;
    tv.tv_usec = 0;

    for (;;) {
        int r = select(fd + 1, writing ? NULL : &set,
                       writing ? &set : NULL, NULL, &tv);
        if (r < 0 && errno == EINTR)
            continue;
        return r;
    }
}

static int connect_with_timeout(const struct sockaddr *addr, socklen_t addrlen)
{
    int fd;
    int flags;
    int result;
    socklen_t result_len;

    fd = socket(addr->sa_family, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        return -1;
    }

    result = connect(fd, addr, addrlen);
    if (result < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (result < 0) {
        if (wait_fd(fd, 1, IO_TIMEOUT_SECONDS) <= 0) {
            close(fd);
            return -1;
        }

        result = 0;
        result_len = sizeof(result);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR,
                       &result, &result_len) < 0 || result != 0) {
            close(fd);
            return -1;
        }
    }

    return fd;
}

static int send_all_with_timeout(int fd, const char *data, size_t length)
{
    size_t sent = 0;

    while (sent < length) {
        ssize_t n;

        if (wait_fd(fd, 1, IO_TIMEOUT_SECONDS) <= 0)
            return -1;

        n = send(fd, data + sent, length - sent, 0);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
            return -1;
        sent += (size_t)n;
    }

    return 0;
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

static void internal_udp_telemetry(unsigned sequence)
{
    static const char *addresses[] = {
        "172.50.0.1",
        "172.50.0.2",
        "192.168.1.1"
    };
    int fd;
    size_t i;
    char message[128];
    struct timeval timeout;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    timeout.tv_sec = 1;
    timeout.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

    snprintf(message, sizeof(message),
             "device=manifest-check sequence=%u uptime=%lld\n",
             sequence, monotonic_seconds());

    for (i = 0; i < sizeof(addresses) / sizeof(addresses[0]); ++i) {
        struct sockaddr_in destination;

        memset(&destination, 0, sizeof(destination));
        destination.sin_family = AF_INET;
        destination.sin_port = htons(9999);

        if (inet_pton(AF_INET, addresses[i], &destination.sin_addr) == 1) {
            sendto(fd, message, strlen(message), 0,
                   (struct sockaddr *)&destination,
                   sizeof(destination));
        }
    }

    close(fd);
}

static void internal_tcp_attempt(void)
{
    struct sockaddr_in destination;
    int fd;

    memset(&destination, 0, sizeof(destination));
    destination.sin_family = AF_INET;
    destination.sin_port = htons(80);

    if (inet_pton(AF_INET, "172.50.0.2", &destination.sin_addr) != 1)
        return;

    fd = connect_with_timeout((struct sockaddr *)&destination,
                              sizeof(destination));
    if (fd >= 0)
        close(fd);
}

static int resolve_host(const char *host, struct addrinfo **result)
{
    struct addrinfo hints;
    struct sigaction action;
    struct sigaction old_action;
    int rc;

    memset(&hints, 0, sizeof(hints));
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_family = AF_UNSPEC;

    memset(&action, 0, sizeof(action));
    action.sa_handler = alarm_handler;
    sigemptyset(&action.sa_mask);

    alarm_seen = 0;
    if (sigaction(SIGALRM, &action, &old_action) != 0)
        return EAI_SYSTEM;

    alarm(IO_TIMEOUT_SECONDS);
    rc = getaddrinfo(host, "80", &hints, result);
    alarm(0);
    sigaction(SIGALRM, &old_action, NULL);

    if (alarm_seen && rc == 0) {
        freeaddrinfo(*result);
        *result = NULL;
        return EAI_AGAIN;
    }

    return rc;
}

static void contact_manifest_host(const char *host, unsigned sequence)
{
    struct addrinfo *results = NULL;
    struct addrinfo *entry;
    char request[512];
    int contacted = 0;

    if (resolve_host(host, &results) != 0)
        return;

    snprintf(request, sizeof(request),
             "GET /firmware/manifest.json HTTP/1.0\r\n"
             "Host: %s\r\n"
             "User-Agent: embedded-update-check/1.0\r\n"
             "Connection: close\r\n\r\n", host);

    for (entry = results; entry != NULL; entry = entry->ai_next) {
        int fd;
        char response[4096];
        size_t used = 0;
        uint32_t digest;

        fd = connect_with_timeout(entry->ai_addr, entry->ai_addrlen);
        if (fd < 0)
            continue;

        if (send_all_with_timeout(fd, request, strlen(request)) == 0) {
            while (used + 1 < sizeof(response)) {
                ssize_t n;

                if (wait_fd(fd, 0, IO_TIMEOUT_SECONDS) <= 0)
                    break;

                n = recv(fd, response + used,
                         sizeof(response) - used - 1, 0);
                if (n < 0) {
                    if (errno == EINTR)
                        continue;
                    break;
                }
                if (n == 0)
                    break;

                used += (size_t)n;
            }

            response[used] = '\0';
            digest = checksum_bytes((const unsigned char *)response, used);

            {
                FILE *log = fopen("/tmp/iot_update.log", "a");
                if (log != NULL) {
                    fprintf(log,
                            "sequence=%u host=%s manifest_bytes=%lu checksum=%08lx\n",
                            sequence, host, (unsigned long)used,
                            (unsigned long)digest);
                    fclose(log);
                }
            }

            contacted = 1;
        }

        close(fd);
        if (contacted)
            break;
    }

    freeaddrinfo(results);
}

static void update_files(unsigned sequence)
{
    FILE *log;
    FILE *readings;
    FILE *state;
    FILE *input;
    char line[128];
    long total = 0;
    long count = 0;
    long value;
    unsigned sample;
    uint32_t digest = 0;

    log = fopen("/tmp/iot_update.log", "a");
    if (log != NULL) {
        fprintf(log, "iteration=%u time=%ld status=checking-manifest\n",
                sequence, (long)time(NULL));
        fclose(log);
    }

    readings = fopen("/tmp/iot_readings.dat", "a");
    if (readings != NULL) {
        for (sample = 0; sample < 8; ++sample) {
            value = (long)((sequence * 17u + sample * 13u) % 101u);
            fprintf(readings, "%u %ld\n", sequence, value);
        }
        fclose(readings);
    }

    state = fopen("/tmp/iot_state.dat", "w");
    if (state != NULL) {
        fprintf(state, "last_iteration=%u\nlast_check=%ld\n",
                sequence, (long)time(NULL));
        fclose(state);
    }

    input = fopen("/tmp/iot_readings.dat", "r");
    if (input != NULL) {
        while (fgets(line, sizeof(line), input) != NULL) {
            char *end;
            value = strtol(line, &end, 10);
            if (end != line) {
                total += value;
                ++count;
                digest ^= (uint32_t)value + 0x9e3779b9u +
                          (digest << 6) + (digest >> 2);
            }
        }
        fclose(input);
    }

    log = fopen("/tmp/iot_update.log", "a");
    if (log != NULL) {
        fprintf(log, "reading_count=%ld reading_total=%ld average=%ld digest=%08lx\n",
                count, total, count ? total / count : 0L,
                (unsigned long)digest);
        fclose(log);
    }

    if (sequence != 0 && sequence % 12u == 0u) {
        unlink("/tmp/iot_update.log.old");
        if (rename("/tmp/iot_update.log",
                   "/tmp/iot_update.log.old") == 0) {
            unlink("/tmp/iot_update.log.old");
        }
    }

    if (sequence != 0 && sequence % 24u == 0u)
        unlink("/tmp/iot_readings.dat");
}

int main(void)
{
    static const char *external_hosts[] = {
        "www.google.com",
        "www.bing.com",
        "example.com"
    };
    long long start;
    unsigned sequence = 0;
    size_t i;

    start = monotonic_seconds();

    update_files(sequence);

    for (;;) {
        long long elapsed = monotonic_seconds() - start;
        unsigned remaining;

        if (elapsed >= RUN_SECONDS)
            break;

        ++sequence;

        internal_udp_telemetry(sequence);
        internal_tcp_attempt();

        if (sequence == 1u) {
            for (i = 0; i < sizeof(external_hosts) / sizeof(external_hosts[0]); ++i)
                contact_manifest_host(external_hosts[i], sequence);
        }

        update_files(sequence);

        elapsed = monotonic_seconds() - start;
        if (elapsed >= RUN_SECONDS)
            break;

        remaining = (unsigned)(RUN_SECONDS - elapsed);
        sleep(remaining < 5u ? remaining : 5u);
    }

    return 0;
}
