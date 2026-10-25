#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define RUN_SECONDS         120
#define SLEEP_SECONDS       4
#define IO_TIMEOUT_MS       1500
#define CONNECT_TIMEOUT_MS  1500
#define MAX_MISSED          3
#define HEARTBEAT_PORT      5683
#define HTTP_PORT           80
#define TCP_PROBE_PORT      8080
#define READINGS            16
#define LOG_PATH            "/tmp/iot_telemetry.log"
#define LOG_ROTATE_PATH     "/tmp/iot_telemetry.log.1"
#define STATE_PATH          "/tmp/iot_state.dat"
#define LOG_ROTATE_BYTES    4096
#define VARIATION_SEED      0x3c159a0cUL

#define N_INTERNAL  (sizeof(INTERNAL_HOSTS) / sizeof(INTERNAL_HOSTS[0]))
#define N_EXTERNAL  (sizeof(EXTERNAL_HOSTS) / sizeof(EXTERNAL_HOSTS[0]))

static const char *INTERNAL_HOSTS[] = { "172.50.0.1", "172.50.0.2", "192.168.1.1" };
static const char *EXTERNAL_HOSTS[] = { "www.google.com", "www.bing.com", "example.com" };

struct state {
    unsigned int seq;
    unsigned int missed;
    unsigned int cycles;
};

static unsigned int rng_state = 1;

static unsigned int rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}

static long now_sec(void)
{
    return (long)time(NULL);
}

/* Fletcher-16 checksum */
static unsigned short checksum16(const unsigned char *buf, size_t len)
{
    unsigned int a = 0, b = 0;
    size_t i;

    for (i = 0; i < len; i++) {
        a = (a + buf[i]) % 255;
        b = (b + a) % 255;
    }
    return (unsigned short)((b << 8) | a);
}

static void set_io_timeout(int fd, int ms)
{
    struct timeval tv;

    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int make_addr(struct sockaddr_in *sa, const char *ip, unsigned short port)
{
    memset(sa, 0, sizeof *sa);
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port);
    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1 ? 0 : -1;
}

/* Non-blocking connect bounded by ms; returns connected fd or -1. */
static int connect_timeout(const struct sockaddr_in *sa, int ms)
{
    int fd, flags, err = 0;
    socklen_t elen = sizeof err;
    fd_set wfds;
    struct timeval tv;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, (const struct sockaddr *)sa, sizeof *sa) < 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    set_io_timeout(fd, IO_TIMEOUT_MS);
    return fd;
}

/* ---------- logging and state on /tmp ---------- */

static void append_line(const char *line)
{
    FILE *f = fopen(LOG_PATH, "a");

    if (!f)
        return;
    fprintf(f, "%ld %s\n", now_sec(), line);
    fclose(f);
}

static void rotate_log_if_needed(void)
{
    struct stat st;

    if (stat(LOG_PATH, &st) != 0)
        return;
    if (st.st_size < LOG_ROTATE_BYTES)
        return;
    remove(LOG_ROTATE_PATH);
    rename(LOG_PATH, LOG_ROTATE_PATH);
    append_line("rotated log");
}

/* Reads the log back and returns line count and a checksum over its contents. */
static unsigned int read_back_log(unsigned short *crc_out)
{
    FILE *f = fopen(LOG_PATH, "r");
    char line[256];
    unsigned int lines = 0;
    unsigned short crc = 0;

    if (!f) {
        *crc_out = 0;
        return 0;
    }
    while (fgets(line, sizeof line, f)) {
        lines++;
        crc ^= checksum16((const unsigned char *)line, strlen(line));
    }
    fclose(f);
    *crc_out = crc;
    return lines;
}

static void load_state(struct state *s)
{
    FILE *f = fopen(STATE_PATH, "r");

    s->seq = 0;
    s->missed = 0;
    s->cycles = 0;
    if (!f)
        return;
    if (fscanf(f, "seq=%u\nmissed=%u\ncycles=%u", &s->seq, &s->missed, &s->cycles) != 3) {
        s->seq = 0;
        s->missed = 0;
        s->cycles = 0;
    }
    fclose(f);
}

static void save_state(const struct state *s)
{
    FILE *f = fopen(STATE_PATH, "w");

    if (!f)
        return;
    fprintf(f, "seq=%u\nmissed=%u\ncycles=%u\n", s->seq, s->missed, s->cycles);
    fclose(f);
}

