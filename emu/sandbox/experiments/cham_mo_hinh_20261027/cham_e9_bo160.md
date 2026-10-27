# Mô hình (malfam) chấm sandbox vs dataset cùng hash

Mỗi ô tính trên mọi (hash, tầm) chấm được ở cả hai bên. `cùng họ` = mô hình ra cùng 1 kết luận; malfam không có lớp Benign nên không đo được 'nhận ra mã độc' (luôn gọi là mã độc); |Δπ| = chênh điểm tin cậy.

## Theo lần chạy và nguồn

| chip | lab | mod | lần chấm | cùng họ | TB |Δπ| |
|---|---|---|---|---|---|
| arm | Bộ 160 | pcap | 173 | 95 % | 0.017 |
| arm | Bộ 160 | strace | 286 | 99 % | 0.000 |
| arm | Bộ 160 | sar | 320 | 95 % | 0.002 |
| mips | Bộ 160 | sar | 312 | 96 % | 0.003 |
| mips | Bộ 160 | strace | 382 | 99 % | 0.000 |
| mips | Bộ 160 | pcap | 237 | 94 % | 0.013 |
| mipsel | Bộ 160 | pcap | 238 | 97 % | 0.011 |
| mipsel | Bộ 160 | strace | 387 | 100 % | 0.000 |
| mipsel | Bộ 160 | sar | 308 | 97 % | 0.002 |
| x86 | Bộ 160 | pcap | 220 | 95 % | 0.015 |
| x86 | Bộ 160 | strace | 347 | 99 % | 0.001 |
| x86 | Bộ 160 | sar | 320 | 95 % | 0.003 |

## Theo phần của tập chia (train = dataset trong mẫu)

| chip | lab | part | lần chấm | cùng họ | TB |Δπ| |
|---|---|---|---|---|---|
| arm | Bộ 160 | train | 496 | 96 % | 0.005 |
| arm | Bộ 160 | test | 161 | 94 % | 0.005 |
| arm | Bộ 160 | val | 122 | 100 % | 0.005 |
| mips | Bộ 160 | train | 693 | 96 % | 0.005 |
| mips | Bộ 160 | val | 168 | 99 % | 0.003 |
| mips | Bộ 160 | test | 70 | 100 % | 0.005 |
| mipsel | Bộ 160 | val | 167 | 96 % | 0.004 |
| mipsel | Bộ 160 | train | 550 | 98 % | 0.003 |
| mipsel | Bộ 160 | test | 216 | 100 % | 0.004 |
| x86 | Bộ 160 | train | 623 | 95 % | 0.004 |
| x86 | Bộ 160 | test | 161 | 99 % | 0.006 |
| x86 | Bộ 160 | val | 103 | 99 % | 0.008 |

## Tầm cuối của từng nguồn (kết luận của mô hình cho cả lần chạy)

| chip | lần chạy | nguồn | hash | cùng họ |
|---|---|---|---|---|
| arm | Bộ 160 | pcap | 40 | 98 % |
| arm | Bộ 160 | strace | 40 | 100 % |
| x86 | Bộ 160 | pcap | 40 | 95 % |
| mipsel | Bộ 160 | sar | 39 | 97 % |
| mipsel | Bộ 160 | strace | 40 | 100 % |
| mipsel | Bộ 160 | pcap | 40 | 98 % |
| mips | Bộ 160 | strace | 40 | 98 % |
| mips | Bộ 160 | pcap | 40 | 95 % |
| x86 | Bộ 160 | strace | 40 | 98 % |
| arm | Bộ 160 | sar | 40 | 95 % |
| mips | Bộ 160 | sar | 39 | 95 % |
| x86 | Bộ 160 | sar | 40 | 95 % |
