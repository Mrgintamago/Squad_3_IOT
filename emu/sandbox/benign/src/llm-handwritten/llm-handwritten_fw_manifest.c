/* Benign IoT task: check for a firmware update by fetching only a manifest, verify a local checksum, never flash. */
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

static uint32_t crc32(const unsigned char *p, size_t n, uint32_t c)
{
	c = ~c;
	while (n--) {
		c ^= *p++;
		for (int k = 0; k < 8; k++)
			c = (c >> 1) ^ (0xEDB88320u & -(c & 1));
	}
	return ~c;
}

static uint32_t file_crc(const char *path)
{
	unsigned char buf[2048];
	uint32_t c = 0;
	int fd = open(path, O_RDONLY);
	if (fd < 0)
		return 0;
	ssize_t n;
	while ((n = read(fd, buf, sizeof(buf))) > 0)
		c = crc32(buf, n, c);
	close(fd);
	return c;
}

static int fetch(const char *host, const char *ip, const char *path, char *out, size_t cap)
{
	struct addrinfo hints = {0}, *res = 0;
	struct sockaddr_in a = {0};
	const struct sockaddr *sa;
	socklen_t len;
	if (ip) {
		a.sin_family = AF_INET;
		a.sin_port = htons(80);
		inet_pton(AF_INET, ip, &a.sin_addr);
		sa = (struct sockaddr *)&a;
		len = sizeof(a);
	} else {
		hints.ai_family = AF_INET;
		hints.ai_socktype = SOCK_STREAM;
		if (getaddrinfo(host, "80", &hints, &res) != 0 || !res)
			return -1;
		sa = res->ai_addr;
		len = res->ai_addrlen;
	}
	int fd = socket(AF_INET, SOCK_STREAM, 0), got = -1;
	struct timeval tv = {2, 0};
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	if (fd >= 0 && connect(fd, sa, len) == 0) {
		char req[256];
		int r = snprintf(req, sizeof(req), "GET %s HTTP/1.0\r\nHost: %s\r\n\r\n", path, host);
		send(fd, req, r, 0);
		got = 0;
		ssize_t n;
		while (got < (int)cap - 1 && (n = recv(fd, out + got, cap - 1 - got, 0)) > 0)
			got += n;
		out[got] = 0;
	}
	if (fd >= 0)
		close(fd);
	if (res)
		freeaddrinfo(res);
	return got;
}

int main(void)
{
	const char *ips[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
	const char *hosts[] = {"www.google.com", "www.bing.com", "example.com"};
	char body[8192];
	FILE *f = fopen("/tmp/fw_current.bin", "w");
	if (f) {
		for (int i = 0; i < 64 * 1024; i++)
			fputc((i * 2654435761u) >> 24, f);
		fclose(f);
	}
	time_t start = time(0);
	for (int it = 0; time(0) - start < 120; it++) {
		uint32_t crc = file_crc("/tmp/fw_current.bin");
		int n = fetch(ips[it % 3], ips[it % 3], "/firmware/manifest.json", body, sizeof(body));
		if (n <= 0)
			n = fetch(hosts[it % 3], 0, "/", body, sizeof(body));
		FILE *l = fopen("/tmp/fw_check.log", "a");
		if (l) {
			fprintf(l, "%ld check=%d local_crc=%08x manifest_bytes=%d update=%s\n", (long)time(0), it, crc, n,
				(n > 0 && strstr(body, "\"version\"")) ? "maybe" : "no");
			fclose(l);
		}
		sleep(4);
	}
	unlink("/tmp/fw_current.bin");
	return 0;
}
