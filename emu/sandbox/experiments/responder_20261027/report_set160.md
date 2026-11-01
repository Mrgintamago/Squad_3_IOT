# So sandbox (mẫu thật) với dataset theo đợt

Nguồn: `set160`, 132 lượt mẫu thật, 4 đợt. Chỉ hash có trong dataset; mỗi hash lấy lượt mới nhất trong đợt. Tỉ lệ = sandbox / dataset trên cùng hash.

## 1. Số lượng + strace + sar

| Đợt | Chip | Lượt | Convert / bỏ | Hash chung | strace cửa sổ sb/ds trung vị | trong 0,8–1,25 % | < ½ % | cosine syscall trung vị / p10 | sar dòng sb / ds | usr % TB sb / ds | ldavg-1 TB sb / ds |
|---|---|---|---|---|---|---|---|---|---|---|---|
| silent+resp-4635c3+q62+hw8x2 · 28/10 00:32–01:21 | arm | 31 | 31 / 0 | 31 | 1.00 | 74 | 6 | 1.00 / 0.88 | 119 / 119 | 6.44 / 4.94 | 0.60 / 0.54 |
| silent+resp-443482+q62+hw8x3 · 28/10 01:24–02:00 | mips | 37 | 37 / 0 | 37 | 0.87 | 35 | 5 | 1.00 / 0.97 | 119 / 88 | 43.06 / 41.08 | 1.50 / 1.29 |
| silent+resp-6049c2+q62+hw8x3 · 28/10 02:03–02:40 | mipsel | 31 | 31 / 0 | 31 | 0.85 | 35 | 10 | 1.00 / 0.98 | 119 / 86 | 41.07 / 39.33 | 1.65 / 1.41 |
| silent+resp-ba7666+q62+hw8x1 · 28/10 02:42–04:31 | x86 | 33 | 33 / 0 | 33 | 0.94 | 48 | 6 | 1.00 / 0.98 | 120 / 120 | 26.73 / 25.08 | 1.23 / 0.83 |

## 2. pcap (tỉ lệ cửa sổ có cờ / giao thức, %, sandbox / dataset)

| Đợt | Chip | hash có pcap sb / ds | cửa sổ sb/ds trung vị | < ½ % | syn | rst | ack | TCP | UDP | Telnet | HTTP | DNS | ICMP | DHCP | ARP |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| silent+resp-4635c3+q62+hw8x2 · 28/10 00:32–01:21 | arm | 31 / 31 | 0.34 | 58 | 72 / 71 | 8 / 5 | 22 / 7 | 91 / 77 | 5 / 18 | 51 / 49 | 16 / 9 | 1 / 1 | 3 / 4 | 5 / 17 | 1 / 2 |
| silent+resp-443482+q62+hw8x3 · 28/10 01:24–02:00 | mips | 37 / 37 | 0.38 | 78 | 81 / 72 | 3 / 7 | 4 / 7 | 85 / 80 | 10 / 12 | 64 / 64 | 0 / 4 | 7 / 3 | 3 / 6 | 3 / 9 | 1 / 2 |
| silent+resp-6049c2+q62+hw8x3 · 28/10 02:03–02:40 | mipsel | 31 / 31 | 0.39 | 87 | 85 / 72 | 3 / 8 | 5 / 8 | 90 / 80 | 7 / 11 | 79 / 70 | 1 / 3 | 5 / 2 | 2 / 7 | 2 / 8 | 1 / 2 |
| silent+resp-ba7666+q62+hw8x1 · 28/10 02:42–04:31 | x86 | 33 / 33 | 0.39 | 73 | 61 / 57 | 9 / 10 | 12 / 10 | 74 / 68 | 18 / 22 | 48 / 51 | 8 / 6 | 10 / 1 | 6 / 7 | 7 / 22 | 2 / 3 |

## 3. Syscall lệch nhất (điểm % trong phân bố, trung bình theo hash)

| Đợt | Chip | dataset nhiều hơn | sandbox nhiều hơn |
|---|---|---|---|
| silent+resp-4635c3+q62+hw8x2 · 28/10 00:32–01:21 | arm | sendto +2.0, read +1.3, readlink +0.9 | recvfrom +1.6, close +1.0, getsockopt +1.0 |
| silent+resp-443482+q62+hw8x3 · 28/10 01:24–02:00 | mips | read +1.3, sendto +0.7 | recvfrom +0.6, getsockopt +0.5 |
| silent+resp-6049c2+q62+hw8x3 · 28/10 02:03–02:40 | mipsel | read +2.2 | recvfrom +0.8 |
| silent+resp-ba7666+q62+hw8x1 · 28/10 02:42–04:31 | x86 | sendto +1.1, read +0.9 | recvfrom +0.5 |
