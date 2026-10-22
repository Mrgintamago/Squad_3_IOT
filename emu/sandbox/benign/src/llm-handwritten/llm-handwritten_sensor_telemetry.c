/* Benign IoT task: read simulated sensors, log readings to /tmp, send UDP telemetry and HTTP checks. */
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static const char *internal[] = {"172.50.0.1", "172.50.0.2", "192.168.1.1"};
static const char *external[] = {"www.google.com", "www.bing.com", "example.com"};

static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t len, int sec)
{
	int fl = fcntl(fd, F_GETFL, 0);
	fcntl(fd, F_SETFL, fl | O_NONBLOCK);
	if (connect(fd, sa, len) == 0)
		goto done;
	fd_set w;
	FD_ZERO(&w);
	FD_SET(fd, &w);
	struct timeval tv = {sec, 0};
	if (select(fd + 1, 0, &w, 0, &tv) <= 0)
		return -1;
	int err = 0;
	socklen_t el = sizeof(err);
	getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
	if (err)
		return -1;
done:
	fcntl(fd, F_SETFL, fl);
	return 0;
}

static void send_udp(const char *ip, int port, const char *msg)
{
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd < 0)
		return;
	struct sockaddr_in a = {0};
	a.sin_family = AF_INET;
	a.sin_port = htons(port);
	inet_pton(AF_INET, ip, &a.sin_addr);
	sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&a, sizeof(a));
	close(fd);
}

static void http_get(const char *host)
{
	struct addrinfo hints = {0}, *res = 0;
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	if (getaddrinfo(host, "80", &hints, &res) != 0 || !res)
		return;
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd >= 0 && connect_timeout(fd, res->ai_addr, res->ai_addrlen, 2) == 0) {
		char req[256], buf[512];
		snprintf(req, sizeof(req), "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: sensor/1.0\r\n\r\n", host);
		send(fd, req, strlen(req), 0);
		struct timeval tv = {2, 0};
		setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
		while (recv(fd, buf, sizeof(buf), 0) > 0)
			;
	}
	if (fd >= 0)
		close(fd);
	freeaddrinfo(res);
}

int main(void)
{
	mkdir("/tmp/sensor", 0755);
	srand((unsigned)time(0));
	double temp = 22.0, hum = 45.0, sum = 0;
	time_t start = time(0);
	for (int it = 0; time(0) - start < 120; it++) {
		temp += (rand() % 21 - 10) / 50.0;
		hum += (rand() % 21 - 10) / 40.0;
		sum += temp;
		FILE *f = fopen("/tmp/sensor/readings.csv", "a");
		if (f) {
			fprintf(f, "%ld,%.2f,%.2f\n", (long)time(0), temp, hum);
			fclose(f);
		}
		char msg[128];
		snprintf(msg, sizeof(msg), "{\"id\":\"node-7\",\"seq\":%d,\"t\":%.2f,\"h\":%.2f,\"avg\":%.2f}",
			 it, temp, hum, sum / (it + 1));
		send_udp(internal[it % 3], 5683, msg);
		if (it % 5 == 0)
			http_get(external[(it / 5) % 3]);
		if (it % 10 == 9) {
			struct stat st;
			if (stat("/tmp/sensor/readings.csv", &st) == 0 && st.st_size > 4096)
				rename("/tmp/sensor/readings.csv", "/tmp/sensor/readings.old");
		}
		sleep(1);
	}
	unlink("/tmp/sensor/readings.old");
	return 0;
}