/* ---------- network ---------- */

/* Heartbeat to the controller; returns 1 if a reply arrived before timeout. */
static int heartbeat(const char *ip, unsigned int seq)
{
    struct sockaddr_in sa;
    char msg[96], reply[128];
    ssize_t n;
    int fd, ok = 0;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return 0;
    if (make_addr(&sa, ip, HEARTBEAT_PORT) != 0) {
        close(fd);
        return 0;
    }
    set_io_timeout(fd, IO_TIMEOUT_MS);

    snprintf(msg, sizeof msg, "HB seq=%u ts=%ld", seq, now_sec());
    if (sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof sa) >= 0) {
        n = recvfrom(fd, reply, sizeof reply - 1, 0, NULL, NULL);
        if (n > 0)
            ok = 1;
    }
    close(fd);
    return ok;
}

/* Fire-and-forget UDP telemetry datagram. */
static void send_telemetry(const char *ip, unsigned int seq, double temp, double hum)
{
    struct sockaddr_in sa;
    char msg[96];
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    if (make_addr(&sa, ip, HEARTBEAT_PORT) == 0) {
        snprintf(msg, sizeof msg, "TLM seq=%u t=%.2f h=%.2f", seq, temp, hum);
        sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&sa, sizeof sa);
    }
    close(fd);
}

/* TCP connection attempt; returns 1 if the connection was established. */
static int tcp_probe(const char *ip, unsigned short port)
{
    struct sockaddr_in sa;
    int fd;

    if (make_addr(&sa, ip, port) != 0)
        return 0;
    fd = connect_timeout(&sa, CONNECT_TIMEOUT_MS);
    if (fd < 0)
        return 0;
    close(fd);
    return 1;
}

/* Simple HTTP/1.0 GET; returns bytes read into body, or -1 on connect failure. */
static int http_get(const struct sockaddr_in *base, const char *host,
                    const char *path, char *body, size_t body_len)
{
    struct sockaddr_in sa;
    char req[256];
    size_t total = 0;
    ssize_t n;
    int fd;

    sa = *base;
    sa.sin_port = htons(HTTP_PORT);
    fd = connect_timeout(&sa, CONNECT_TIMEOUT_MS);
    if (fd < 0)
        return -1;

    snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: iot-telemetry/1.0\r\n"
             "Connection: close\r\n\r\n",
             path, host);
    if (send(fd, req, strlen(req), 0) < 0) {
        close(fd);
        return -1;
    }

    while (total + 1 < body_len) {
        n = recv(fd, body + total, body_len - total - 1, 0);
        if (n <= 0)
            break;
        total += (size_t)n;
    }
    body[total] = '\0';
    close(fd);
    return (int)total;
}

/* Resolves an IPv4 address for name; returns 1 on success. */
static int resolve_ipv4(const char *name, struct sockaddr_in *out)
{
    struct addrinfo hints, *res = NULL;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(name, "80", &hints, &res);
    if (rc != 0 || res == NULL)
        return 0;
    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 1;
}

static void check_external(const char *name)
{
    struct sockaddr_in sa;
    char ipstr[INET_ADDRSTRLEN], line[128], body[512];
    int got;

    if (!resolve_ipv4(name, &sa)) {
        snprintf(line, sizeof line, "dns host=%s result=none", name);
        append_line(line);
        return;
    }
    inet_ntop(AF_INET, &sa.sin_addr, ipstr, sizeof ipstr);
    snprintf(line, sizeof line, "dns host=%s addr=%s", name, ipstr);
    append_line(line);

    got = http_get(&sa, name, "/", body, sizeof body);
    snprintf(line, sizeof line, "http host=%s bytes=%d", name, got);
    append_line(line);
}

/* ---------- sensor readings and CPU work ---------- */

