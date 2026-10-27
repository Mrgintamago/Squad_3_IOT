# So sandbox (mẫu thật) với dataset theo đợt

Nguồn: `ab62`, 60 lượt mẫu thật, 6 đợt. Chỉ hash có trong dataset; mỗi hash lấy lượt mới nhất trong đợt. Tỉ lệ = sandbox / dataset trên cùng hash.

## 1. Số lượng + strace + sar

| Đợt | Chip | Lượt | Convert / bỏ | Hash chung | strace cửa sổ sb/ds trung vị | trong 0,8–1,25 % | < ½ % | cosine syscall trung vị / p10 | sar dòng sb / ds | usr % TB sb / ds | ldavg-1 TB sb / ds |
|---|---|---|---|---|---|---|---|---|---|---|---|
| silent+hw8x2 qemu8.2.2 · 27/10 01:22–01:33 | arm | 10 | 10 / 0 | 10 | 1.00 | 90 | 0 | 1.00 / 0.99 | 119 / 119 | 6.57 / 4.92 | 0.60 / 0.63 |
| silent+hw8x3 qemu8.2.2 · 27/10 01:36–01:44 | mips | 10 | 10 / 0 | 10 | 0.83 | 40 | 20 | 1.00 / 0.99 | 119 / 88 | 42.63 / 40.47 | 1.91 / 1.39 |
| silent+hw8x1 qemu8.2.2 · 27/10 02:00–02:24 | mips | 10 | 10 / 0 | 10 | 1.00 | 80 | 0 | 1.00 / 0.99 | 119 / 88 | 43.07 / 40.47 | 1.53 / 1.39 |
| silent+hw8x2 qemu6.2.0 · 27/10 10:51–11:02 | arm | 10 | 10 / 0 | 10 | 1.00 | 90 | 0 | 1.00 / 0.99 | 119 / 119 | 5.86 / 4.92 | 0.63 / 0.63 |
| silent+hw8x3 qemu6.2.0 · 27/10 11:04–11:13 | mips | 10 | 10 / 0 | 10 | 0.85 | 50 | 0 | 1.00 / 0.99 | 119 / 88 | 41.84 / 40.47 | 1.60 / 1.39 |
| silent+hw8x1 qemu6.2.0 · 27/10 11:16–11:40 | mips | 10 | 10 / 0 | 10 | 1.02 | 60 | 0 | 1.00 / 0.99 | 119 / 88 | 41.67 / 41.13 | 1.47 / 1.49 |

## 2. pcap (tỉ lệ cửa sổ có cờ / giao thức, %, sandbox / dataset)

| Đợt | Chip | hash có pcap sb / ds | cửa sổ sb/ds trung vị | < ½ % | syn | rst | ack | TCP | UDP | Telnet | HTTP | DNS | ICMP | DHCP | ARP |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| silent+hw8x2 qemu8.2.2 · 27/10 01:22–01:33 | arm | 10 / 10 | 0.28 | 60 | 95 / 72 | 0 / 5 | 0 / 8 | 95 / 80 | 4 / 14 | 61 / 53 | 0 / 2 | 0 / 0 | 0 / 5 | 4 / 14 | 1 / 1 |
| silent+hw8x3 qemu8.2.2 · 27/10 01:36–01:44 | mips | 10 / 10 | 0.31 | 100 | 87 / 71 | 0 / 9 | 0 / 9 | 87 / 81 | 11 / 10 | 83 / 71 | 0 / 5 | 8 / 2 | 0 / 7 | 3 / 7 | 1 / 2 |
| silent+hw8x1 qemu8.2.2 · 27/10 02:00–02:24 | mips | 10 / 10 | 0.39 | 70 | 91 / 71 | 0 / 9 | 0 / 9 | 91 / 81 | 8 / 10 | 87 / 71 | 0 / 5 | 6 / 2 | 0 / 7 | 2 / 7 | 1 / 2 |
| silent+hw8x2 qemu6.2.0 · 27/10 10:51–11:02 | arm | 10 / 10 | 0.28 | 60 | 95 / 72 | 0 / 5 | 0 / 8 | 95 / 80 | 4 / 14 | 60 / 53 | 0 / 2 | 0 / 0 | 0 / 5 | 4 / 14 | 1 / 1 |
| silent+hw8x3 qemu6.2.0 · 27/10 11:04–11:13 | mips | 10 / 10 | 0.34 | 90 | 89 / 71 | 0 / 9 | 0 / 9 | 89 / 81 | 10 / 10 | 84 / 71 | 0 / 5 | 7 / 2 | 0 / 7 | 3 / 7 | 1 / 2 |
| silent+hw8x1 qemu6.2.0 · 27/10 11:16–11:40 | mips | 10 / 10 | 0.43 | 60 | 91 / 71 | 0 / 9 | 0 / 9 | 91 / 81 | 8 / 10 | 88 / 71 | 0 / 5 | 5 / 2 | 0 / 7 | 2 / 7 | 1 / 2 |

## 3. Syscall lệch nhất (điểm % trong phân bố, trung bình theo hash)

| Đợt | Chip | dataset nhiều hơn | sandbox nhiều hơn |
|---|---|---|---|
| silent+hw8x2 qemu8.2.2 · 27/10 01:22–01:33 | arm | sendto +1.3 | read +2.8 |
| silent+hw8x3 qemu8.2.2 · 27/10 01:36–01:44 | mips | sendto +1.7, read +1.4 | close +0.6 |
| silent+hw8x1 qemu8.2.2 · 27/10 02:00–02:24 | mips | sendto +1.1, read +0.9 | fcntl +0.5 |
| silent+hw8x2 qemu6.2.0 · 27/10 10:51–11:02 | arm | sendto +0.6, gettimeofday +0.6 | read +2.9 |
| silent+hw8x3 qemu6.2.0 · 27/10 11:04–11:13 | mips | sendto +1.8, read +1.3 |  |
| silent+hw8x1 qemu6.2.0 · 27/10 11:16–11:40 | mips | read +1.1, sendto +0.7 | getdents64 +0.6, fcntl +0.5 |
