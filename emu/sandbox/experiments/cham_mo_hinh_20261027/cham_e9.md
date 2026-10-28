# Mô hình (malfam) chấm sandbox vs dataset cùng hash

Mỗi ô tính trên mọi (hash, tầm) chấm được ở cả hai bên. `cùng họ` = mô hình ra cùng 1 kết luận; malfam không có lớp Benign nên không đo được 'nhận ra mã độc' (luôn gọi là mã độc); |Δπ| = chênh điểm tin cậy.

## Theo lần chạy và nguồn

| chip | lab | mod | lần chấm | cùng họ | TB |Δπ| |
|---|---|---|---|---|---|
| arm | R1 (chưa responder) | strace | 55 | 100 % | 0.000 |
| arm | R1 (chưa responder) | sar | 56 | 86 % | 0.003 |
| arm | R1 (chưa responder) | pcap | 33 | 88 % | 0.016 |
| arm | Chốt (Lặp 2) | strace | 55 | 100 % | 0.000 |
| arm | Chốt (Lặp 2) | sar | 56 | 86 % | 0.002 |
| arm | Chốt (Lặp 2) | pcap | 33 | 88 % | 0.016 |
| mips | R1 (chưa responder) | strace | 95 | 95 % | 0.001 |
| mips | R1 (chưa responder) | sar | 80 | 76 % | 0.004 |
| mips | R1 (chưa responder) | pcap | 58 | 71 % | 0.012 |
| mips | Chốt (K⁗) | strace | 95 | 93 % | 0.001 |
| mips | Chốt (K⁗) | sar | 80 | 78 % | 0.005 |
| mips | Chốt (K⁗) | pcap | 58 | 71 % | 0.012 |
| mipsel | Lần 1 | strace | 65 | 100 % | 0.000 |
| mipsel | Lần 1 | sar | 44 | 80 % | 0.003 |
| mipsel | Lần 1 | pcap | 40 | 85 % | 0.011 |
| x86 | Lần 1 (3 máy) | strace | 90 | 96 % | 0.001 |
| x86 | Lần 1 (3 máy) | sar | 64 | 66 % | 0.005 |
| x86 | Lần 1 (3 máy) | pcap | 53 | 77 % | 0.012 |
| x86 | Đợt 1 (1 máy) | strace | 90 | 98 % | 0.001 |
| x86 | Đợt 1 (1 máy) | sar | 72 | 68 % | 0.004 |
| x86 | Đợt 1 (1 máy) | pcap | 53 | 77 % | 0.012 |
| arm | Đợt 2 | strace | 55 | 100 % | 0.000 |
| arm | Đợt 2 | sar | 56 | 86 % | 0.002 |
| arm | Đợt 2 | pcap | 32 | 91 % | 0.015 |
| mips | Đợt 2 | strace | 95 | 93 % | 0.001 |
| mips | Đợt 2 | sar | 80 | 79 % | 0.005 |
| mips | Đợt 2 | pcap | 58 | 71 % | 0.014 |
| mipsel | Đợt 2 | strace | 65 | 100 % | 0.000 |
| mipsel | Đợt 2 | sar | 44 | 80 % | 0.003 |
| mipsel | Đợt 2 | pcap | 40 | 85 % | 0.010 |
| x86 | Đợt 2 | strace | 90 | 98 % | 0.001 |
| x86 | Đợt 2 | sar | 72 | 68 % | 0.004 |
| x86 | Đợt 2 | pcap | 52 | 77 % | 0.012 |

## Theo phần của tập chia (train = dataset trong mẫu)

