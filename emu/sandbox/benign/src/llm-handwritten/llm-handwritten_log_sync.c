/* Benign IoT task: keep a device log in /tmp and periodically upload new lines to a server over TCP/HTTP. */
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define LOG "/tmp/device.log"
#define STATE "/tmp/device.sync"

static int tcp_open(const struct sockaddr *sa, socklen_t len)
{
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
		return -1;
	fcntl(fd, F_SETFL, O_NONBLOCK);
	connect(fd, sa, len);
	fd_set w;
	FD_ZERO(&w);
	FD_SET(fd, &w);
	struct timeval tv = {1, 500000};
	int err = 1;
	socklen_t el = sizeof(err);
	if (select(fd + 1, 0, &w, 0, &tv) == 1)
		getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
	if (err) {
		close(fd);
		return -1;
	}
	fcntl(fd, F_SETFL, 0);
	return fd;
}

static void post(const struct sockaddr *sa, socklen_t len, const char *host, const char *body, size_t n)
{
	int fd = tcp_open(sa, len);
	if (fd < 0)
		return;
	char hdr[256];
	int h = snprintf(hdr, sizeof(hdr), "POST /logs HTTP/1.1\r\nHost: %s\r\nContent-Length: %zu\r\n"
			 "Connection: close\r\n\r\n", host, n);
	send(fd, hdr, h, 0);
	send(fd, body, n, 0);
	struct timeval tv = {1, 0};
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	char buf[256];
	recv(fd, buf, sizeof(buf), 0);
	close(fd);
}

static long load_offset(void)
{
	long off = 0;
	FILE *f = fopen(STATE, "r");
	if (f) {
		if (fscanf(f, "%ld", &off) != 1)
			off = 0;
		fclose(f);
	}
	return off;
}

static void save_offset(long off)
{
	FILE *f = fopen(STATE ".tmp", "w");
	if (!f)
		return;
	fprintf(f, "%ld\n", off);
	fclose(f);
	rename(STATE ".tmp", STATE);
}

int main(void)
{
	static const char *events[] = {"link up", "dhcp renew", "sensor ok", "button pressed", "temp high", "ntp sync"};
	const char *ips[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
	const char *hosts[] = {"www.google.com", "www.bing.com", "example.com"};
	time_t start = time(0);
	for (int it = 0; time(0) - start < 120; it++) {
		FILE *f = fopen(LOG, "a");
		if (f) {
			fprintf(f, "%ld kern.info dev[%d]: %s\n", (long)time(0), getpid(), events[it % 6]);
			fclose(f);
		}
		if (it % 4 == 3) {
			long off = load_offset();
			int fd = open(LOG, O_RDONLY);
			char buf[4096];
			ssize_t n = 0;
			if (fd >= 0) {
				lseek(fd, off, SEEK_SET);
				n = read(fd, buf, sizeof(buf));
				close(fd);
			}
			if (n > 0) {
				struct sockaddr_in a = {0};
				a.sin_family = AF_INET;
				a.sin_port = htons(8080);
				inet_pton(AF_INET, ips[(it / 4) % 3], &a.sin_addr);
				post((struct sockaddr *)&a, sizeof(a), ips[(it / 4) % 3], buf, n);
				struct addrinfo hints = {0}, *res = 0;
				hints.ai_family = AF_INET;
				hints.ai_socktype = SOCK_STREAM;
				const char *h = hosts[(it / 4) % 3];
				if (getaddrinfo(h, "80", &hints, &res) == 0 && res) {
					post(res->ai_addr, res->ai_addrlen, h, buf, n);
					freeaddrinfo(res);
				}
				save_offset(off + n);
			}
		}
		if (it % 30 == 29) {
			rename(LOG, LOG ".1");
			save_offset(0);
		}
		usleep(700000);
	}
	unlink(LOG ".1");
	return 0;
}
