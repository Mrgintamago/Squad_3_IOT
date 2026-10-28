# So sandbox (mẫu thật) với dataset theo đợt

Nguồn: `nb`, 99 lượt mẫu thật, 3 đợt. Chỉ hash có trong dataset; mỗi hash lấy lượt mới nhất trong đợt. Tỉ lệ = sandbox / dataset trên cùng hash.

## 1. Số lượng + strace + sar

| Đợt | Chip | Lượt | Convert / bỏ | Hash chung | strace cửa sổ sb/ds trung vị | trong 0,8–1,25 % | < ½ % | cosine syscall trung vị / p10 | sar dòng sb / ds | usr % TB sb / ds | ldavg-1 TB sb / ds |
|---|---|---|---|---|---|---|---|---|---|---|---|
| silent+resp-4635c3+hx-e83ac9+q62+hw8x2 · 28/10 20:09–21:00 | arm | 31 | 31 / 0 | 31 | 1.00 | 71 | 6 | 1.00 / 0.92 | 119 / 119 | 5.28 / 4.94 | 0.62 / 0.54 |
| silent+resp-443482+hx-9eb7bc+q62+hw8x3 · 28/10 21:02–21:41 | mips | 37 | 37 / 0 | 37 | 0.58 | 27 | 41 | 1.00 / 0.96 | 118 / 88 | 39.39 / 41.10 | 1.79 / 1.32 |
| silent+resp-6049c2+hx-81e7e8+q62+hw8x3 · 28/10 21:44–22:22 | mipsel | 31 | 31 / 0 | 31 | 0.69 | 32 | 29 | 1.00 / 0.99 | 117 / 86 | 39.79 / 39.35 | 1.75 / 1.41 |

## 2. pcap (tỉ lệ cửa sổ có cờ / giao thức, %, sandbox / dataset)

| Đợt | Chip | hash có pcap sb / ds | cửa sổ sb/ds trung vị | < ½ % | syn | rst | ack | TCP | UDP | Telnet | HTTP | DNS | ICMP | DHCP | ARP |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| silent+resp-4635c3+hx-e83ac9+q62+hw8x2 · 28/10 20:09–21:00 | arm | 31 / 31 | 0.62 | 29 | 63 / 71 | 25 / 5 | 31 / 7 | 94 / 77 | 4 / 18 | 60 / 49 | 7 / 9 | 1 / 1 | 2 / 4 | 3 / 17 | 0 / 2 |
| silent+resp-443482+hx-9eb7bc+q62+hw8x3 · 28/10 21:02–21:41 | mips | 37 / 37 | 0.73 | 38 | 60 / 72 | 34 / 7 | 34 / 7 | 93 / 80 | 5 / 12 | 70 / 64 | 0 / 4 | 4 / 3 | 1 / 6 | 1 / 9 | 0 / 2 |
| silent+resp-6049c2+hx-81e7e8+q62+hw8x3 · 28/10 21:44–22:22 | mipsel | 31 / 31 | 0.80 | 19 | 67 / 72 | 27 / 8 | 28 / 8 | 95 / 80 | 4 / 11 | 85 / 70 | 1 / 3 | 3 / 2 | 1 / 7 | 1 / 8 | 0 / 2 |

## 3. Syscall lệch nhất (điểm % trong phân bố, trung bình theo hash)

| Đợt | Chip | dataset nhiều hơn | sandbox nhiều hơn |
|---|---|---|---|
| silent+resp-4635c3+hx-e83ac9+q62+hw8x2 · 28/10 20:09–21:00 | arm | read +1.6, readlink +0.9, sendto +0.6 | recvfrom +1.8, fcntl64 +1.2, getsockopt +0.9 |
| silent+resp-443482+hx-9eb7bc+q62+hw8x3 · 28/10 21:02–21:41 | mips | sendto +1.9, read +1.2, getdents64 +0.6 | rt_sigprocmask +0.7, close +0.6, getsockopt +0.5 |
| silent+resp-6049c2+hx-81e7e8+q62+hw8x3 · 28/10 21:44–22:22 | mipsel | read +3.1 |  |
