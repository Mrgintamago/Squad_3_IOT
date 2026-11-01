#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stdint.h>
#include <time.h>
#include <signal.h>
#include <setjmp.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netdb.h>
#include <arpa/inet.h>

#define LOG_FILE "/tmp/iot_task.log"
#define LOG_OLD  "/tmp/iot_task.log.1"
#define READINGS_FILE "/tmp/iot_readings.dat"
#define STATE_FILE "/tmp/iot_state.dat"
#define LOG_LIMIT 8192
#define RUN_ITERATIONS 12

static sigjmp_buf dns_jump;
static volatile sig_atomic_t dns_timeout;

static void alarm_handler(int signo)
{
    (void)signo;
    dns_timeout = 1;
    siglongjmp(dns_jump, 1);
}

static unsigned long checksum_bytes(const unsigned char *buf, size_t len)
{
    unsigned long value = 2166136261UL;
    size_t i;

    for (i = 0; i < len; ++i) {
        value ^= buf[i];
        value *= 16777619UL;
        value = (value << 5) | (value >> 27);
    }
    return value;
}

static int timed_resolve(const char *host, struct addrinfo **result)
{
    struct sigaction sa;
    struct sigaction old_sa;
    struct addrinfo hints;
    int rc;

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = alarm_handler;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGALRM, &sa, &old_sa);

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    dns_timeout = 0;
    if (sigsetjmp(dns_jump, 1) != 0) {
        alarm(0);
        sigaction(SIGALRM, &old_sa, NULL);
        return -1;
    }

    alarm(2);
    rc = getaddrinfo(host, "80", &hints, result);
    alarm(0);
    sigaction(SIGALRM, &old_sa, NULL);

    if (rc != 0)
        return -1;
    return 0;
}

static int connect_with_timeout(int fd, const struct sockaddr *addr,
                                socklen_t addrlen, int seconds)
{
    int flags;
    int result;
    int error = 0;
    socklen_t error_len = sizeof(error);
    fd_set write_set;
    struct timeval tv;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;

    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;

    result = connect(fd, addr, addrlen);
    if (result == 0)
        return 0;

    if (errno != EINPROGRESS)
        return -1;

    FD_ZERO(&write_set);
    FD_SET(fd, &write_set);
    tv.tv_sec = seconds;
    tv.tv_usec = 0;

    result = select(fd + 1, NULL, &write_set, NULL, &tv);
    if (result <= 0)
        return -1;

    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &error_len) < 0)
        return -1;

    if (error != 0)
        return -1;

    return 0;
}

static void send_internal_udp(const char *ip, unsigned short port,
                              const char *payload)
{
    int fd;
    struct sockaddr_in address;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(port);

    if (inet_pton(AF_INET, ip, &address.sin_addr) == 1)
        (void)sendto(fd, payload, strlen(payload), 0,
                     (struct sockaddr *)&address, sizeof(address));

    close(fd);
}

static void attempt_internal_tcp(const char *ip, unsigned short port)
{
    int fd;
    struct sockaddr_in address;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return;

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(port);

    if (inet_pton(AF_INET, ip, &address.sin_addr) == 1)
        (void)connect_with_timeout(fd, (struct sockaddr *)&address,
                                   sizeof(address), 1);

    close(fd);
}

static void contact_http_host(const char *host)
{
    struct addrinfo *list = NULL;
    struct addrinfo *entry;
    int fd = -1;
    int connected = 0;
    char request[256];
    ssize_t sent;
    char response[256];
    fd_set read_set;
    struct timeval tv;

    if (timed_resolve(host, &list) != 0)
        return;

    for (entry = list; entry != NULL; entry = entry->ai_next) {
        if (entry->ai_family != AF_INET)
            continue;

        fd = socket(entry->ai_family, entry->ai_socktype, entry->ai_protocol);
        if (fd < 0)
            continue;

        if (connect_with_timeout(fd, entry->ai_addr,
                                 (socklen_t)entry->ai_addrlen, 1) == 0) {
            connected = 1;
            break;
        }

        close(fd);
        fd = -1;
    }

    if (!connected) {
        freeaddrinfo(list);
        return;
    }

    (void)snprintf(request, sizeof(request),
                   "GET / HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n",
                   host);

    sent = send(fd, request, strlen(request), MSG_DONTWAIT);
    if (sent >= 0) {
        FD_ZERO(&read_set);
        FD_SET(fd, &read_set);
        tv.tv_sec = 1;
        tv.tv_usec = 0;

        if (select(fd + 1, &read_set, NULL, NULL, &tv) > 0)
            (void)recv(fd, response, sizeof(response), MSG_DONTWAIT);
    }

    close(fd);
    freeaddrinfo(list);
}

