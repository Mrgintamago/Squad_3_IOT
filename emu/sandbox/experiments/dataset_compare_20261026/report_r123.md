# So sandbox (mẫu thật) với dataset theo đợt

Nguồn: `r123`, 60 lượt mẫu thật, 5 đợt. Chỉ hash có trong dataset; mỗi hash lấy lượt mới nhất trong đợt. Tỉ lệ = sandbox / dataset trên cùng hash.

## 1. Số lượng + strace + sar

| Đợt | Chip | Lượt | Convert / bỏ | Hash chung | strace cửa sổ sb/ds trung vị | trong 0,8–1,25 % | < ½ % | cosine syscall trung vị / p10 | sar dòng sb / ds | usr % TB sb / ds | ldavg-1 TB sb / ds |
|---|---|---|---|---|---|---|---|---|---|---|---|
| inetsim+hw8x4 · 26/10 20:52–21:32 | arm | 10 | 10 / 0 | 10 | 0.91 | 60 | 30 | 0.99 / 0.64 | 119 / 119 | 13.90 / 4.92 | 1.34 / 0.63 |
| inetsim+hw8x4 · 26/10 20:52–21:32 | mips | 10 | 10 / 0 | 10 | 0.30 | 30 | 70 | 0.97 / 0.91 | 119 / 88 | 37.72 / 41.13 | 2.02 / 1.49 |
| silent+hw8x2 · 27/10 01:22–01:33 | arm | 10 | 10 / 0 | 10 | 1.00 | 90 | 0 | 1.00 / 0.99 | 119 / 119 | 6.57 / 4.92 | 0.60 / 0.63 |
| silent+hw8x3 · 27/10 01:36–01:44 | mips | 10 | 10 / 0 | 10 | 0.83 | 40 | 20 | 1.00 / 0.99 | 119 / 88 | 42.63 / 40.47 | 1.91 / 1.39 |
| hw8x2 · 27/10 01:47–01:58 | arm | 10 | 10 / 0 | 10 | 1.00 | 90 | 0 | 1.00 / 0.99 | 119 / 119 | 5.27 / 4.92 | 0.59 / 0.63 |
| silent+hw8x1 · 27/10 02:00–02:24 | mips | 10 | 10 / 0 | 10 | 1.00 | 80 | 0 | 1.00 / 0.99 | 119 / 88 | 43.07 / 40.47 | 1.53 / 1.39 |

## 2. pcap (tỉ lệ cửa sổ có cờ / giao thức, %, sandbox / dataset)

| Đợt | Chip | hash có pcap sb / ds | cửa sổ sb/ds trung vị | < ½ % | syn | rst | ack | TCP | UDP | Telnet | HTTP | DNS | ICMP | DHCP | ARP |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| inetsim+hw8x4 · 26/10 20:52–21:32 | arm | 10 / 10 | 0.36 | 60 | 48 / 72 | 20 / 5 | 52 / 8 | 95 / 80 | 5 / 14 | 56 / 53 | 0 / 2 | 0 / 0 | 0 / 5 | 5 / 14 | 0 / 1 |
| inetsim+hw8x4 · 26/10 20:52–21:32 | mips | 10 / 10 | 0.22 | 100 | 48 / 71 | 21 / 9 | 39 / 9 | 84 / 81 | 15 / 10 | 76 / 71 | 0 / 5 | 11 / 2 | 0 / 7 | 4 / 7 | 1 / 2 |
| silent+hw8x2 · 27/10 01:22–01:33 | arm | 10 / 10 | 0.28 | 60 | 95 / 72 | 0 / 5 | 0 / 8 | 95 / 80 | 4 / 14 | 61 / 53 | 0 / 2 | 0 / 0 | 0 / 5 | 4 / 14 | 1 / 1 |
| silent+hw8x3 · 27/10 01:36–01:44 | mips | 10 / 10 | 0.31 | 100 | 87 / 71 | 0 / 9 | 0 / 9 | 87 / 81 | 11 / 10 | 83 / 71 | 0 / 5 | 8 / 2 | 0 / 7 | 3 / 7 | 1 / 2 |
| hw8x2 · 27/10 01:47–01:58 | arm | 10 / 10 | 0.28 | 60 | 96 / 72 | 0 / 5 | 0 / 8 | 96 / 80 | 4 / 14 | 63 / 53 | 0 / 2 | 0 / 0 | 0 / 5 | 3 / 14 | 0 / 1 |
| silent+hw8x1 · 27/10 02:00–02:24 | mips | 10 / 10 | 0.39 | 70 | 91 / 71 | 0 / 9 | 0 / 9 | 91 / 81 | 8 / 10 | 87 / 71 | 0 / 5 | 6 / 2 | 0 / 7 | 2 / 7 | 1 / 2 |

## 3. Syscall lệch nhất (điểm % trong phân bố, trung bình theo hash)

| Đợt | Chip | dataset nhiều hơn | sandbox nhiều hơn |
|---|---|---|---|
| inetsim+hw8x4 · 26/10 20:52–21:32 | arm | sendto +11.3, readlink +3.9, gettimeofday +2.6 | fcntl64 +4.9, read +2.6, socket +2.6 |
| inetsim+hw8x4 · 26/10 20:52–21:32 | mips | sendto +11.8, read +6.2, getdents64 +1.2 | fcntl +3.2, socket +2.3, connect +2.3 |
| silent+hw8x2 · 27/10 01:22–01:33 | arm | sendto +1.3 | read +2.8 |
| silent+hw8x3 · 27/10 01:36–01:44 | mips | sendto +1.7, read +1.4 | close +0.6 |
| hw8x2 · 27/10 01:47–01:58 | arm | sendto +1.4 | read +3.0 |
| silent+hw8x1 · 27/10 02:00–02:24 | mips | sendto +1.1, read +0.9 | fcntl +0.5 |
