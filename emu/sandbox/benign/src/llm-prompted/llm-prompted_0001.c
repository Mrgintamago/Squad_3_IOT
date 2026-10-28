#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define LOG "/tmp/devlog/system.log"
#define MARK "/tmp/devlog/synced.off"

static const char *SERVERS[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *CLOUD[] = {"www.google.com", "www.bing.com", "example.com"};

static int tcp_connect(const struct sockaddr *sa, socklen_t len)
{
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
		return -1;
	fcntl(fd, F_SETFL, O_NONBLOCK);
	connect(fd, sa, len);
	fd_set w;
	FD_ZERO(&w);
	FD_SET(fd, &w);
	struct timeval tv = {1, 200000};
	int err = -1;
	socklen_t el = sizeof(err);
	if (select(fd + 1, NULL, &w, NULL, &tv) == 1)
		getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
	if (err != 0) {
		close(fd);
		return -1;
	}
	fcntl(fd, F_SETFL, 0);
	return fd;
}

static void upload(const struct sockaddr *sa, socklen_t len, const char *host, const char *body, size_t n)
{
	int fd = tcp_connect(sa, len);
	if (fd < 0)
		return;
	char hdr[200];
	int h = snprintf(hdr, sizeof(hdr), "PUT /logs/dev01 HTTP/1.1\r\nHost: %s\r\nContent-Length: %zu\r\n\r\n", host, n);
	send(fd, hdr, h, 0);
	send(fd, body, n, 0);
	close(fd);
}

static long read_mark(void)
{
	long v = 0;
	FILE *f = fopen(MARK, "r");
	if (f) {
		if (fscanf(f, "%ld", &v) != 1)
			v = 0;
		fclose(f);
	}
	return v;
}

static void write_mark(long v)
{
	FILE *f = fopen(MARK ".new", "w");
	if (!f)
		return;
	fprintf(f, "%ld\n", v);
	fclose(f);
	rename(MARK ".new", MARK);
}

static unsigned adler32(const unsigned char *p, size_t n)
{
	unsigned a = 1, b = 0;
	for (size_t i = 0; i < n; i++) {
		a = (a + p[i]) % 65521;
		b = (b + a) % 65521;
	}
	return (b << 16) | a;
}

int main(void)
{
	static const char *facility[] = {"kernel", "netifd", "dnsmasq", "dropbear", "uhttpd", "app"};
	static const char *text[] = {"link state up", "lease renewed", "query cached", "session opened", "GET /status 200",
				     "sensor poll ok", "watchdog kick"};
	mkdir("/tmp/devlog", 0755);
	time_t start = time(NULL);
	unsigned seq = 0;
	while (time(NULL) - start < 120) {
		FILE *f = fopen(LOG, "a");
		if (f) {
			fprintf(f, "%ld %s[%u]: %s\n", (long)time(NULL), facility[seq % 6], 100 + seq % 37, text[seq % 7]);
			fclose(f);
		}
		seq++;
		if (seq % 5 == 0) {
			long off = read_mark();
			int fd = open(LOG, O_RDONLY);
			char buf[2048];
			ssize_t n = 0;
			if (fd >= 0) {
				lseek(fd, off, SEEK_SET);
				n = read(fd, buf, sizeof(buf));
				close(fd);
			}
			if (n > 0) {
				struct sockaddr_in a;
				memset(&a, 0, sizeof(a));
				a.sin_family = AF_INET;
				a.sin_port = htons(8080);
				const char *ip = SERVERS[(seq / 5) % 3];
				inet_pton(AF_INET, ip, &a.sin_addr);
				upload((struct sockaddr *)&a, sizeof(a), ip, buf, n);
				struct addrinfo hints, *res = NULL;
				memset(&hints, 0, sizeof(hints));
				hints.ai_family = AF_INET;
				hints.ai_socktype = SOCK_STREAM;
				if (getaddrinfo(CLOUD[(seq / 5) % 3], "80", &hints, &res) == 0 && res) {
					upload(res->ai_addr, res->ai_addrlen, CLOUD[(seq / 5) % 3], buf, n);
					freeaddrinfo(res);
				}
				printf("sync %ld bytes adler=%08x\n", (long)n, adler32((unsigned char *)buf, n));
				write_mark(off + n);
			}
		}
		struct stat st;
		if (stat(LOG, &st) == 0 && st.st_size > 6000) {
			rename(LOG, LOG ".1");
			write_mark(0);
			unlink(LOG ".1");
		}
		usleep(800000);
	}
	return 0;
}