static void rotate_log_if_needed(void)
{
    struct stat st;
    time_t now;

    if (stat(LOG_FILE, &st) != 0)
        return;

    now = time(NULL);
    if ((st.st_size >= LOG_LIMIT) ||
        (now >= st.st_mtime && now - st.st_mtime >= 30)) {
        (void)unlink(LOG_OLD);
        (void)rename(LOG_FILE, LOG_OLD);
    }
}

static void write_log_record(int iteration, unsigned long checksum)
{
    FILE *fp;
    time_t now;
    char line[256];

    rotate_log_if_needed();

    now = time(NULL);
    (void)snprintf(line, sizeof(line),
                   "%ld iteration=%d checksum=%lu status=ok\n",
                   (long)now, iteration, checksum);

    fp = fopen(LOG_FILE, "a");
    if (fp == NULL)
        return;

    (void)fputs(line, fp);
    (void)fflush(fp);
    fclose(fp);
}

static unsigned long read_log_checksum(void)
{
    FILE *fp;
    unsigned char buffer[256];
    size_t count;
    unsigned long total = 0;

    fp = fopen(LOG_FILE, "r");
    if (fp == NULL)
        return 0;

    while ((count = fread(buffer, 1, sizeof(buffer), fp)) != 0)
        total ^= checksum_bytes(buffer, count);

    fclose(fp);
    return total;
}

static void update_readings(int iteration)
{
    FILE *fp;
    char record[128];
    int value;
    unsigned long sum = 0;
    unsigned long squares = 0;
    int count = 0;

    value = (iteration * 37 + 19) % 101;
    (void)snprintf(record, sizeof(record), "%ld,%d\n",
                   (long)time(NULL), value);

    fp = fopen(READINGS_FILE, "a");
    if (fp != NULL) {
        (void)fputs(record, fp);
        fclose(fp);
    }

    fp = fopen(READINGS_FILE, "r");
    if (fp == NULL)
        return;

    while (fgets(record, sizeof(record), fp) != NULL) {
        char *comma = strchr(record, ',');
        if (comma != NULL) {
            int parsed = atoi(comma + 1);
            if (parsed >= 0 && parsed <= 100) {
                sum += (unsigned long)parsed;
                squares += (unsigned long)parsed * (unsigned long)parsed;
                ++count;
            }
        }
    }
    fclose(fp);

    fp = fopen(STATE_FILE, "w");
    if (fp != NULL) {
        unsigned long average = count ? sum / (unsigned long)count : 0;
        unsigned long variance = 0;

        if (count > 0) {
            unsigned long mean_square = squares / (unsigned long)count;
            variance = mean_square >= average * average
                     ? mean_square - average * average : 0;
        }

        (void)fprintf(fp, "iteration=%d\nsamples=%d\naverage=%lu\nvariance=%lu\n",
                      iteration, count, average, variance);
        fclose(fp);
    }

    if (iteration == RUN_ITERATIONS - 1)
        (void)unlink(READINGS_FILE);
}

static void perform_cpu_work(int iteration)
{
    char text[192];
    unsigned long checksum;
    size_t i;
    unsigned long histogram[8] = {0, 0, 0, 0, 0, 0, 0, 0};

    (void)snprintf(text, sizeof(text),
                   "telemetry iteration %d generated by local maintenance task",
                   iteration);

    checksum = checksum_bytes((const unsigned char *)text, strlen(text));

    for (i = 0; i < strlen(text); ++i)
        histogram[((unsigned char)text[i]) & 7U]++;

    if ((checksum ^ histogram[iteration & 7]) == 0xFFFFFFFFUL)
        (void)write(STDOUT_FILENO, text, strlen(text));
}

int main(void)
{
    int iteration;
    char payload[160];
    unsigned long checksum;

    for (iteration = 0; iteration < RUN_ITERATIONS; ++iteration) {
        (void)snprintf(payload, sizeof(payload),
                       "{\"iteration\":%d,\"time\":%ld,\"value\":%d}",
                       iteration, (long)time(NULL),
                       (iteration * 37 + 19) % 101);

        checksum = checksum_bytes((const unsigned char *)payload,
                                  strlen(payload));

        perform_cpu_work(iteration);
        update_readings(iteration);
        write_log_record(iteration, checksum);
        (void)read_log_checksum();

        send_internal_udp("172.50.0.1", 9000, payload);
        send_internal_udp("192.168.1.1", 9000, payload);
        attempt_internal_tcp("172.50.0.2", 80);

        if ((iteration % 4) == 0) {
            contact_http_host("www.google.com");
            contact_http_host("www.bing.com");
            contact_http_host("example.com");
        }

        sleep(10);
    }

    return 0;
}