static void sample_and_summarize(unsigned int cycle, double *first_temp, double *first_hum)
{
    double temps[READINGS], hums[READINGS];
    char line[64], blob[1024], stat[160];
    double tsum = 0, hsum = 0, tvar = 0, hvar = 0, tmean, hmean;
    unsigned short crc;
    int i, count = 0;

    blob[0] = '\0';
    for (i = 0; i < READINGS; i++) {
        double t = 18.0 + (rng_next() % 1500) / 100.0;
        double h = 30.0 + (rng_next() % 4000) / 100.0;
        double pt = 0, ph = 0;

        snprintf(line, sizeof line, "temp=%.2f hum=%.2f", t, h);
        if (sscanf(line, "temp=%lf hum=%lf", &pt, &ph) == 2) {
            temps[count] = pt;
            hums[count] = ph;
            count++;
        }
        strncat(blob, line, sizeof blob - strlen(blob) - 2);
        strcat(blob, "\n");
    }

    for (i = 0; i < count; i++) {
        tsum += temps[i];
        hsum += hums[i];
    }
    tmean = tsum / count;
    hmean = hsum / count;
    for (i = 0; i < count; i++) {
        tvar += (temps[i] - tmean) * (temps[i] - tmean);
        hvar += (hums[i] - hmean) * (hums[i] - hmean);
    }
    tvar /= count;
    hvar /= count;

    crc = checksum16((const unsigned char *)blob, strlen(blob));
    snprintf(stat, sizeof stat,
             "stat cycle=%u tmean=%.2f tvar=%.2f hmean=%.2f hvar=%.2f crc=%04x",
             cycle, tmean, tvar, hmean, hvar, crc);
    append_line(stat);

    *first_temp = temps[0];
    *first_hum = hums[0];
}

/* ---------- main ---------- */

int main(void)
{
    struct state st;
    struct sockaddr_in sa;
    char line[160], body[256];
    long start = now_sec();
    long deadline = start + RUN_SECONDS;
    long remaining;
    unsigned int i;
    double t0 = 0, h0 = 0;
    unsigned short crc;
    unsigned int lines;

    rng_state = (unsigned int)start ^ (unsigned int)getpid() ^ (unsigned int)VARIATION_SEED;
    if (rng_state == 0)
        rng_state = 1;

    load_state(&st);
    append_line("boot telemetry client");

    while (now_sec() < deadline) {
        st.cycles++;
        st.seq++;

        /* Heartbeat to the controller and missed-reply tracking */
        if (heartbeat(INTERNAL_HOSTS[0], st.seq)) {
            st.missed = 0;
        } else {
            st.missed++;
            snprintf(line, sizeof line, "hb missed=%u seq=%u", st.missed, st.seq);
            append_line(line);
            if (st.missed >= MAX_MISSED)
                append_line("warn controller silent");
        }

        /* Sensor readings, parsing and statistics */
        sample_and_summarize(st.cycles, &t0, &h0);

        /* UDP telemetry and TCP attempts to internal addresses */
        for (i = 0; i < N_INTERNAL; i++) {
            send_telemetry(INTERNAL_HOSTS[i], st.seq, t0, h0);
            snprintf(line, sizeof line, "tcp host=%s port=%d ok=%d",
                     INTERNAL_HOSTS[i], TCP_PROBE_PORT,
                     tcp_probe(INTERNAL_HOSTS[i], TCP_PROBE_PORT));
            append_line(line);
        }

        /* Simple HTTP request to the local gateway */
        if (make_addr(&sa, INTERNAL_HOSTS[2], HTTP_PORT) == 0) {
            int got = http_get(&sa, INTERNAL_HOSTS[2], "/status", body, sizeof body);
            snprintf(line, sizeof line, "http host=%s bytes=%d", INTERNAL_HOSTS[2], got);
            append_line(line);
        }

        /* External DNS lookups and HTTP GETs, every third cycle */
        if (st.cycles % 3 == 1) {
            for (i = 0; i < N_EXTERNAL; i++)
                check_external(EXTERNAL_HOSTS[i]);
        }

        /* Disk housekeeping: rotate, read back, occasionally delete the rotated log */
        rotate_log_if_needed();
        lines = read_back_log(&crc);
        snprintf(line, sizeof line, "readback lines=%u crc=%04x", lines, crc);
        append_line(line);
        if (st.cycles % 5 == 0)
            remove(LOG_ROTATE_PATH);

        save_state(&st);

        /* Sleep, clipped so the total run stays near RUN_SECONDS */
        remaining = deadline - now_sec();
        if (remaining > SLEEP_SECONDS)
            sleep(SLEEP_SECONDS);
        else if (remaining > 0)
            sleep((unsigned int)remaining);
    }

    append_line("shutdown telemetry client");
    save_state(&st);
    return 0;
}
