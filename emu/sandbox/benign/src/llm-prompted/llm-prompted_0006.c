#include <arpa/inet.h>
#include <dirent.h>
#include <netdb.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* Log rotation daemon: writes app logs, rotates by size and age, ships rotated summaries via syslog/UDP. */
#define DIR_ "/tmp/logrot"
#define MAX_SIZE 3000
#define MAX_AGE 20
#define KEEP 3

static const char *SYSLOG[] = {"172.50.0.2", "192.168.1.1", "172.50.0.1"};
static const char *NAMES[] = {"www.google.com", "example.com", "www.bing.com"};

static void ship(const char *ip, const char *msg)
{
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd < 0)
		return;
	struct sockaddr_in a;
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons(514);
	inet_pton(AF_INET, ip, &a.sin_addr);
	char line[256];
	int n = snprintf(line, sizeof(line), "<14>logrot: %s", msg);
	sendto(fd, line, n, 0, (struct sockaddr *)&a, sizeof(a));
	close(fd);
}

static void resolve_and_ping(const char *host)
{
	struct addrinfo h, *res = NULL;
	memset(&h, 0, sizeof(h));
	h.ai_family = AF_INET;
	h.ai_socktype = SOCK_STREAM;
	if (getaddrinfo(host, "80", &h, &res) == 0 && res) {
		int fd = socket(AF_INET, SOCK_STREAM, 0);
		struct timeval tv = {1, 0};
		setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
		if (fd >= 0 && connect(fd, res->ai_addr, res->ai_addrlen) == 0)
			send(fd, "GET / HTTP/1.0\r\n\r\n", 18, 0);
		if (fd >= 0)
			close(fd);
		freeaddrinfo(res);
	}
}

static void rotate(int *gen)
{
	char from[64], to[64];
	snprintf(from, sizeof(from), DIR_ "/app.log.%d", KEEP);
	unlink(from);
	for (int i = KEEP - 1; i >= 1; i--) {
		snprintf(from, sizeof(from), DIR_ "/app.log.%d", i);
		snprintf(to, sizeof(to), DIR_ "/app.log.%d", i + 1);
		rename(from, to);
	}
	rename(DIR_ "/app.log", DIR_ "/app.log.1");
	(*gen)++;
	long total = 0;
	int files = 0;
	DIR *d = opendir(DIR_);
	struct dirent *e;
	while (d && (e = readdir(d))) {
		if (strncmp(e->d_name, "app.log", 7))
			continue;
		char p[300];
		struct stat st;
		snprintf(p, sizeof(p), DIR_ "/%s", e->d_name);
		if (stat(p, &st) == 0) {
			total += st.st_size;
			files++;
		}
	}
	if (d)
		closedir(d);
	char msg[128];
	snprintf(msg, sizeof(msg), "rotation=%d files=%d bytes=%ld", *gen, files, total);
	ship(SYSLOG[*gen % 3], msg);
}

int main(void)
{
	mkdir(DIR_, 0755);
	time_t start = time(NULL), opened = start;
	int gen = 0, n = 0;
	while (time(NULL) - start < 120) {
		FILE *f = fopen(DIR_ "/app.log", "a");
		if (f) {
			for (int k = 0; k < 4; k++)
				fprintf(f, "%ld app[%d]: request %d handled in %d ms\n", (long)time(NULL), 4242, n * 4 + k,
					(n * 7 + k * 13) % 97);
			fclose(f);
		}
		n++;
		struct stat st;
		if (stat(DIR_ "/app.log", &st) == 0 && (st.st_size > MAX_SIZE || time(NULL) - opened > MAX_AGE)) {
			rotate(&gen);
			opened = time(NULL);
			resolve_and_ping(NAMES[gen % 3]);
		}
		usleep(700000);
	}
	return 0;
}
