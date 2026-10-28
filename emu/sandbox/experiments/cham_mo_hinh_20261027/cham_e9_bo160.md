# Mô hình (malfam) chấm sandbox vs dataset cùng hash

Mỗi ô tính trên mọi (hash, tầm) chấm được ở cả hai bên. `cùng họ` = mô hình ra cùng 1 kết luận; malfam không có lớp Benign nên không đo được 'nhận ra mã độc' (luôn gọi là mã độc); |Δπ| = chênh điểm tin cậy.

## Theo lần chạy và nguồn

| chip | lab | mod | lần chấm | cùng họ | TB |Δπ| |
|---|---|---|---|---|---|
| arm | Bộ 160 | sar | 248 | 97 % | 0.002 |
| arm | Bộ 160 | strace | 233 | 99 % | 0.000 |
| arm | Bộ 160 | pcap | 137 | 95 % | 0.017 |
| mips | Bộ 160 | sar | 288 | 95 % | 0.003 |
| mips | Bộ 160 | strace | 354 | 99 % | 0.000 |
| mips | Bộ 160 | pcap | 219 | 93 % | 0.013 |
| mipsel | Bộ 160 | sar | 236 | 96 % | 0.002 |
| mipsel | Bộ 160 | strace | 297 | 100 % | 0.000 |
| mipsel | Bộ 160 | pcap | 184 | 96 % | 0.010 |
| x86 | Bộ 160 | sar | 264 | 94 % | 0.003 |
| x86 | Bộ 160 | strace | 282 | 99 % | 0.001 |
| x86 | Bộ 160 | pcap | 180 | 93 % | 0.014 |

## Theo phần của tập chia (train = dataset trong mẫu)

| chip | lab | part | lần chấm | cùng họ | TB |Δπ| |
|---|---|---|---|---|---|
| arm | Bộ 160 | train | 496 | 96 % | 0.005 |
| arm | Bộ 160 | val | 122 | 100 % | 0.005 |
| mips | Bộ 160 | train | 693 | 96 % | 0.005 |
| mips | Bộ 160 | val | 168 | 99 % | 0.003 |
| mipsel | Bộ 160 | val | 167 | 96 % | 0.004 |
| mipsel | Bộ 160 | train | 550 | 98 % | 0.003 |
| x86 | Bộ 160 | train | 623 | 95 % | 0.004 |
| x86 | Bộ 160 | val | 103 | 99 % | 0.008 |

## Tầm cuối của từng nguồn (kết luận của mô hình cho cả lần chạy)

| chip | lần chạy | nguồn | hash | cùng họ |
|---|---|---|---|---|
| arm | Bộ 160 | pcap | 31 | 97 % |
| arm | Bộ 160 | strace | 31 | 100 % |
| x86 | Bộ 160 | pcap | 33 | 94 % |
| mipsel | Bộ 160 | sar | 30 | 97 % |
| x86 | Bộ 160 | strace | 33 | 97 % |
| mips | Bộ 160 | pcap | 37 | 95 % |
| mipsel | Bộ 160 | pcap | 31 | 97 % |
| mipsel | Bộ 160 | strace | 31 | 100 % |
| mips | Bộ 160 | strace | 37 | 97 % |
| x86 | Bộ 160 | sar | 33 | 94 % |
| arm | Bộ 160 | sar | 31 | 97 % |
| mips | Bộ 160 | sar | 36 | 94 % |
