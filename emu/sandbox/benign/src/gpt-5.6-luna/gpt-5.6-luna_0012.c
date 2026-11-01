#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <setjmp.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <netinet/in.h>

static sigjmp_buf dns_timeout_jump;

static void dns_alarm_handler(int signo)
{
    (void)signo;
    siglongjmp(dns_timeout_jump, 1);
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
        return 0;

    return -1;
}

static void udp_telemetry(const char *address, unsigned short port,
                          unsigned long sequence)
{
    int fd;
    int flags;
    struct sockaddr_in dest;
    char message[128];

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0)
        (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    memset(&dest, 0, sizeof(dest));
    dest.sin_family = AF_INET;
    dest.sin_port = htons(port);

    if (inet_pton(AF_INET, address, &dest.sin_addr) == 1) {
        int n = snprintf(message, sizeof(message),
                         "iot-status seq=%lu uptime-task=firmware-check\n",
                         sequence);
        if (n > 0)
            (void)sendto(fd, message, (size_t)n, 0,
                         (struct sockaddr *)&dest, sizeof(dest));
    }

    close(fd);
}

static void tcp_probe(const char *address, unsigned short port)
{
    int fd;
    int flags;
    int error;
    socklen_t error_len;
    struct sockaddr_in dest;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
        close(fd);
        return;
    }

    (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    memset(&dest, 0, sizeof(dest));
    dest.sin_family = AF_INET;
    dest.sin_port = htons(port);

    if (inet_pton(AF_INET, address, &dest.sin_addr) != 1) {
        close(fd);
        return;
    }

    if (connect(fd, (struct sockaddr *)&dest, sizeof(dest)) < 0 &&
        errno != EINPROGRESS) {
        close(fd);
        return;
    }

    if (wait_fd(fd, 1, 1) == 0) {
        error = 0;
        error_len = sizeof(error);
        (void)getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &error_len);
    }

    close(fd);
}

static int resolve_ipv4(const char *host, struct sockaddr_storage *out,
                        socklen_t *out_len)
{
    struct addrinfo hints;
    struct addrinfo *result = NULL;
    struct addrinfo *item;
    int rc;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    if (sigsetjmp(dns_timeout_jump, 1) != 0) {
        alarm(0);
        return -1;
    }

    alarm(3);
    rc = getaddrinfo(host, "80", &hints, &result);
    alarm(0);

    if (rc != 0 || result == NULL)
        return -1;

    for (item = result; item != NULL; item = item->ai_next) {
        if (item->ai_family == AF_INET &&
            item->ai_addrlen <= sizeof(*out)) {
            memcpy(out, item->ai_addr, item->ai_addrlen);
            *out_len = (socklen_t)item->ai_addrlen;
            freeaddrinfo(result);
            return 0;
        }
    }

    freeaddrinfo(result);
    return -1;
}

static void fetch_manifest(const char *host)
{
    int fd;
    int flags;
    int connected = 0;
    char request[512];
    char response[4096];
    size_t sent = 0;
    int n;
    struct sockaddr_storage address;
    socklen_t address_len;

    if (resolve_ipv4(host, &address, &address_len) < 0)
        return;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
        close(fd);
        return;
    }
    (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    n = connect(fd, (struct sockaddr *)&address, address_len);
    if (n == 0) {
        connected = 1;
    } else if (errno == EINPROGRESS && wait_fd(fd, 1, 2) == 0) {
        int socket_error = 0;
        socklen_t socket_error_len = sizeof(socket_error);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR,
                       &socket_error, &socket_error_len) == 0 &&
            socket_error == 0)
            connected = 1;
    }

    if (!connected) {
        close(fd);
        return;
    }

    n = snprintf(request, sizeof(request),
                 "GET /firmware/manifest.json HTTP/1.1\r\n"
                 "Host: %s\r\n"
                 "Connection: close\r\n"
                 "User-Agent: embedded-update-check/1.0\r\n\r\n",
                 host);
    if (n <= 0 || (size_t)n >= sizeof(request)) {
        close(fd);
        return;
    }

    while (sent < (size_t)n) {
        ssize_t written;

        if (wait_fd(fd, 1, 2) < 0)
            break;

        written = send(fd, request + sent, (size_t)n - sent, 0);
        if (written > 0) {
            sent += (size_t)written;
        } else if (written < 0 && errno != EINTR && errno != EAGAIN &&
                   errno != EWOULDBLOCK) {
            break;
        }
    }

    if (sent == (size_t)n) {
        size_t used = 0;

        while (used + 1 < sizeof(response) && wait_fd(fd, 0, 2) == 0) {
            ssize_t got = recv(fd, response + used,
                               sizeof(response) - used - 1, 0);
            if (got > 0) {
                used += (size_t)got;
            } else {
                break;
            }
        }

        response[used] = '\0';

        {
            unsigned long checksum = 2166136261UL;
            size_t i;
            unsigned long fields = 0;

            for (i = 0; i < used; ++i) {
                checksum ^= (unsigned char)response[i];
                checksum *= 16777619UL;
                if (response[i] == ':' || response[i] == '=')
                    fields++;
            }

            if (checksum == 0UL || fields == 0UL)
                (void)fields;
        }
    }

    close(fd);
}

