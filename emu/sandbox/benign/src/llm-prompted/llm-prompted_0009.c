#include <arpa/inet.h>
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

/* Config sync: parse key=value config, bump a revision, write it back atomically, push/pull with a server. */
#define CFG "/tmp/cfgsync/device.conf"
static const char *SRV[] = {"192.168.1.1", "172.50.0.2", "172.50.0.1"};
static const char *CLOUD[] = {"www.google.com", "example.com", "www.bing.com"};

struct cfg {
	char name[32];
	int interval, revision, verbose;
	unsigned checksum;
};

static unsigned djb2(const char *s)
{
	unsigned h = 5381;
	while (*s)
		h = h * 33 + (unsigned char)*s++;
	return h;
}

static void cfg_load(struct cfg *c)
{
	FILE *f = fopen(CFG, "r");
	char line[96];
	while (f && fgets(line, sizeof(line), f)) {
		char k[32], v[48];
		if (sscanf(line, "%31[^=]=%47s", k, v) != 2)
			continue;
		if (!strcmp(k, "name"))
			snprintf(c->name, sizeof(c->name), "%s", v);
		else if (!strcmp(k, "interval"))
			c->interval = atoi(v);
		else if (!strcmp(k, "revision"))
			c->revision = atoi(v);
		else if (!strcmp(k, "verbose"))
			c->verbose = atoi(v);
	}
	if (f)
		fclose(f);
}

static int cfg_save(struct cfg *c, char *out, int cap)
{
	int n = snprintf(out, cap, "name=%s\ninterval=%d\nrevision=%d\nverbose=%d\n", c->name, c->interval, c->revision,
			 c->verbose);
	c->checksum = djb2(out);
	FILE *f = fopen(CFG ".new", "w");
	if (f) {
		fputs(out, f);
		fprintf(f, "checksum=%08x\n", c->checksum);
		fclose(f);
		rename(CFG ".new", CFG);
	}
	return n;
}

static void push(const struct sockaddr *sa, socklen_t len, const char *host, const char *body, int n)
{
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
		return;
	fcntl(fd, F_SETFL, O_NONBLOCK);
	connect(fd, sa, len);
	fd_set w;
	FD_ZERO(&w);
	FD_SET(fd, &w);
	struct timeval tv = {1, 0};
	int e = 1;
	socklen_t el = sizeof(e);
	if (select(fd + 1, NULL, &w, NULL, &tv) == 1)
		getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &el);
	if (!e) {
		fcntl(fd, F_SETFL, 0);
		char hdr[160];
		int h = snprintf(hdr, sizeof(hdr), "PUT /config HTTP/1.1\r\nHost: %s\r\nContent-Length: %d\r\n\r\n", host, n);
		send(fd, hdr, h, 0);
		send(fd, body, n, 0);
		struct timeval rt = {1, 0};
		setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &rt, sizeof(rt));
		char buf[256];
		recv(fd, buf, sizeof(buf), 0);
	}
	close(fd);
}

int main(void)
{
	mkdir("/tmp/cfgsync", 0755);
	struct cfg c = {"gw-e589", 5, 0, 0, 0};
	char body[256];
	cfg_save(&c, body, sizeof(body));
	time_t start = time(NULL);
	int round = 0;
	while (time(NULL) - start < 120) {
		memset(&c, 0, sizeof(c));
		cfg_load(&c);
		c.revision++;
		c.verbose = c.revision % 4 == 0;
		c.interval = 3 + c.revision % 3;
		int n = cfg_save(&c, body, sizeof(body));
		struct sockaddr_in a;
		memset(&a, 0, sizeof(a));
		a.sin_family = AF_INET;
		a.sin_port = htons(80);
		inet_pton(AF_INET, SRV[round % 3], &a.sin_addr);
		push((struct sockaddr *)&a, sizeof(a), SRV[round % 3], body, n);
		if (round % 2 == 0) {
			struct addrinfo h, *res = NULL;
			memset(&h, 0, sizeof(h));
			h.ai_family = AF_INET;
			h.ai_socktype = SOCK_STREAM;
			if (getaddrinfo(CLOUD[(round / 2) % 3], "80", &h, &res) == 0 && res) {
				push(res->ai_addr, res->ai_addrlen, CLOUD[(round / 2) % 3], body, n);
				freeaddrinfo(res);
			}
		}
		if (c.verbose)
			printf("rev=%d interval=%d checksum=%08x\n", c.revision, c.interval, c.checksum);
		round++;
		sleep(c.interval);
	}
	unlink(CFG);
	return 0;
}
