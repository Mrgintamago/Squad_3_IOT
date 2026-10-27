# So sandbox (mẫu thật) với dataset theo đợt

Nguồn: `bo160`, 160 lượt mẫu thật, 4 đợt. Chỉ hash có trong dataset; mỗi hash lấy lượt mới nhất trong đợt. Tỉ lệ = sandbox / dataset trên cùng hash.

## 1. Số lượng + strace + sar

| Đợt | Chip | Lượt | Convert / bỏ | Hash chung | strace cửa sổ sb/ds trung vị | trong 0,8–1,25 % | < ½ % | cosine syscall trung vị / p10 | sar dòng sb / ds | usr % TB sb / ds | ldavg-1 TB sb / ds |
|---|---|---|---|---|---|---|---|---|---|---|---|
| silent+resp-4635c3+q62+hw8x2 · 28/10 00:32–01:21 | arm | 40 | 40 / 0 | 40 | 1.00 | 78 | 5 | 1.00 / 0.92 | 119 / 119 | 5.08 / 4.55 | 0.59 / 0.52 |
| silent+resp-443482+q62+hw8x3 · 28/10 01:24–02:00 | mips | 40 | 40 / 0 | 40 | 0.87 | 35 | 5 | 1.00 / 0.97 | 119 / 87 | 43.07 / 41.03 | 1.51 / 1.27 |
| silent+resp-6049c2+q62+hw8x3 · 28/10 02:03–02:40 | mipsel | 40 | 40 / 0 | 40 | 0.84 | 35 | 12 | 1.00 / 0.98 | 119 / 86 | 41.31 / 39.44 | 1.65 / 1.42 |
| silent+resp-ba7666+q62+hw8x1 · 28/10 02:42–04:31 | x86 | 40 | 40 / 0 | 40 | 0.94 | 52 | 8 | 1.00 / 0.98 | 120 / 120 | 24.92 / 18.25 | 1.09 / 0.80 |

## 2. pcap (tỉ lệ cửa sổ có cờ / giao thức, %, sandbox / dataset)

| Đợt | Chip | hash có pcap sb / ds | cửa sổ sb/ds trung vị | < ½ % | syn | rst | ack | TCP | UDP | Telnet | HTTP | DNS | ICMP | DHCP | ARP |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| silent+resp-4635c3+q62+hw8x2 · 28/10 00:32–01:21 | arm | 40 / 40 | 0.28 | 60 | 71 / 69 | 8 / 4 | 22 / 6 | 91 / 75 | 6 / 20 | 54 / 50 | 15 / 8 | 1 / 1 | 3 / 4 | 5 / 19 | 1 / 2 |
| silent+resp-443482+q62+hw8x3 · 28/10 01:24–02:00 | mips | 40 / 40 | 0.38 | 75 | 81 / 72 | 3 / 7 | 4 / 7 | 85 / 80 | 10 / 13 | 62 / 63 | 0 / 3 | 7 / 3 | 3 / 6 | 3 / 9 | 1 / 2 |
| silent+resp-6049c2+q62+hw8x3 · 28/10 02:03–02:40 | mipsel | 40 / 40 | 0.37 | 90 | 84 / 72 | 3 / 8 | 4 / 8 | 89 / 80 | 8 / 11 | 77 / 70 | 1 / 3 | 6 / 2 | 2 / 6 | 2 / 8 | 1 / 2 |
| silent+resp-ba7666+q62+hw8x1 · 28/10 02:42–04:31 | x86 | 40 / 40 | 0.41 | 70 | 59 / 56 | 9 / 10 | 13 / 10 | 74 / 67 | 18 / 24 | 46 / 49 | 10 / 6 | 11 / 1 | 5 / 7 | 7 / 23 | 2 / 3 |

## 3. Syscall lệch nhất (điểm % trong phân bố, trung bình theo hash)

| Đợt | Chip | dataset nhiều hơn | sandbox nhiều hơn |
|---|---|---|---|
| silent+resp-4635c3+q62+hw8x2 · 28/10 00:32–01:21 | arm | sendto +1.6, read +1.1, readlink +0.8 | recvfrom +1.3, fcntl64 +0.8, close +0.8 |
| silent+resp-443482+q62+hw8x3 · 28/10 01:24–02:00 | mips | read +1.2, sendto +0.8 | recvfrom +0.6, rt_sigprocmask +0.5 |
| silent+resp-6049c2+q62+hw8x3 · 28/10 02:03–02:40 | mipsel | read +2.7 | recvfrom +0.7, sendto +0.7 |
| silent+resp-ba7666+q62+hw8x1 · 28/10 02:42–04:31 | x86 | read +1.3, sendto +0.7 |  |
