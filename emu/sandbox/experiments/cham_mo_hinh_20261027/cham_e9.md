# Mô hình (malfam) chấm sandbox vs dataset cùng hash

Mỗi ô tính trên mọi (hash, tầm) chấm được ở cả hai bên. `cùng họ` = mô hình ra cùng 1 kết luận; malfam không có lớp Benign nên không đo được 'nhận ra mã độc' (luôn gọi là mã độc); |Δπ| = chênh điểm tin cậy.

## Theo lần chạy và nguồn

| chip | lab | mod | lần chấm | cùng họ | TB |Δπ| |
|---|---|---|---|---|---|
| arm | R1 (chưa responder) | strace | 77 | 100 % | 0.000 |
| arm | R1 (chưa responder) | sar | 80 | 88 % | 0.003 |
| arm | R1 (chưa responder) | pcap | 46 | 89 % | 0.016 |
| arm | Chốt (Lặp 2) | strace | 77 | 100 % | 0.000 |
| arm | Chốt (Lặp 2) | sar | 80 | 85 % | 0.003 |
| arm | Chốt (Lặp 2) | pcap | 48 | 90 % | 0.016 |
| mips | R1 (chưa responder) | strace | 95 | 95 % | 0.001 |
| mips | R1 (chưa responder) | sar | 80 | 76 % | 0.004 |
| mips | R1 (chưa responder) | pcap | 58 | 71 % | 0.012 |
| mips | Chốt (K⁗) | strace | 95 | 93 % | 0.001 |
| mips | Chốt (K⁗) | sar | 80 | 78 % | 0.005 |
| mips | Chốt (K⁗) | pcap | 58 | 71 % | 0.012 |
| mipsel | Lần 1 | strace | 94 | 100 % | 0.000 |
| mipsel | Lần 1 | sar | 68 | 85 % | 0.003 |
| mipsel | Lần 1 | pcap | 57 | 89 % | 0.012 |
| x86 | Lần 1 (3 máy) | strace | 100 | 96 % | 0.001 |
| x86 | Lần 1 (3 máy) | sar | 72 | 69 % | 0.004 |
| x86 | Lần 1 (3 máy) | pcap | 59 | 80 % | 0.012 |
| x86 | Đợt 1 (1 máy) | strace | 100 | 98 % | 0.001 |
| x86 | Đợt 1 (1 máy) | sar | 80 | 71 % | 0.004 |
| x86 | Đợt 1 (1 máy) | pcap | 59 | 80 % | 0.012 |
| arm | Đợt 2 | strace | 77 | 100 % | 0.000 |
| arm | Đợt 2 | sar | 80 | 85 % | 0.003 |
| arm | Đợt 2 | pcap | 47 | 91 % | 0.015 |
| mips | Đợt 2 | strace | 95 | 93 % | 0.001 |
| mips | Đợt 2 | sar | 80 | 79 % | 0.005 |
| mips | Đợt 2 | pcap | 58 | 71 % | 0.014 |
| mipsel | Đợt 2 | strace | 94 | 100 % | 0.000 |
| mipsel | Đợt 2 | sar | 68 | 84 % | 0.003 |
| mipsel | Đợt 2 | pcap | 57 | 89 % | 0.011 |
| x86 | Đợt 2 | strace | 100 | 98 % | 0.001 |
| x86 | Đợt 2 | sar | 80 | 71 % | 0.003 |
| x86 | Đợt 2 | pcap | 58 | 79 % | 0.013 |

## Theo phần của tập chia (train = dataset trong mẫu)

