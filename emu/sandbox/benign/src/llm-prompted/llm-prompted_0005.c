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

/* Periodic HTTP latency probe with running statistics (min/avg/max/median) stored in /tmp. */
static const char *TARGETS[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1", "www.google.com", "www.bing.com",
				"example.com"};
#define NT 6
#define HIST 32

static double now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}

static double probe(const char *target)
{
	struct addrinfo h, *res = NULL;
	memset(&h, 0, sizeof(h));
	h.ai_family = AF_INET;
	h.ai_socktype = SOCK_STREAM;
	double t0 = now_ms();
	if (getaddrinfo(target, "80", &h, &res) != 0 || !res)
		return -1;
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0) {
		freeaddrinfo(res);
		return -1;
	}
	fcntl(fd, F_SETFL, O_NONBLOCK);
	connect(fd, res->ai_addr, res->ai_addrlen);
	freeaddrinfo(res);
	fd_set w;
	FD_ZERO(&w);
	FD_SET(fd, &w);
	struct timeval tv = {1, 500000};
	int e = 1;
	socklen_t el = sizeof(e);
	if (select(fd + 1, NULL, &w, NULL, &tv) == 1)
		getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &el);
	if (e) {
		close(fd);
		return -1;
	}
	fcntl(fd, F_SETFL, 0);
	char req[128];
	int n = snprintf(req, sizeof(req), "HEAD / HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n", target);
	send(fd, req, n, 0);
	struct timeval rt = {1, 0};
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &rt, sizeof(rt));
	char buf[256];
	ssize_t r = recv(fd, buf, sizeof(buf), 0);
	close(fd);
	return r > 0 ? now_ms() - t0 : -1;
}

static int cmp(const void *a, const void *b)
{
	double x = *(const double *)a, y = *(const double *)b;
	return (x > y) - (x < y);
}

int main(void)
{
	mkdir("/tmp/latency", 0755);
	double hist[NT][HIST];
	int cnt[NT] = {0}, fail[NT] = {0};
	time_t start = time(NULL);
	int i = 0;
	while (time(NULL) - start < 120) {
		int t = i++ % NT;
		double ms = probe(TARGETS[t]);
		if (ms < 0)
			fail[t]++;
		else
			hist[t][cnt[t]++ % HIST] = ms;
		FILE *f = fopen("/tmp/latency/samples.log", "a");
		if (f) {
			fprintf(f, "%ld %s %.1f\n", (long)time(NULL), TARGETS[t], ms);
			fclose(f);
		}
		if (i % NT == 0) {
			FILE *s = fopen("/tmp/latency/stats.txt", "w");
			for (int k = 0; s && k < NT; k++) {
				int m = cnt[k] < HIST ? cnt[k] : HIST;
				double tmp[HIST], sum = 0;
				memcpy(tmp, hist[k], m * sizeof(double));
				qsort(tmp, m, sizeof(double), cmp);
				for (int j = 0; j < m; j++)
					sum += tmp[j];
				fprintf(s, "%-16s ok=%d fail=%d min=%.1f avg=%.1f med=%.1f max=%.1f\n", TARGETS[k], cnt[k],
					fail[k], m ? tmp[0] : 0, m ? sum / m : 0, m ? tmp[m / 2] : 0, m ? tmp[m - 1] : 0);
			}
			if (s)
				fclose(s);
		}
		struct stat st;
		if (stat("/tmp/latency/samples.log", &st) == 0 && st.st_size > 4096) {
			rename("/tmp/latency/samples.log", "/tmp/latency/samples.log.1");
			unlink("/tmp/latency/samples.log.1");
		}
		sleep(2);
	}
	return 0;
}
