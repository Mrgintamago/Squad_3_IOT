#include <arpa/inet.h>
#include <fcntl.h>
#include <math.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static const char *LAN[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *WAN[] = {"www.google.com", "www.bing.com", "example.com"};

static int connect_to(const struct sockaddr *sa, socklen_t len, int ms)
{
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
		return -1;
	fcntl(fd, F_SETFL, O_NONBLOCK);
	connect(fd, sa, len);
	fd_set w;
	FD_ZERO(&w);
	FD_SET(fd, &w);
	struct timeval tv = {ms / 1000, (ms % 1000) * 1000};
	int err = 1;
	socklen_t el = sizeof(err);
	if (select(fd + 1, NULL, &w, NULL, &tv) == 1)
		getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
	if (err) {
		close(fd);
		return -1;
	}
	fcntl(fd, F_SETFL, 0);
	return fd;
}

static void udp_send(const char *ip, int port, const char *msg)
{
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd < 0)
		return;
	struct sockaddr_in a;
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons(port);
	inet_pton(AF_INET, ip, &a.sin_addr);
	sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&a, sizeof(a));
	close(fd);
}

static void http_get(const char *host)
{
	struct addrinfo hints, *res = NULL;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	if (getaddrinfo(host, "80", &hints, &res) != 0 || !res)
		return;
	int fd = connect_to(res->ai_addr, res->ai_addrlen, 1500);
	freeaddrinfo(res);
	if (fd < 0)
		return;
	char req[160];
	int n = snprintf(req, sizeof(req), "GET /time HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n", host);
	send(fd, req, n, 0);
	struct timeval tv = {1, 0};
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	char buf[512];
	recv(fd, buf, sizeof(buf), 0);
	close(fd);
}

int main(void)
{
	mkdir("/tmp/sensors", 0755);
	srand((unsigned)time(NULL) ^ 0xc8b9);
	double t_sum = 0, t_sq = 0, h_sum = 0;
	int n = 0;
	time_t start = time(NULL);
	while (time(NULL) - start < 120) {
		double temp = 22.0 + 4.0 * sin(n / 9.0) + (rand() % 100) / 100.0;
		double hum = 48.0 + 10.0 * cos(n / 13.0) + (rand() % 50) / 50.0;
		n++;
		t_sum += temp;
		t_sq += temp * temp;
		h_sum += hum;
		FILE *f = fopen("/tmp/sensors/readings.csv", "a");
		if (f) {
			fprintf(f, "%ld,%.2f,%.2f\n", (long)time(NULL), temp, hum);
			fclose(f);
		}
		char msg[128];
		double mean = t_sum / n, var = t_sq / n - mean * mean;
		snprintf(msg, sizeof(msg), "{\"n\":%d,\"t\":%.2f,\"h\":%.2f,\"tm\":%.2f,\"tsd\":%.3f}", n, temp, hum, mean,
			 var > 0 ? sqrt(var) : 0.0);
		udp_send(LAN[n % 3], 5683, msg);
		if (n % 6 == 0) {
			struct sockaddr_in a;
			memset(&a, 0, sizeof(a));
			a.sin_family = AF_INET;
			a.sin_port = htons(80);
			inet_pton(AF_INET, LAN[(n / 6) % 3], &a.sin_addr);
			int fd = connect_to((struct sockaddr *)&a, sizeof(a), 1000);
			if (fd >= 0) {
				char req[256];
				int k = snprintf(req, sizeof(req), "POST /telemetry HTTP/1.1\r\nHost: %s\r\nContent-Length: %zu\r\n\r\n%s",
						 LAN[(n / 6) % 3], strlen(msg), msg);
				send(fd, req, k, 0);
				close(fd);
			}
		}
		if (n % 10 == 0)
			http_get(WAN[(n / 10) % 3]);
		if (n % 25 == 0) {
			FILE *in = fopen("/tmp/sensors/readings.csv", "r");
			long lines = 0;
			char line[96];
			while (in && fgets(line, sizeof(line), in))
				lines++;
			if (in)
				fclose(in);
			if (lines > 40) {
				rename("/tmp/sensors/readings.csv", "/tmp/sensors/readings.old");
				unlink("/tmp/sensors/readings.old");
			}
		}
		usleep(900000);
	}
	printf("samples=%d mean_t=%.2f mean_h=%.2f\n", n, n ? t_sum / n : 0, n ? h_sum / n : 0);
	return 0;
}