| chip | lab | part | lần chấm | cùng họ | TB |Δπ| |
|---|---|---|---|---|---|
| arm | R1 (chưa responder) | test | 59 | 95 % | 0.005 |
| arm | R1 (chưa responder) | train | 97 | 88 % | 0.004 |
| arm | R1 (chưa responder) | val | 47 | 100 % | 0.006 |
| arm | Chốt (Lặp 2) | test | 61 | 92 % | 0.006 |
| arm | Chốt (Lặp 2) | train | 97 | 88 % | 0.004 |
| arm | Chốt (Lặp 2) | val | 47 | 100 % | 0.005 |
| mips | R1 (chưa responder) | train | 185 | 78 % | 0.005 |
| mips | R1 (chưa responder) | val | 48 | 100 % | 0.004 |
| mips | Chốt (K⁗) | train | 185 | 77 % | 0.005 |
| mips | Chốt (K⁗) | val | 48 | 100 % | 0.004 |
| mipsel | Lần 1 | val | 47 | 89 % | 0.005 |
| mipsel | Lần 1 | test | 70 | 99 % | 0.005 |
| mipsel | Lần 1 | train | 102 | 90 % | 0.004 |
| x86 | Lần 1 (3 máy) | train | 159 | 81 % | 0.005 |
| x86 | Lần 1 (3 máy) | val | 48 | 83 % | 0.005 |
| x86 | Lần 1 (3 máy) | test | 24 | 100 % | 0.003 |
| x86 | Đợt 1 (1 máy) | train | 167 | 83 % | 0.004 |
| x86 | Đợt 1 (1 máy) | val | 48 | 83 % | 0.006 |
| x86 | Đợt 1 (1 máy) | test | 24 | 100 % | 0.004 |
| arm | Đợt 2 | test | 61 | 92 % | 0.006 |
| arm | Đợt 2 | train | 97 | 89 % | 0.004 |
| arm | Đợt 2 | val | 46 | 100 % | 0.005 |
| mips | Đợt 2 | train | 185 | 78 % | 0.006 |
| mips | Đợt 2 | val | 48 | 100 % | 0.004 |
| mipsel | Đợt 2 | val | 47 | 89 % | 0.005 |
| mipsel | Đợt 2 | test | 70 | 97 % | 0.005 |
| mipsel | Đợt 2 | train | 102 | 90 % | 0.003 |
| x86 | Đợt 2 | train | 166 | 83 % | 0.005 |
| x86 | Đợt 2 | val | 48 | 83 % | 0.005 |
| x86 | Đợt 2 | test | 24 | 100 % | 0.005 |

## Tầm cuối của từng nguồn (kết luận của mô hình cho cả lần chạy)

| chip | lần chạy | nguồn | hash | cùng họ |
|---|---|---|---|---|
| arm | R1 (chưa responder) | strace | 10 | 100 % |
| arm | Chốt (Lặp 2) | pcap | 10 | 90 % |
| arm | R1 (chưa responder) | pcap | 10 | 90 % |
| arm | Đợt 2 | pcap | 10 | 90 % |
| arm | Chốt (Lặp 2) | strace | 10 | 100 % |
| arm | Đợt 2 | strace | 10 | 100 % |
| mipsel | Lần 1 | sar | 9 | 89 % |
| mipsel | Đợt 2 | sar | 9 | 89 % |
| x86 | Đợt 2 | pcap | 10 | 80 % |
| mipsel | Đợt 2 | strace | 10 | 100 % |
| mips | Đợt 2 | pcap | 10 | 70 % |
| mipsel | Đợt 2 | pcap | 10 | 90 % |
| mips | Chốt (K⁗) | pcap | 10 | 70 % |
| mipsel | Lần 1 | pcap | 10 | 90 % |
| mips | R1 (chưa responder) | pcap | 10 | 70 % |
| x86 | Đợt 1 (1 máy) | pcap | 10 | 80 % |
| mipsel | Lần 1 | strace | 10 | 100 % |
| x86 | Lần 1 (3 máy) | pcap | 10 | 80 % |
| mips | R1 (chưa responder) | strace | 10 | 80 % |
| mips | Đợt 2 | strace | 10 | 80 % |
| mips | Chốt (K⁗) | strace | 10 | 90 % |
| arm | Đợt 2 | sar | 10 | 90 % |
| arm | R1 (chưa responder) | sar | 10 | 90 % |
| x86 | Đợt 2 | sar | 10 | 70 % |
| mips | Đợt 2 | sar | 10 | 70 % |
| mips | Chốt (K⁗) | sar | 10 | 70 % |
| arm | Chốt (Lặp 2) | sar | 10 | 90 % |
| x86 | Đợt 1 (1 máy) | sar | 10 | 70 % |
| x86 | Lần 1 (3 máy) | sar | 9 | 67 % |
| mips | R1 (chưa responder) | sar | 10 | 70 % |
| x86 | Lần 1 (3 máy) | strace | 10 | 90 % |
| x86 | Đợt 1 (1 máy) | strace | 10 | 100 % |
| x86 | Đợt 2 | strace | 10 | 100 % |
