# Mô hình (mirai) chấm sandbox vs dataset cùng hash

Mỗi ô tính trên mọi (hash, tầm) chấm được ở cả hai bên. `cùng họ` = mô hình ra cùng 1 kết luận; `Mirai` = gọi là Mirai (sandbox / dataset), chỉ hash nhãn Mirai; |Δπ| = chênh điểm tin cậy.

## Theo lần chạy và nguồn

| chip | lab | mod | lần chấm | cùng họ | Mirai sandbox | Mirai dataset | TB |Δπ| |
|---|---|---|---|---|---|---|---|
| arm | Bộ 160 | sar | 304 | 100 % | 100 % | 100 % | 0.000 |
| arm | Bộ 160 | pcap | 163 | 85 % | 88 % | 91 % | 0.024 |
| arm | Bộ 160 | strace | 267 | 100 % | 100 % | 100 % | 0.000 |
| mips | Bộ 160 | sar | 296 | 92 % | 92 % | 100 % | 0.001 |
| mips | Bộ 160 | pcap | 226 | 87 % | 86 % | 100 % | 0.049 |
| mips | Bộ 160 | strace | 363 | 100 % | 100 % | 100 % | 0.000 |
| mipsel | Bộ 160 | sar | 296 | 95 % | 95 % | 100 % | 0.000 |
| mipsel | Bộ 160 | strace | 367 | 100 % | 100 % | 100 % | 0.000 |
| mipsel | Bộ 160 | pcap | 226 | 85 % | 85 % | 100 % | 0.050 |
| x86 | Bộ 160 | sar | 304 | 86 % | 86 % | 100 % | 0.002 |
| x86 | Bộ 160 | pcap | 208 | 81 % | 80 % | 99 % | 0.049 |
| x86 | Bộ 160 | strace | 327 | 100 % | 100 % | 100 % | 0.000 |

## Theo phần của tập chia (train = dataset trong mẫu)

| chip | lab | part | lần chấm | cùng họ | Mirai sandbox | Mirai dataset | TB |Δπ| |
|---|---|---|---|---|---|---|---|
| arm | Bộ 160 | train | 472 | 98 % | 97 % | 99 % | 0.003 |
| arm | Bộ 160 | val | 122 | 96 % | 98 % | 97 % | 0.006 |
| arm | Bộ 160 | test | 140 | 93 % | 97 % | 96 % | 0.012 |
| mips | Bộ 160 | train | 647 | 94 % | 94 % | 100 % | 0.014 |
| mips | Bộ 160 | val | 168 | 94 % | 94 % | 100 % | 0.008 |
| mips | Bộ 160 | test | 70 | 97 % | 96 % | 99 % | 0.014 |
| mipsel | Bộ 160 | val | 143 | 90 % | 90 % | 100 % | 0.016 |
| mipsel | Bộ 160 | test | 216 | 97 % | 97 % | 100 % | 0.011 |
| mipsel | Bộ 160 | train | 530 | 95 % | 95 % | 100 % | 0.013 |
| x86 | Bộ 160 | test | 161 | 94 % | 92 % | 98 % | 0.006 |
| x86 | Bộ 160 | train | 575 | 91 % | 91 % | 100 % | 0.014 |
| x86 | Bộ 160 | val | 103 | 82 % | 82 % | 100 % | 0.018 |

## Tầm cuối của từng nguồn (kết luận của mô hình cho cả lần chạy)

| chip | lần chạy | nguồn | hash | cùng họ | Mirai sandbox | Mirai dataset |
|---|---|---|---|---|---|---|
| arm | Bộ 160 | strace | 38 | 100 % | 100 % | 100 % |
| arm | Bộ 160 | pcap | 38 | 92 % | 100 % | 92 % |
| x86 | Bộ 160 | pcap | 38 | 97 % | 97 % | 100 % |
| mips | Bộ 160 | strace | 38 | 100 % | 100 % | 100 % |
| mips | Bộ 160 | pcap | 38 | 100 % | 100 % | 100 % |
| x86 | Bộ 160 | strace | 38 | 100 % | 100 % | 100 % |
| mipsel | Bộ 160 | strace | 38 | 100 % | 100 % | 100 % |
| mipsel | Bộ 160 | pcap | 38 | 97 % | 97 % | 100 % |
| x86 | Bộ 160 | sar | 38 | 92 % | 92 % | 100 % |
| arm | Bộ 160 | sar | 38 | 100 % | 100 % | 100 % |
| mipsel | Bộ 160 | sar | 37 | 100 % | 100 % | 100 % |
| mips | Bộ 160 | sar | 37 | 100 % | 100 % | 100 % |