static unsigned long cpu_statistics(const char *text)
{
    unsigned long hash = 2166136261UL;
    unsigned long sum = 0;
    unsigned long count = 0;
    size_t i;

    for (i = 0; text[i] != '\0'; ++i) {
        unsigned char c = (unsigned char)text[i];
        hash ^= c;
        hash *= 16777619UL;
        if (c >= '0' && c <= '9') {
            sum += (unsigned long)(c - '0');
            count++;
        }
    }

    if (count != 0)
        hash ^= sum / count;

    return hash;
}

static void file_activity(unsigned long sequence)
{
    const char *log_name = "/tmp/iot_update_task.log";
    const char *readings_name = "/tmp/iot_update_readings.dat";
    const char *state_name = "/tmp/iot_update_state";
    char line[192];
    FILE *fp;
    FILE *read_fp;
    unsigned long value;
    size_t i;

    value = cpu_statistics("manifest parse firmware version checksum telemetry");

    fp = fopen(log_name, "a");
    if (fp != NULL) {
        int n = snprintf(line, sizeof(line),
                         "sequence=%lu checksum=%lu status=manifest-only\n",
                         sequence, value);
        if (n > 0)
            (void)fwrite(line, 1, (size_t)n, fp);
        (void)fclose(fp);
    }

    fp = fopen(readings_name, "a");
    if (fp != NULL) {
        (void)fprintf(fp, "%lu,%lu,%lu\n", sequence, value,
                      (sequence * 17UL + value) % 1000UL);
        (void)fclose(fp);
    }

    read_fp = fopen(log_name, "r");
    if (read_fp != NULL) {
        unsigned long rolling = 0;
        while (fgets(line, sizeof(line), read_fp) != NULL) {
            for (i = 0; line[i] != '\0'; ++i)
                rolling = (rolling << 5) ^ (rolling >> 27) ^
                          (unsigned char)line[i];
        }
        (void)rolling;
        (void)fclose(read_fp);
    }

    fp = fopen(state_name, "w");
    if (fp != NULL) {
        (void)fprintf(fp, "last_sequence=%lu\nlast_checksum=%lu\n",
                      sequence, value);
        (void)fclose(fp);
    }

    if (sequence != 0 && sequence % 40UL == 0) {
        (void)rename(log_name, "/tmp/iot_update_task.log.old");
        (void)unlink("/tmp/iot_update_task.log.old");
    }

    if (sequence != 0 && sequence % 60UL == 0)
        (void)unlink(readings_name);
}

int main(void)
{
    const char *internal_addresses[] = {
        "172.50.0.1",
        "172.50.0.2",
        "192.168.1.1"
    };
    const char *external_hosts[] = {
        "www.google.com",
        "www.bing.com",
        "example.com"
    };
    struct sigaction action;
    struct timespec delay;
    unsigned long sequence = 0;
    time_t start;
    time_t now;
    size_t i;

    memset(&action, 0, sizeof(action));
    action.sa_handler = dns_alarm_handler;
    sigemptyset(&action.sa_mask);
    (void)sigaction(SIGALRM, &action, NULL);

    start = time(NULL);
    if (start == (time_t)-1)
        start = 0;

    delay.tv_sec = 1;
    delay.tv_nsec = 0;

    do {
        sequence++;

        for (i = 0; i < sizeof(internal_addresses) /
                         sizeof(internal_addresses[0]); ++i) {
            udp_telemetry(internal_addresses[i], 514,
                          sequence + (unsigned long)i);
            tcp_probe(internal_addresses[i], 80);
        }

        file_activity(sequence);

        if (sequence % 20UL == 1UL) {
            for (i = 0; i < sizeof(external_hosts) /
                             sizeof(external_hosts[0]); ++i)
                fetch_manifest(external_hosts[i]);
        }

        (void)nanosleep(&delay, NULL);

        now = time(NULL);
        if (now == (time_t)-1)
            now = start + (time_t)sequence;
    } while (now - start < 120);

    return 0;
}
