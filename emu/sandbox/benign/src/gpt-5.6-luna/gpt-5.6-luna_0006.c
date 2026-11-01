#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <signal.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define LOG_FILE "/tmp/iot_task.log"
#define LOG_OLD  "/tmp/iot_task.log.1"
#define READINGS "/tmp/iot_task.readings"
#define STATE_FILE "/tmp/iot_task.state"

static sigjmp_buf dns_jump;
static volatile sig_atomic_t dns_alarm_active;

static void alarm_handler(int sig)
{
    (void)sig;
    if (dns_alarm_active)
        siglongjmp(dns_jump, 1);
}

static int wait_fd(int fd, int writing, int seconds)
{
    fd_set set;
    struct timeval tv;

    FD_ZERO(&set);
    FD_SET(fd, &set);
    tv.tv_sec = seconds;
    tv.tv_usec = 0;

    if (select(fd + 1, writing ? NULL : &set,
               writing ? &set : NULL, NULL, &tv) > 0)
        return 1;
    return 0;
}

static int connect_ipv4(const char *address, unsigned short port)
{
    int fd;
    int flags;
    int result;
    struct sockaddr_in sa;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        return -1;
    }

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);

    if (inet_pton(AF_INET, address, &sa.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    result = connect(fd, (struct sockaddr *)&sa, sizeof(sa));
    if (result < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    if (result < 0 && !wait_fd(fd, 1, 2)) {
        close(fd);
        return -1;
    }

    close(fd);
    return 0;
}

static void send_internal_udp(int iteration)
{
    int fd;
    struct sockaddr_in sa;
    char message[128];

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(9999);

    if (inet_pton(AF_INET, "172.50.0.1", &sa.sin_addr) == 1) {
        snprintf(message, sizeof(message),
                 "telemetry iteration=%d time=%ld\n",
                 iteration, (long)time(NULL));
        (void)sendto(fd, message, strlen(message), MSG_DONTWAIT,
                     (struct sockaddr *)&sa, sizeof(sa));
    }

    close(fd);
}

static void contact_internal_hosts(void)
{
    (void)connect_ipv4("172.50.0.2", 80);
    (void)connect_ipv4("192.168.1.1", 80);
}

static struct addrinfo *resolve_host(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *result = NULL;
    int rc;

    memset(&hints, 0, sizeof(hints));
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_family = AF_UNSPEC;

    dns_alarm_active = 1;
    if (sigsetjmp(dns_jump, 1) != 0) {
        alarm(0);
        dns_alarm_active = 0;
        return NULL;
    }

    alarm(2);
    rc = getaddrinfo(host, "80", &hints, &result);
    alarm(0);
    dns_alarm_active = 0;

    if (rc != 0)
        return NULL;
    return result;
}

static void contact_external_host(const char *host)
{
    struct addrinfo *list;
    struct addrinfo *ai;
    const char request_template[] =
        "GET / HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n";
    char request[256];

    list = resolve_host(host);
    if (list == NULL)
        return;

    snprintf(request, sizeof(request), request_template, host);

    for (ai = list; ai != NULL; ai = ai->ai_next) {
        int fd;
        int flags;
        int connected;
        ssize_t sent;

        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;

        flags = fcntl(fd, F_GETFL, 0);
        if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
            close(fd);
            continue;
        }

        connected = connect(fd, ai->ai_addr, ai->ai_addrlen);
        if (connected < 0 && errno != EINPROGRESS) {
            close(fd);
            continue;
        }

        if (connected < 0 && !wait_fd(fd, 1, 2)) {
            close(fd);
            continue;
        }

        sent = send(fd, request, strlen(request), MSG_DONTWAIT);
        (void)sent;

        if (wait_fd(fd, 0, 1)) {
            char response[256];
            (void)recv(fd, response, sizeof(response), MSG_DONTWAIT);
        }

        close(fd);
        break;
    }

    freeaddrinfo(list);
}

static unsigned long checksum_buffer(const unsigned char *data, size_t length)
{
    unsigned long sum = 2166136261UL;
    size_t i;

    for (i = 0; i < length; ++i) {
        sum ^= data[i];
        sum *= 16777619UL;
    }
    return sum;
}

static void rotate_logs_if_needed(void)
{
    struct stat st;
    time_t now;
    int rotate = 0;

    if (stat(LOG_FILE, &st) == 0) {
        now = time(NULL);
        if ((long long)st.st_size > 8192 ||
            (now >= st.st_mtime && now - st.st_mtime > 60))
            rotate = 1;
    }

    if (rotate) {
        (void)unlink(LOG_OLD);
        (void)rename(LOG_FILE, LOG_OLD);
    }
}

static void append_log(int iteration, unsigned long checksum, double average)
{
    FILE *fp;

    rotate_logs_if_needed();

    fp = fopen(LOG_FILE, "a");
    if (fp == NULL)
        return;

    fprintf(fp, "iteration=%d checksum=%lu average=%.3f time=%ld\n",
            iteration, checksum, average, (long)time(NULL));
    fclose(fp);
}

static void append_reading(int iteration, unsigned long checksum)
{
    FILE *fp;

    fp = fopen(READINGS, "a");
    if (fp == NULL)
        return;

    fprintf(fp, "%d,%lu,%ld\n", iteration, checksum, (long)time(NULL));
    fclose(fp);
}

static void read_back_files(void)
{
    FILE *fp;
    unsigned char buffer[256];
    size_t n;
    unsigned long total = 0;

    fp = fopen(READINGS, "r");
    if (fp != NULL) {
        while ((n = fread(buffer, 1, sizeof(buffer), fp)) > 0)
            total ^= checksum_buffer(buffer, n);
        fclose(fp);
    }

    fp = fopen(LOG_FILE, "r");
    if (fp != NULL) {
        while ((n = fread(buffer, 1, sizeof(buffer), fp)) > 0)
            total ^= checksum_buffer(buffer, n);
        fclose(fp);
    }

    if (total == 0xFFFFFFFFUL)
        (void)unlink("/tmp/iot_task.unused");
}

static void update_state(int iteration)
{
    FILE *fp;

    fp = fopen(STATE_FILE, "w");
    if (fp == NULL)
        return;

    fprintf(fp, "last_iteration=%d\nlast_update=%ld\n",
            iteration, (long)time(NULL));
    fclose(fp);
}

static void do_cpu_work(int iteration, unsigned long *checksum, double *average)
{
    unsigned long sum = 0;
    unsigned long hash = 0;
    int values[32];
    int i;

    for (i = 0; i < 32; ++i) {
        values[i] = (iteration * 37 + i * 17 + 11) % 997;
        sum += (unsigned long)values[i];
        hash = hash * 33UL + (unsigned long)values[i];
    }

    *average = (double)sum / 32.0;
    *checksum = hash ^ (unsigned long)(sum * 2654435761UL);
}

int main(void)
{
    struct sigaction action;
    struct timespec delay;
    int iteration;

    memset(&action, 0, sizeof(action));
    action.sa_handler = alarm_handler;
    sigemptyset(&action.sa_mask);
    sigaction(SIGALRM, &action, NULL);
    signal(SIGPIPE, SIG_IGN);

    (void)unlink("/tmp/iot_task.unused");

    delay.tv_sec = 5;
    delay.tv_nsec = 0;

    for (iteration = 0; iteration < 24; ++iteration) {
        unsigned long checksum;
        double average;

        do_cpu_work(iteration, &checksum, &average);
        append_log(iteration, checksum, average);
        append_reading(iteration, checksum);
        update_state(iteration);

        send_internal_udp(iteration);

        if ((iteration % 4) == 0)
            contact_internal_hosts();

        if (iteration == 0 || iteration == 12) {
            contact_external_host("www.google.com");
            contact_external_host("www.bing.com");
            contact_external_host("example.com");
        }

        if ((iteration % 3) == 2)
            read_back_files();

        if (iteration == 18)
            (void)unlink("/tmp/iot_task.log.1");

        (void)nanosleep(&delay, NULL);
    }

    read_back_files();
    return 0;
}
