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

/* MQTT-like publisher: queue messages on disk, flush them in batches to a broker. */
#define QUEUE "/tmp/mq/queue.dat"
#define MAXMSG 96

static const char *BROKERS[] = {"192.168.1.1", "172.50.0.1", "172.50.0.2"};
static const char *REST[] = {"www.bing.com", "example.com", "www.google.com"};

static int open_tcp(const struct sockaddr *sa, socklen_t len)
{
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
		return -1;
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
	if (e) {
		close(fd);
		return -1;
	}
	fcntl(fd, F_SETFL, 0);
	return fd;
}

/* minimal MQTT 3.1.1 CONNECT + PUBLISH (QoS 0) frames */
static int put_str(unsigned char *p, const char *s)
{
	int n = strlen(s);
	p[0] = n >> 8;
	p[1] = n & 0xff;
	memcpy(p + 2, s, n);
	return n + 2;
}

static void flush_batch(char msgs[][MAXMSG], int count, int round)
{
	struct sockaddr_in a;
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons(1883);
	inet_pton(AF_INET, BROKERS[round % 3], &a.sin_addr);
	int fd = open_tcp((struct sockaddr *)&a, sizeof(a));
	if (fd >= 0) {
		unsigned char pkt[256];
		int n = 0;
		unsigned char vh[64];
		int v = put_str(vh, "MQTT");
		vh[v++] = 4;
		vh[v++] = 2;
		vh[v++] = 0;
		vh[v++] = 30;
		v += put_str(vh + v, "dev-2c1b");
		pkt[n++] = 0x10;
		pkt[n++] = v;
		memcpy(pkt + n, vh, v);
		n += v;
		send(fd, pkt, n, 0);
		for (int i = 0; i < count; i++) {
			n = 0;
			int tl = put_str(vh, "sensors/batch");
			int ml = strlen(msgs[i]);
			pkt[n++] = 0x30;
			pkt[n++] = tl + ml;
			memcpy(pkt + n, vh, tl);
			n += tl;
			memcpy(pkt + n, msgs[i], ml);
			n += ml;
			send(fd, pkt, n, 0);
		}
		close(fd);
		return;
	}
	/* fallback: HTTP POST of the batch to a cloud endpoint */
	struct addrinfo h, *res = NULL;
	memset(&h, 0, sizeof(h));
	h.ai_family = AF_INET;
	h.ai_socktype = SOCK_STREAM;
	if (getaddrinfo(REST[round % 3], "80", &h, &res) != 0 || !res)
		return;
	fd = open_tcp(res->ai_addr, res->ai_addrlen);
	if (fd >= 0) {
		char hdr[160];
		int len = 0;
		for (int i = 0; i < count; i++)
			len += strlen(msgs[i]) + 1;
		int k = snprintf(hdr, sizeof(hdr), "POST /ingest HTTP/1.1\r\nHost: %s\r\nContent-Length: %d\r\n\r\n",
				 REST[round % 3], len);
		send(fd, hdr, k, 0);
		for (int i = 0; i < count; i++) {
			send(fd, msgs[i], strlen(msgs[i]), 0);
			send(fd, "\n", 1, 0);
		}
		close(fd);
	}
	freeaddrinfo(res);
}

int main(void)
{
	mkdir("/tmp/mq", 0755);
	srand(0x2c1b6956);
	time_t start = time(NULL);
	int seq = 0, round = 0;
	while (time(NULL) - start < 120) {
		FILE *q = fopen(QUEUE, "a");
		if (q) {
			fprintf(q, "{\"seq\":%d,\"ts\":%ld,\"v\":%d}\n", seq, (long)time(NULL), rand() % 1000);
			fclose(q);
		}
		seq++;
		if (seq % 8 == 0) {
			char msgs[16][MAXMSG];
			int count = 0;
			q = fopen(QUEUE, "r");
			while (q && count < 16 && fgets(msgs[count], MAXMSG, q)) {
				msgs[count][strcspn(msgs[count], "\n")] = 0;
				count++;
			}
			if (q)
				fclose(q);
			flush_batch(msgs, count, round++);
			unlink(QUEUE);
		}
		usleep(600000);
	}
	return 0;
}
