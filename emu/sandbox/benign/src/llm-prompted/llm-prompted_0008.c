#include <arpa/inet.h>
#include <netdb.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* Heartbeat agent: UDP heartbeats to controllers, counts missed replies, escalates via HTTP when too many are missed. */
static const char *CTRL[] = {"172.50.0.2", "172.50.0.1", "192.168.1.1"};
static const char *ESCALATE[] = {"example.com", "www.bing.com", "www.google.com"};
#define STATE "/tmp/hb/state"

struct state {
	int sent, replies, missed_in_row, worst_streak, escalations;
};

static void save(const struct state *s)
{
	FILE *f = fopen(STATE ".tmp", "w");
	if (!f)
		return;
	fprintf(f, "sent=%d replies=%d missed=%d worst=%d esc=%d\n", s->sent, s->replies, s->missed_in_row,
		s->worst_streak, s->escalations);
	fclose(f);
	rename(STATE ".tmp", STATE);
}

static void load(struct state *s)
{
	FILE *f = fopen(STATE, "r");
	if (!f)
		return;
	if (fscanf(f, "sent=%d replies=%d missed=%d worst=%d esc=%d", &s->sent, &s->replies, &s->missed_in_row,
		   &s->worst_streak, &s->escalations) != 5)
		memset(s, 0, sizeof(*s));
	fclose(f);
}

static void escalate(const char *host, const struct state *s)
{
	struct addrinfo h, *res = NULL;
	memset(&h, 0, sizeof(h));
	h.ai_family = AF_INET;
	h.ai_socktype = SOCK_STREAM;
	if (getaddrinfo(host, "80", &h, &res) != 0 || !res)
		return;
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	struct timeval tv = {1, 500000};
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	if (fd >= 0 && connect(fd, res->ai_addr, res->ai_addrlen) == 0) {
		char req[256];
		int n = snprintf(req, sizeof(req), "POST /alert HTTP/1.1\r\nHost: %s\r\nContent-Length: 40\r\n\r\n"
				 "{\"missed\":%3d,\"worst\":%3d,\"sent\":%5d}",
				 host, s->missed_in_row, s->worst_streak, s->sent);
		send(fd, req, n, 0);
	}
	if (fd >= 0)
		close(fd);
	freeaddrinfo(res);
}

int main(void)
{
	mkdir("/tmp/hb", 0755);
	struct state s;
	memset(&s, 0, sizeof(s));
	load(&s);
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	struct timeval tv = {0, 800000};
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	time_t start = time(NULL);
	while (time(NULL) - start < 120) {
		const char *ip = CTRL[s.sent % 3];
		struct sockaddr_in a;
		memset(&a, 0, sizeof(a));
		a.sin_family = AF_INET;
		a.sin_port = htons(9999);
		inet_pton(AF_INET, ip, &a.sin_addr);
		char msg[64];
		int n = snprintf(msg, sizeof(msg), "HB dev-2cde seq=%d up=%ld", s.sent, (long)(time(NULL) - start));
		sendto(fd, msg, n, 0, (struct sockaddr *)&a, sizeof(a));
		s.sent++;
		char buf[64];
		if (recvfrom(fd, buf, sizeof(buf), 0, NULL, NULL) > 0) {
			s.replies++;
			s.missed_in_row = 0;
		} else if (++s.missed_in_row > s.worst_streak) {
			s.worst_streak = s.missed_in_row;
		}
		if (s.missed_in_row && s.missed_in_row % 10 == 0) {
			escalate(ESCALATE[s.escalations % 3], &s);
			s.escalations++;
		}
		save(&s);
		sleep(1);
	}
	close(fd);
	unlink(STATE);
	return 0;
}
