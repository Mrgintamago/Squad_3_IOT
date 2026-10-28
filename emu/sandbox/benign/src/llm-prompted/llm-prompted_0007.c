#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* Collect sensor frames, protect them with CRC32 + Fletcher-16, store, verify on read-back, then send. */
static const char *SINKS[] = {"172.50.0.1", "192.168.1.1", "172.50.0.2"};
static const char *API[] = {"www.bing.com", "www.google.com", "example.com"};
#define STORE "/tmp/crc/frames.bin"

static uint32_t crc_table[256];

static void crc_init(void)
{
	for (uint32_t i = 0; i < 256; i++) {
		uint32_t c = i;
		for (int k = 0; k < 8; k++)
			c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
		crc_table[i] = c;
	}
}

static uint32_t crc32(const uint8_t *p, size_t n)
{
	uint32_t c = 0xFFFFFFFFu;
	while (n--)
		c = crc_table[(c ^ *p++) & 0xff] ^ (c >> 8);
	return c ^ 0xFFFFFFFFu;
}

static uint16_t fletcher16(const uint8_t *p, size_t n)
{
	uint16_t a = 0, b = 0;
	while (n--) {
		a = (a + *p++) % 255;
		b = (b + a) % 255;
	}
	return (b << 8) | a;
}

struct frame {
	uint32_t seq, ts;
	int16_t temp, hum, pressure, light;
	uint32_t crc;
	uint16_t fl;
};

static void send_tcp(const struct sockaddr *sa, socklen_t len, const void *buf, size_t n)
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
		send(fd, buf, n, 0);
	}
	close(fd);
}

int main(void)
{
	crc_init();
	mkdir("/tmp/crc", 0755);
	srand(0x2e5e);
	time_t start = time(NULL);
	uint32_t seq = 0;
	int bad = 0;
	while (time(NULL) - start < 120) {
		struct frame fr;
		memset(&fr, 0, sizeof(fr));
		fr.seq = seq++;
		fr.ts = (uint32_t)time(NULL);
		fr.temp = 200 + rand() % 60;
		fr.hum = 400 + rand() % 200;
		fr.pressure = 10100 + rand() % 50;
		fr.light = rand() % 1000;
		fr.crc = crc32((uint8_t *)&fr, offsetof(struct frame, crc));
		fr.fl = fletcher16((uint8_t *)&fr, offsetof(struct frame, crc));
		int fd = open(STORE, O_WRONLY | O_CREAT | O_APPEND, 0644);
		if (fd >= 0) {
			write(fd, &fr, sizeof(fr));
			close(fd);
		}
		if (seq % 10 == 0) {
			struct frame batch[16];
			fd = open(STORE, O_RDONLY);
			ssize_t n = fd >= 0 ? read(fd, batch, sizeof(batch)) : 0;
			if (fd >= 0)
				close(fd);
			int m = n > 0 ? (int)(n / sizeof(struct frame)) : 0;
			for (int i = 0; i < m; i++)
				if (crc32((uint8_t *)&batch[i], offsetof(struct frame, crc)) != batch[i].crc ||
				    fletcher16((uint8_t *)&batch[i], offsetof(struct frame, crc)) != batch[i].fl)
					bad++;
			struct sockaddr_in a;
			memset(&a, 0, sizeof(a));
			a.sin_family = AF_INET;
			a.sin_port = htons(7000);
			inet_pton(AF_INET, SINKS[(seq / 10) % 3], &a.sin_addr);
			send_tcp((struct sockaddr *)&a, sizeof(a), batch, m * sizeof(struct frame));
			struct addrinfo h, *res = NULL;
			memset(&h, 0, sizeof(h));
			h.ai_family = AF_INET;
			h.ai_socktype = SOCK_STREAM;
			if (getaddrinfo(API[(seq / 10) % 3], "80", &h, &res) == 0 && res) {
				char req[200];
				int k = snprintf(req, sizeof(req),
						 "GET /api/v1/ack?seq=%u&crc=%08x HTTP/1.1\r\nHost: %s\r\n\r\n", fr.seq,
						 (unsigned)fr.crc, API[(seq / 10) % 3]);
				send_tcp(res->ai_addr, res->ai_addrlen, req, k);
				freeaddrinfo(res);
			}
			unlink(STORE);
			printf("batch=%d frames=%d bad=%d\n", seq / 10, m, bad);
		}
		usleep(850000);
	}
	return 0;
}
