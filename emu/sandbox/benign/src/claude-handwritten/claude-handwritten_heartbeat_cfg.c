/* Benign IoT task: send heartbeats to a controller, track missed replies, keep a small config file in sync. */
#include <arpa/inet.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define CFG "/tmp/node.conf"

struct cfg {
	int interval_ms, retries, missed;
	char name[32];
};

static void cfg_load(struct cfg *c)
{
	FILE *f = fopen(CFG, "r");
	c->interval_ms = 500;
	c->retries = 3;
	c->missed = 0;
	strcpy(c->name, "node-3");
	if (!f)
		return;
	char k[32], v[64];
	while (fscanf(f, "%31[^=]=%63s\n", k, v) == 2) {
		if (!strcmp(k, "interval_ms"))
			c->interval_ms = atoi(v);
		else if (!strcmp(k, "retries"))
			c->retries = atoi(v);
		else if (!strcmp(k, "missed"))
			c->missed = atoi(v);
		else if (!strcmp(k, "name"))
			snprintf(c->name, sizeof(c->name), "%s", v);
	}
	fclose(f);
}

static void cfg_save(const struct cfg *c)
{
	FILE *f = fopen(CFG ".new", "w");
	if (!f)
		return;
	fprintf(f, "name=%s\ninterval_ms=%d\nretries=%d\nmissed=%d\n", c->name, c->interval_ms, c->retries, c->missed);
	fclose(f);
	rename(CFG ".new", CFG);
}

static int heartbeat(const char *ip, const char *name, int seq)
{
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd < 0)
		return 0;
	struct sockaddr_in a = {0};
	a.sin_family = AF_INET;
	a.sin_port = htons(9999);
	inet_pton(AF_INET, ip, &a.sin_addr);
	char msg[64], buf[64];
	int n = snprintf(msg, sizeof(msg), "HB %s %d %ld", name, seq, (long)time(0));
	struct timeval tv = {0, 300000};
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	sendto(fd, msg, n, 0, (struct sockaddr *)&a, sizeof(a));
	int ok = recv(fd, buf, sizeof(buf), 0) > 0;
	close(fd);
	return ok;
}

int main(void)
{
	const char *ips[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
	const char *hosts[] = {"www.google.com", "www.bing.com", "example.com"};
	struct cfg c;
	cfg_load(&c);
	cfg_save(&c);
	time_t start = time(0);
	for (int seq = 0; time(0) - start < 120; seq++) {
		cfg_load(&c);
		if (!heartbeat(ips[seq % 3], c.name, seq))
			c.missed++;
		if (seq % 20 == 19) {
			struct addrinfo hints = {0}, *res = 0;
			hints.ai_family = AF_INET;
			hints.ai_socktype = SOCK_DGRAM;
			if (getaddrinfo(hosts[(seq / 20) % 3], "123", &hints, &res) == 0)
				freeaddrinfo(res);
			c.interval_ms = c.missed > c.retries ? 1000 : 500;
		}
		cfg_save(&c);
		usleep(c.interval_ms * 1000);
	}
	unlink(CFG);
	return 0;
}
