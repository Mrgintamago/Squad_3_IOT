/* Chương trình đo tải nặng (lành tính, KHÔNG thuộc tập lành tính): đọc /proc/uptime liên tục bằng
 * open/read/close, cứ 50 lần nghỉ 1 ms. Dùng để đo forwarder realtime (benign/README.md mục "Đo"). */
#include <fcntl.h>
#include <time.h>
#include <unistd.h>

int main(void)
{
	char buf[64];
	struct timespec ts = {0, 1000000};
	for (unsigned long i = 0;; i++) {
		int fd = open("/proc/uptime", O_RDONLY);
		if (fd >= 0) {
			read(fd, buf, sizeof(buf));
			close(fd);
		}
		if (i % 50 == 49)
			nanosleep(&ts, 0);
	}
}