| chip | lab | part | lần chấm | cùng họ | TB |Δπ| |
|---|---|---|---|---|---|
| arm | R1 (chưa responder) | train | 97 | 88 % | 0.004 |
| arm | R1 (chưa responder) | val | 47 | 100 % | 0.006 |
| arm | Chốt (Lặp 2) | train | 97 | 88 % | 0.004 |
| arm | Chốt (Lặp 2) | val | 47 | 100 % | 0.005 |
| mips | R1 (chưa responder) | train | 185 | 78 % | 0.005 |
| mips | R1 (chưa responder) | val | 48 | 100 % | 0.004 |
| mips | Chốt (K⁗) | train | 185 | 77 % | 0.005 |
| mips | Chốt (K⁗) | val | 48 | 100 % | 0.004 |
| mipsel | Lần 1 | val | 47 | 89 % | 0.005 |
| mipsel | Lần 1 | train | 102 | 90 % | 0.004 |
| x86 | Lần 1 (3 máy) | train | 159 | 81 % | 0.005 |
| x86 | Lần 1 (3 máy) | val | 48 | 83 % | 0.005 |
| x86 | Đợt 1 (1 máy) | train | 167 | 83 % | 0.004 |
| x86 | Đợt 1 (1 máy) | val | 48 | 83 % | 0.006 |
| arm | Đợt 2 | train | 97 | 89 % | 0.004 |
| arm | Đợt 2 | val | 46 | 100 % | 0.005 |
| mips | Đợt 2 | train | 185 | 78 % | 0.006 |
| mips | Đợt 2 | val | 48 | 100 % | 0.004 |
| mipsel | Đợt 2 | val | 47 | 89 % | 0.005 |
| mipsel | Đợt 2 | train | 102 | 90 % | 0.003 |
| x86 | Đợt 2 | train | 166 | 83 % | 0.005 |
| x86 | Đợt 2 | val | 48 | 83 % | 0.005 |

## Tầm cuối của từng nguồn (kết luận của mô hình cho cả lần chạy)

| chip | lần chạy | nguồn | hash | cùng họ |
|---|---|---|---|---|
| arm | R1 (chưa responder) | strace | 7 | 100 % |
| arm | R1 (chưa responder) | pcap | 7 | 86 % |
| arm | Đợt 2 | strace | 7 | 100 % |
| arm | Đợt 2 | pcap | 7 | 86 % |
| arm | Chốt (Lặp 2) | pcap | 7 | 86 % |
| arm | Chốt (Lặp 2) | strace | 7 | 100 % |
| x86 | Đợt 2 | pcap | 9 | 78 % |
| mipsel | Lần 1 | sar | 6 | 83 % |
| mipsel | Đợt 2 | sar | 6 | 83 % |
| mips | Đợt 2 | pcap | 10 | 70 % |
| x86 | Lần 1 (3 máy) | pcap | 9 | 78 % |
| mips | Chốt (K⁗) | pcap | 10 | 70 % |
| mips | R1 (chưa responder) | pcap | 10 | 70 % |
| mipsel | Đợt 2 | pcap | 7 | 86 % |
| mipsel | Lần 1 | pcap | 7 | 86 % |
| mipsel | Lần 1 | strace | 7 | 100 % |
| x86 | Đợt 1 (1 máy) | pcap | 9 | 78 % |
| mipsel | Đợt 2 | strace | 7 | 100 % |
| mips | Chốt (K⁗) | strace | 10 | 90 % |
| mips | Đợt 2 | strace | 10 | 80 % |
| mips | R1 (chưa responder) | strace | 10 | 80 % |
| arm | R1 (chưa responder) | sar | 7 | 86 % |
| arm | Đợt 2 | sar | 7 | 86 % |
| mips | Chốt (K⁗) | sar | 10 | 70 % |
| mips | R1 (chưa responder) | sar | 10 | 70 % |
| x86 | Đợt 2 | sar | 9 | 67 % |
| mips | Đợt 2 | sar | 10 | 70 % |
| arm | Chốt (Lặp 2) | sar | 7 | 86 % |
| x86 | Lần 1 (3 máy) | sar | 8 | 62 % |
| x86 | Đợt 1 (1 máy) | sar | 9 | 67 % |
| x86 | Đợt 2 | strace | 9 | 100 % |
| x86 | Lần 1 (3 máy) | strace | 9 | 89 % |
| x86 | Đợt 1 (1 máy) | strace | 9 | 100 % |
