# Mô hình (mirai) chấm sandbox vs dataset cùng hash

Mỗi ô tính trên mọi (hash, tầm) chấm được ở cả hai bên. `cùng họ` = mô hình ra cùng 1 kết luận; `Mirai` = gọi là Mirai (sandbox / dataset), chỉ hash nhãn Mirai; |Δπ| = chênh điểm tin cậy.

## Theo lần chạy và nguồn

| chip | lab | mod | lần chấm | cùng họ | Mirai sandbox | Mirai dataset | TB |Δπ| |
|---|---|---|---|---|---|---|---|
| arm | Bộ 160 | pcap | 131 | 89 % | 89 % | 94 % | 0.018 |
| arm | Bộ 160 | sar | 240 | 100 % | 100 % | 100 % | 0.000 |
| arm | Bộ 160 | strace | 223 | 100 % | 100 % | 100 % | 0.000 |
| mips | Bộ 160 | pcap | 208 | 87 % | 87 % | 100 % | 0.048 |
| mips | Bộ 160 | sar | 272 | 92 % | 92 % | 100 % | 0.001 |
| mips | Bộ 160 | strace | 335 | 100 % | 100 % | 100 % | 0.000 |
| mipsel | Bộ 160 | pcap | 172 | 84 % | 84 % | 100 % | 0.052 |
| mipsel | Bộ 160 | sar | 224 | 93 % | 93 % | 100 % | 0.000 |
| mipsel | Bộ 160 | strace | 277 | 100 % | 100 % | 100 % | 0.000 |
| x86 | Bộ 160 | pcap | 168 | 78 % | 78 % | 100 % | 0.056 |
| x86 | Bộ 160 | sar | 248 | 85 % | 85 % | 100 % | 0.002 |
| x86 | Bộ 160 | strace | 262 | 100 % | 100 % | 100 % | 0.000 |

## Theo phần của tập chia (train = dataset trong mẫu)

| chip | lab | part | lần chấm | cùng họ | Mirai sandbox | Mirai dataset | TB |Δπ| |
|---|---|---|---|---|---|---|---|
| arm | Bộ 160 | train | 472 | 98 % | 97 % | 99 % | 0.003 |
| arm | Bộ 160 | val | 122 | 96 % | 98 % | 97 % | 0.006 |
| mips | Bộ 160 | train | 647 | 94 % | 94 % | 100 % | 0.014 |
| mips | Bộ 160 | val | 168 | 94 % | 94 % | 100 % | 0.008 |
| mipsel | Bộ 160 | val | 143 | 90 % | 90 % | 100 % | 0.016 |
| mipsel | Bộ 160 | train | 530 | 95 % | 95 % | 100 % | 0.013 |
| x86 | Bộ 160 | train | 575 | 91 % | 91 % | 100 % | 0.014 |
| x86 | Bộ 160 | val | 103 | 82 % | 82 % | 100 % | 0.018 |

## Tầm cuối của từng nguồn (kết luận của mô hình cho cả lần chạy)

| chip | lần chạy | nguồn | hash | cùng họ | Mirai sandbox | Mirai dataset |
|---|---|---|---|---|---|---|
| arm | Bộ 160 | pcap | 30 | 97 % | 100 % | 97 % |
| arm | Bộ 160 | strace | 30 | 100 % | 100 % | 100 % |
| x86 | Bộ 160 | pcap | 31 | 97 % | 97 % | 100 % |
| mips | Bộ 160 | pcap | 35 | 100 % | 100 % | 100 % |
| x86 | Bộ 160 | strace | 31 | 100 % | 100 % | 100 % |
| mipsel | Bộ 160 | pcap | 29 | 97 % | 97 % | 100 % |
| mips | Bộ 160 | strace | 35 | 100 % | 100 % | 100 % |
| mipsel | Bộ 160 | strace | 29 | 100 % | 100 % | 100 % |
| arm | Bộ 160 | sar | 30 | 100 % | 100 % | 100 % |
| mipsel | Bộ 160 | sar | 28 | 100 % | 100 % | 100 % |
| x86 | Bộ 160 | sar | 31 | 94 % | 94 % | 100 % |
| mips | Bộ 160 | sar | 34 | 100 % | 100 % | 100 % |
