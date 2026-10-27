# Mô hình (malfam) chấm sandbox vs dataset cùng hash

Mỗi ô tính trên mọi (hash, tầm) chấm được ở cả hai bên. `cùng họ` = mô hình đoán cùng 1 họ; `mã độc` = đoán khác Benign (sandbox / dataset); |Δπ| = chênh điểm tin cậy.

## Theo lần chạy và nguồn

| chip | lab | mod | lần chấm | cùng họ | mã độc sandbox | mã độc dataset | TB |Δπ| |
|---|---|---|---|---|---|---|---|
| arm | R1 (chưa responder) | strace | 77 | 100 % | 100 % | 100 % | 0.000 |
| arm | R1 (chưa responder) | sar | 80 | 88 % | 100 % | 100 % | 0.003 |
| arm | R1 (chưa responder) | pcap | 46 | 89 % | 100 % | 100 % | 0.016 |
| arm | Chốt (Lặp 2) | strace | 77 | 100 % | 100 % | 100 % | 0.000 |
| arm | Chốt (Lặp 2) | sar | 80 | 85 % | 100 % | 100 % | 0.003 |
| arm | Chốt (Lặp 2) | pcap | 48 | 90 % | 100 % | 100 % | 0.016 |
| mips | R1 (chưa responder) | strace | 95 | 95 % | 100 % | 100 % | 0.001 |
| mips | R1 (chưa responder) | sar | 80 | 76 % | 100 % | 100 % | 0.004 |
| mips | R1 (chưa responder) | pcap | 58 | 71 % | 100 % | 100 % | 0.012 |
| mips | Chốt (K⁗) | strace | 95 | 93 % | 100 % | 100 % | 0.001 |
| mips | Chốt (K⁗) | sar | 80 | 78 % | 100 % | 100 % | 0.005 |
| mips | Chốt (K⁗) | pcap | 58 | 71 % | 100 % | 100 % | 0.012 |
| mipsel | Lần 1 | strace | 94 | 100 % | 100 % | 100 % | 0.000 |
| mipsel | Lần 1 | sar | 68 | 85 % | 100 % | 100 % | 0.003 |
| mipsel | Lần 1 | pcap | 57 | 89 % | 100 % | 100 % | 0.012 |
| x86 | Lần 1 (3 máy) | strace | 100 | 96 % | 100 % | 100 % | 0.001 |
| x86 | Lần 1 (3 máy) | sar | 72 | 69 % | 100 % | 100 % | 0.004 |
| x86 | Lần 1 (3 máy) | pcap | 59 | 80 % | 100 % | 100 % | 0.012 |
| x86 | Đợt 1 (1 máy) | strace | 100 | 98 % | 100 % | 100 % | 0.001 |
| x86 | Đợt 1 (1 máy) | sar | 80 | 71 % | 100 % | 100 % | 0.004 |
| x86 | Đợt 1 (1 máy) | pcap | 59 | 80 % | 100 % | 100 % | 0.012 |

## Theo phần của tập chia (train = dataset trong mẫu)

| chip | lab | part | lần chấm | cùng họ | mã độc sandbox | mã độc dataset | TB |Δπ| |
|---|---|---|---|---|---|---|---|
| arm | R1 (chưa responder) | test | 59 | 95 % | 100 % | 100 % | 0.005 |
| arm | R1 (chưa responder) | train | 97 | 88 % | 100 % | 100 % | 0.004 |
| arm | R1 (chưa responder) | val | 47 | 100 % | 100 % | 100 % | 0.006 |
| arm | Chốt (Lặp 2) | test | 61 | 92 % | 100 % | 100 % | 0.006 |
| arm | Chốt (Lặp 2) | train | 97 | 88 % | 100 % | 100 % | 0.004 |
| arm | Chốt (Lặp 2) | val | 47 | 100 % | 100 % | 100 % | 0.005 |
| mips | R1 (chưa responder) | train | 185 | 78 % | 100 % | 100 % | 0.005 |
| mips | R1 (chưa responder) | val | 48 | 100 % | 100 % | 100 % | 0.004 |
| mips | Chốt (K⁗) | train | 185 | 77 % | 100 % | 100 % | 0.005 |
| mips | Chốt (K⁗) | val | 48 | 100 % | 100 % | 100 % | 0.004 |
| mipsel | Lần 1 | val | 47 | 89 % | 100 % | 100 % | 0.005 |
| mipsel | Lần 1 | test | 70 | 99 % | 100 % | 100 % | 0.005 |
| mipsel | Lần 1 | train | 102 | 90 % | 100 % | 100 % | 0.004 |
| x86 | Lần 1 (3 máy) | train | 159 | 81 % | 100 % | 100 % | 0.005 |
| x86 | Lần 1 (3 máy) | val | 48 | 83 % | 100 % | 100 % | 0.005 |
| x86 | Lần 1 (3 máy) | test | 24 | 100 % | 100 % | 100 % | 0.003 |
| x86 | Đợt 1 (1 máy) | train | 167 | 83 % | 100 % | 100 % | 0.004 |
| x86 | Đợt 1 (1 máy) | val | 48 | 83 % | 100 % | 100 % | 0.006 |
| x86 | Đợt 1 (1 máy) | test | 24 | 100 % | 100 % | 100 % | 0.004 |

## Tầm cuối của từng nguồn (kết luận của mô hình cho cả lần chạy)

| chip | lần chạy | nguồn | hash | cùng họ | mã độc sandbox | mã độc dataset |
|---|---|---|---|---|---|---|
| arm | Chốt (Lặp 2) | strace | 10 | 100 % | 100 % | 100 % |
| arm | R1 (chưa responder) | pcap | 10 | 90 % | 100 % | 100 % |
| arm | Chốt (Lặp 2) | pcap | 10 | 90 % | 100 % | 100 % |
| arm | R1 (chưa responder) | strace | 10 | 100 % | 100 % | 100 % |
| mipsel | Lần 1 | sar | 9 | 89 % | 100 % | 100 % |
| x86 | Đợt 1 (1 máy) | pcap | 10 | 80 % | 100 % | 100 % |
| mips | R1 (chưa responder) | pcap | 10 | 70 % | 100 % | 100 % |
| mipsel | Lần 1 | pcap | 10 | 90 % | 100 % | 100 % |
| mips | Chốt (K⁗) | pcap | 10 | 70 % | 100 % | 100 % |
| mipsel | Lần 1 | strace | 10 | 100 % | 100 % | 100 % |
| x86 | Lần 1 (3 máy) | pcap | 10 | 80 % | 100 % | 100 % |
| mips | Chốt (K⁗) | strace | 10 | 90 % | 100 % | 100 % |
| mips | R1 (chưa responder) | strace | 10 | 80 % | 100 % | 100 % |
| x86 | Đợt 1 (1 máy) | sar | 10 | 70 % | 100 % | 100 % |
| arm | Chốt (Lặp 2) | sar | 10 | 90 % | 100 % | 100 % |
| mips | R1 (chưa responder) | sar | 10 | 70 % | 100 % | 100 % |
| x86 | Lần 1 (3 máy) | sar | 9 | 67 % | 100 % | 100 % |
| mips | Chốt (K⁗) | sar | 10 | 70 % | 100 % | 100 % |
| arm | R1 (chưa responder) | sar | 10 | 90 % | 100 % | 100 % |
| x86 | Lần 1 (3 máy) | strace | 10 | 90 % | 100 % | 100 % |
| x86 | Đợt 1 (1 máy) | strace | 10 | 100 % | 100 % | 100 % |
