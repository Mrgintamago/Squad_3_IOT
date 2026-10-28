# So sandbox (mẫu thật) với dataset theo đợt

Nguồn: `nb2p`, 99 lượt mẫu thật, 3 đợt. Chỉ hash có trong dataset; mỗi hash lấy lượt mới nhất trong đợt. Tỉ lệ = sandbox / dataset trên cùng hash.

## 1. Số lượng + strace + sar

| Đợt | Chip | Lượt | Convert / bỏ | Hash chung | strace cửa sổ sb/ds trung vị | trong 0,8–1,25 % | < ½ % | cosine syscall trung vị / p10 | sar dòng sb / ds | usr % TB sb / ds | ldavg-1 TB sb / ds |
|---|---|---|---|---|---|---|---|---|---|---|---|
| silent+resp-4635c3+nb-e83ac9+q62+hw8x2 · 29/10 01:51–02:31 | arm | 31 | 31 / 0 | 31 | 1.00 | 84 | 6 | 1.00 / 0.92 | 119 / 119 | 5.96 / 4.94 | 0.57 / 0.54 |
| silent+resp-443482+nb-9eb7bc+q62+hw8x3 · 29/10 03:01–03:35 | mips | 37 | 37 / 0 | 37 | 0.79 | 32 | 19 | 1.00 / 0.97 | 112 / 88 | 42.71 / 41.08 | 1.53 / 1.29 |
| silent+resp-6049c2+nb-81e7e8+q62+hw8x3 · 29/10 03:54–04:22 | mipsel | 31 | 31 / 0 | 31 | 0.77 | 39 | 19 | 1.00 / 0.98 | 118 / 86 | 42.14 / 39.35 | 1.59 / 1.41 |

## 2. pcap (tỉ lệ cửa sổ có cờ / giao thức, %, sandbox / dataset)

| Đợt | Chip | hash có pcap sb / ds | cửa sổ sb/ds trung vị | < ½ % | syn | rst | ack | TCP | UDP | Telnet | HTTP | DNS | ICMP | DHCP | ARP |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| silent+resp-4635c3+nb-e83ac9+q62+hw8x2 · 29/10 01:51–02:31 | arm | 31 / 31 | 0.72 | 26 | 76 / 71 | 8 / 5 | 17 / 7 | 94 / 77 | 4 / 18 | 54 / 49 | 14 / 9 | 0 / 1 | 2 / 4 | 3 / 17 | 0 / 2 |
| silent+resp-443482+nb-9eb7bc+q62+hw8x3 · 29/10 03:01–03:35 | mips | 37 / 37 | 0.64 | 30 | 90 / 72 | 2 / 7 | 2 / 7 | 92 / 80 | 6 / 12 | 73 / 64 | 0 / 4 | 5 / 3 | 2 / 6 | 1 / 9 | 1 / 2 |
| silent+resp-6049c2+nb-81e7e8+q62+hw8x3 · 29/10 03:54–04:22 | mipsel | 31 / 31 | 0.63 | 32 | 89 / 72 | 2 / 8 | 3 / 8 | 92 / 80 | 6 / 11 | 82 / 70 | 2 / 3 | 4 / 2 | 2 / 7 | 1 / 8 | 1 / 2 |

## 3. Syscall lệch nhất (điểm % trong phân bố, trung bình theo hash)

| Đợt | Chip | dataset nhiều hơn | sandbox nhiều hơn |
|---|---|---|---|
| silent+resp-4635c3+nb-e83ac9+q62+hw8x2 · 29/10 01:51–02:31 | arm | read +1.4, sendto +1.3, readlink +1.1 | recvfrom +1.8, fcntl64 +1.1, getsockopt +1.0 |
| silent+resp-443482+nb-9eb7bc+q62+hw8x3 · 29/10 03:01–03:35 | mips | sendto +1.0, read +1.0 | recvfrom +0.6, getsockopt +0.5 |
| silent+resp-6049c2+nb-81e7e8+q62+hw8x3 · 29/10 03:54–04:22 | mipsel | read +2.8 | recvfrom +0.7, sendto +0.6 |
