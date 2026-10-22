/* Chương trình đo tải nhẹ (lành tính, KHÔNG thuộc tập lành tính): mỗi 40 ms đọc /proc/uptime một lần
 * (~4 syscall / 40 ms ≈ 100 syscall/s). Dùng để đo forwarder realtime (benign/README.md mục "Đo"). */
#include <fcntl.h>
#include <time.h>
#include <unistd.h>

int main(void)
{
	char buf[64];
	struct timespec ts = {0, 40000000};
	for (;;) {
		int fd = open("/proc/uptime", O_RDONLY);
		if (fd >= 0) {
			read(fd, buf, sizeof(buf));
			close(fd);
		}
		nanosleep(&ts, 0);
	}
}
