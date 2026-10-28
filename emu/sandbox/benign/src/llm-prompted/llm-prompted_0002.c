#include <arpa/inet.h>
#include <ctype.h>
#include <fcntl.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* Firmware update check: download only the manifest, compare with the running version, log the result. */
static const char *MIRRORS[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *CDN[] = {"example.com", "www.bing.com", "www.google.com"};
#define CUR "/tmp/fw/current.txt"
#define CHECKLOG "/tmp/fw/check.log"

static int dial(const struct sockaddr *sa, socklen_t len)
{
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
		return -1;
	fcntl(fd, F_SETFL, O_NONBLOCK);
	connect(fd, sa, len);
	fd_set w;
	FD_ZERO(&w);
	FD_SET(fd, &w);
	struct timeval tv = {2, 0};
	int e = 1;
	socklen_t el = sizeof(e);
	if (select(fd + 1, NULL, &w, NULL, &tv) == 1)
		getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &el);
	if (e) {
		close(fd);
		return -1;
	}
	fcntl(fd, F_SETFL, 0);
	struct timeval rt = {2, 0};
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &rt, sizeof(rt));
	return fd;
}

static int fetch_manifest(const struct sockaddr *sa, socklen_t len, const char *host, char *out, int cap)
{
	int fd = dial(sa, len);
	if (fd < 0)
		return -1;
	char req[200];
	int n = snprintf(req, sizeof(req), "GET /fw/manifest.txt HTTP/1.0\r\nHost: %s\r\n\r\n", host);
	send(fd, req, n, 0);
	int got = 0, r;
	while (got < cap - 1 && (r = recv(fd, out + got, cap - 1 - got, 0)) > 0)
		got += r;
	out[got > 0 ? got : 0] = 0;
	close(fd);
	return got;
}

static int version_cmp(const char *a, const char *b)
{
	while (*a || *b) {
		long x = strtol(a, (char **)&a, 10), y = strtol(b, (char **)&b, 10);
		if (x != y)
			return x < y ? -1 : 1;
		if (*a == '.')
			a++;
		if (*b == '.')
			b++;
		if (!isdigit((unsigned char)*a) && !isdigit((unsigned char)*b))
			break;
	}
	return 0;
}

int main(void)
{
	mkdir("/tmp/fw", 0755);
	FILE *c = fopen(CUR, "w");
	if (c) {
		fputs("version=1.4.2\nbuild=20250911\n", c);
		fclose(c);
	}
	char cur[32] = "1.4.2";
	time_t start = time(NULL);
	int round = 0;
	while (time(NULL) - start < 120) {
		char manifest[1024], newest[32] = "";
		struct sockaddr_in a;
		memset(&a, 0, sizeof(a));
		a.sin_family = AF_INET;
		a.sin_port = htons(80);
		inet_pton(AF_INET, MIRRORS[round % 3], &a.sin_addr);
		int got = fetch_manifest((struct sockaddr *)&a, sizeof(a), MIRRORS[round % 3], manifest, sizeof(manifest));
		if (got <= 0) {
			struct addrinfo h, *res = NULL;
			memset(&h, 0, sizeof(h));
			h.ai_family = AF_INET;
			h.ai_socktype = SOCK_STREAM;
			if (getaddrinfo(CDN[round % 3], "80", &h, &res) == 0 && res) {
				got = fetch_manifest(res->ai_addr, res->ai_addrlen, CDN[round % 3], manifest, sizeof(manifest));
				freeaddrinfo(res);
			}
		}
		char *v = got > 0 ? strstr(manifest, "version=") : NULL;
		if (v)
			sscanf(v + 8, "%31[0-9.]", newest);
		FILE *in = fopen(CUR, "r");
		char line[64];
		while (in && fgets(line, sizeof(line), in))
			if (!strncmp(line, "version=", 8))
				sscanf(line + 8, "%31[0-9.]", cur);
		if (in)
			fclose(in);
		FILE *l = fopen(CHECKLOG, "a");
		if (l) {
			fprintf(l, "%ld round=%d mirror=%s current=%s latest=%s update=%s\n", (long)time(NULL), round,
				MIRRORS[round % 3], cur, newest[0] ? newest : "?",
				newest[0] && version_cmp(newest, cur) > 0 ? "available" : "no");
			fclose(l);
		}
		struct stat st;
		if (stat(CHECKLOG, &st) == 0 && st.st_size > 3000)
			unlink(CHECKLOG);
		round++;
		sleep(5);
	}
	return 0;
}
