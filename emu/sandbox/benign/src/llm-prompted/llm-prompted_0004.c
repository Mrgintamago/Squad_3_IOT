#include <arpa/inet.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* CoAP-like gateway: poll child devices over UDP, keep a status table on disk, report upstream. */
static const char *CHILDREN[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *UPSTREAM[] = {"example.com", "www.google.com", "www.bing.com"};
#define TABLE "/tmp/gw/status.tbl"

struct child {
	int sent, answered;
	double rtt_sum;
};

static int coap_get(int fd, const char *ip, unsigned short mid, double *rtt)
{
	unsigned char pkt[32] = {0x40, 0x01, mid >> 8, mid & 0xff, 0xb6, 's', 't', 'a', 't', 'u', 's'};
	struct sockaddr_in a;
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons(5683);
	inet_pton(AF_INET, ip, &a.sin_addr);
	struct timespec t0, t1;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	sendto(fd, pkt, 11, 0, (struct sockaddr *)&a, sizeof(a));
	unsigned char buf[128];
	ssize_t n = recvfrom(fd, buf, sizeof(buf), 0, NULL, NULL);
	clock_gettime(CLOCK_MONOTONIC, &t1);
	*rtt = (t1.tv_sec - t0.tv_sec) * 1000.0 + (t1.tv_nsec - t0.tv_nsec) / 1e6;
	return n > 4 && buf[2] == pkt[2] && buf[3] == pkt[3];
}

static void report(const char *host, const char *body)
{
	struct addrinfo h, *res = NULL;
	memset(&h, 0, sizeof(h));
	h.ai_family = AF_INET;
	h.ai_socktype = SOCK_DGRAM;
	if (getaddrinfo(host, "5683", &h, &res) != 0 || !res)
		return;
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd >= 0) {
		sendto(fd, body, strlen(body), 0, res->ai_addr, res->ai_addrlen);
		close(fd);
	}
	freeaddrinfo(res);
}

int main(void)
{
	mkdir("/tmp/gw", 0755);
	struct child st[3];
	memset(st, 0, sizeof(st));
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	struct timeval tv = {0, 700000};
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	unsigned short mid = 0x89de;
	time_t start = time(NULL);
	int round = 0;
	while (time(NULL) - start < 120) {
		for (int i = 0; i < 3; i++) {
			double rtt = 0;
			st[i].sent++;
			if (coap_get(fd, CHILDREN[i], mid++, &rtt)) {
				st[i].answered++;
				st[i].rtt_sum += rtt;
			}
		}
		FILE *f = fopen(TABLE ".tmp", "w");
		if (f) {
			for (int i = 0; i < 3; i++)
				fprintf(f, "%s sent=%d ok=%d avg_rtt=%.1f\n", CHILDREN[i], st[i].sent, st[i].answered,
					st[i].answered ? st[i].rtt_sum / st[i].answered : -1.0);
			fclose(f);
			rename(TABLE ".tmp", TABLE);
		}
		if (++round % 5 == 0) {
			char body[256] = "", line[96];
			FILE *in = fopen(TABLE, "r");
			while (in && fgets(line, sizeof(line), in) && strlen(body) + strlen(line) < sizeof(body))
				strcat(body, line);
			if (in)
				fclose(in);
			report(UPSTREAM[(round / 5) % 3], body);
		}
		sleep(2);
	}
	close(fd);
	unlink(TABLE);
	return 0;
}
