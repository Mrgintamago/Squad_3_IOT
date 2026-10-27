# Mô hình (mirai) chấm sandbox vs dataset cùng hash

Mỗi ô tính trên mọi (hash, tầm) chấm được ở cả hai bên. `cùng họ` = mô hình ra cùng 1 kết luận; `Mirai` = gọi là Mirai (sandbox / dataset), chỉ hash nhãn Mirai; |Δπ| = chênh điểm tin cậy.

## Theo lần chạy và nguồn

| chip | lab | mod | lần chấm | cùng họ | Mirai sandbox | Mirai dataset | TB |Δπ| |
|---|---|---|---|---|---|---|---|
| arm | R1 (chưa responder) | sar | 56 | 100 % | 100 % | 100 % | 0.000 |
| arm | R1 (chưa responder) | pcap | 35 | 91 % | 94 % | 97 % | 0.019 |
| arm | R1 (chưa responder) | strace | 59 | 100 % | 100 % | 100 % | 0.000 |
| arm | Chốt (Lặp 2) | sar | 56 | 100 % | 100 % | 100 % | 0.000 |
| arm | Chốt (Lặp 2) | pcap | 37 | 95 % | 97 % | 97 % | 0.014 |
| arm | Chốt (Lặp 2) | strace | 59 | 100 % | 100 % | 100 % | 0.000 |
| mips | R1 (chưa responder) | sar | 56 | 80 % | 80 % | 100 % | 0.004 |
| mips | R1 (chưa responder) | pcap | 41 | 78 % | 78 % | 100 % | 0.055 |
| mips | R1 (chưa responder) | strace | 66 | 100 % | 100 % | 100 % | 0.000 |
| mips | Chốt (K⁗) | sar | 56 | 96 % | 96 % | 100 % | 0.002 |
| mips | Chốt (K⁗) | pcap | 41 | 85 % | 85 % | 100 % | 0.030 |
| mips | Chốt (K⁗) | strace | 66 | 100 % | 100 % | 100 % | 0.000 |
| mipsel | Lần 1 | sar | 48 | 98 % | 98 % | 100 % | 0.000 |
| mipsel | Lần 1 | pcap | 40 | 85 % | 85 % | 100 % | 0.061 |
| mipsel | Lần 1 | strace | 65 | 100 % | 100 % | 100 % | 0.000 |
| x86 | Lần 1 (3 máy) | sar | 48 | 69 % | 69 % | 100 % | 0.007 |
| x86 | Lần 1 (3 máy) | pcap | 41 | 71 % | 71 % | 100 % | 0.064 |
| x86 | Lần 1 (3 máy) | strace | 70 | 100 % | 100 % | 100 % | 0.000 |
| x86 | Đợt 1 (1 máy) | sar | 56 | 84 % | 84 % | 100 % | 0.002 |
| x86 | Đợt 1 (1 máy) | pcap | 41 | 80 % | 80 % | 100 % | 0.051 |
| x86 | Đợt 1 (1 máy) | strace | 70 | 100 % | 100 % | 100 % | 0.000 |
| arm | Đợt 2 | sar | 56 | 100 % | 100 % | 100 % | 0.000 |
| arm | Đợt 2 | pcap | 37 | 89 % | 92 % | 97 % | 0.024 |
| arm | Đợt 2 | strace | 59 | 100 % | 100 % | 100 % | 0.000 |
| mips | Đợt 2 | sar | 56 | 93 % | 93 % | 100 % | 0.001 |
| mips | Đợt 2 | pcap | 41 | 83 % | 83 % | 100 % | 0.056 |
| mips | Đợt 2 | strace | 66 | 100 % | 100 % | 100 % | 0.000 |
| mipsel | Đợt 2 | sar | 48 | 88 % | 88 % | 100 % | 0.001 |
| mipsel | Đợt 2 | pcap | 40 | 88 % | 88 % | 100 % | 0.042 |
| mipsel | Đợt 2 | strace | 65 | 100 % | 100 % | 100 % | 0.000 |
| x86 | Đợt 2 | sar | 56 | 91 % | 91 % | 100 % | 0.001 |
| x86 | Đợt 2 | pcap | 40 | 75 % | 75 % | 100 % | 0.051 |
| x86 | Đợt 2 | strace | 70 | 100 % | 100 % | 100 % | 0.000 |

## Theo phần của tập chia (train = dataset trong mẫu)

| chip | lab | part | lần chấm | cùng họ | Mirai sandbox | Mirai dataset | TB |Δπ| |
|---|---|---|---|---|---|---|---|
| arm | R1 (chưa responder) | train | 65 | 98 % | 98 % | 100 % | 0.003 |
| arm | R1 (chưa responder) | val | 47 | 100 % | 100 % | 100 % | 0.000 |
| arm | R1 (chưa responder) | test | 38 | 95 % | 97 % | 97 % | 0.013 |
| arm | Chốt (Lặp 2) | train | 65 | 98 % | 98 % | 100 % | 0.003 |
| arm | Chốt (Lặp 2) | val | 47 | 100 % | 100 % | 100 % | 0.000 |
| arm | Chốt (Lặp 2) | test | 40 | 98 % | 100 % | 98 % | 0.008 |
| mips | R1 (chưa responder) | train | 115 | 85 % | 85 % | 100 % | 0.016 |
| mips | R1 (chưa responder) | val | 48 | 94 % | 94 % | 100 % | 0.013 |
| mips | Chốt (K⁗) | train | 115 | 93 % | 93 % | 100 % | 0.012 |
| mips | Chốt (K⁗) | val | 48 | 100 % | 100 % | 100 % | 0.000 |
| mipsel | Lần 1 | val | 23 | 91 % | 91 % | 100 % | 0.027 |
| mipsel | Lần 1 | test | 48 | 98 % | 98 % | 100 % | 0.006 |
| mipsel | Lần 1 | train | 82 | 95 % | 95 % | 100 % | 0.019 |
| x86 | Lần 1 (3 máy) | test | 24 | 79 % | 79 % | 100 % | 0.016 |
| x86 | Lần 1 (3 máy) | train | 111 | 82 % | 82 % | 100 % | 0.021 |
| x86 | Lần 1 (3 máy) | val | 24 | 92 % | 92 % | 100 % | 0.011 |
| x86 | Đợt 1 (1 máy) | test | 24 | 88 % | 88 % | 100 % | 0.018 |
| x86 | Đợt 1 (1 máy) | train | 119 | 91 % | 91 % | 100 % | 0.012 |
| x86 | Đợt 1 (1 máy) | val | 24 | 88 % | 88 % | 100 % | 0.013 |
| arm | Đợt 2 | train | 66 | 97 % | 97 % | 100 % | 0.006 |
| arm | Đợt 2 | val | 46 | 100 % | 100 % | 100 % | 0.000 |
| arm | Đợt 2 | test | 40 | 95 % | 98 % | 98 % | 0.011 |
| mips | Đợt 2 | train | 115 | 92 % | 92 % | 100 % | 0.017 |
| mips | Đợt 2 | val | 48 | 96 % | 96 % | 100 % | 0.008 |
| mipsel | Đợt 2 | val | 23 | 96 % | 96 % | 100 % | 0.017 |
| mipsel | Đợt 2 | test | 48 | 98 % | 98 % | 100 % | 0.007 |
| mipsel | Đợt 2 | train | 82 | 89 % | 89 % | 100 % | 0.013 |
| x86 | Đợt 2 | test | 24 | 83 % | 83 % | 100 % | 0.033 |
| x86 | Đợt 2 | train | 118 | 92 % | 92 % | 100 % | 0.011 |
| x86 | Đợt 2 | val | 24 | 96 % | 96 % | 100 % | 0.001 |

## Tầm cuối của từng nguồn (kết luận của mô hình cho cả lần chạy)

| chip | lần chạy | nguồn | hash | cùng họ | Mirai sandbox | Mirai dataset |
|---|---|---|---|---|---|---|
| arm | R1 (chưa responder) | pcap | 7 | 100 % | 100 % | 100 % |
| arm | R1 (chưa responder) | strace | 7 | 100 % | 100 % | 100 % |
| arm | Chốt (Lặp 2) | pcap | 7 | 100 % | 100 % | 100 % |
| arm | Đợt 2 | strace | 7 | 100 % | 100 % | 100 % |
| arm | Chốt (Lặp 2) | strace | 7 | 100 % | 100 % | 100 % |
| arm | Đợt 2 | pcap | 7 | 100 % | 100 % | 100 % |
| x86 | Đợt 2 | pcap | 7 | 86 % | 86 % | 100 % |
| mipsel | Đợt 2 | pcap | 7 | 100 % | 100 % | 100 % |
| mipsel | Đợt 2 | strace | 7 | 100 % | 100 % | 100 % |
| x86 | Lần 1 (3 máy) | pcap | 7 | 86 % | 86 % | 100 % |
| mips | Chốt (K⁗) | pcap | 7 | 86 % | 86 % | 100 % |
| mips | R1 (chưa responder) | pcap | 7 | 86 % | 86 % | 100 % |
| mips | Đợt 2 | pcap | 7 | 100 % | 100 % | 100 % |
| x86 | Đợt 1 (1 máy) | pcap | 7 | 100 % | 100 % | 100 % |
| mipsel | Lần 1 | strace | 7 | 100 % | 100 % | 100 % |
| mipsel | Lần 1 | pcap | 7 | 100 % | 100 % | 100 % |
| mips | Đợt 2 | strace | 7 | 100 % | 100 % | 100 % |
| mips | R1 (chưa responder) | strace | 7 | 100 % | 100 % | 100 % |
| mips | Chốt (K⁗) | strace | 7 | 100 % | 100 % | 100 % |
| mips | Chốt (K⁗) | sar | 7 | 100 % | 100 % | 100 % |
| mipsel | Đợt 2 | sar | 6 | 100 % | 100 % | 100 % |
| arm | R1 (chưa responder) | sar | 7 | 100 % | 100 % | 100 % |
| x86 | Đợt 1 (1 máy) | sar | 7 | 86 % | 86 % | 100 % |
| arm | Chốt (Lặp 2) | sar | 7 | 100 % | 100 % | 100 % |
| arm | Đợt 2 | sar | 7 | 100 % | 100 % | 100 % |
| mipsel | Lần 1 | sar | 6 | 100 % | 100 % | 100 % |
| x86 | Đợt 2 | sar | 7 | 100 % | 100 % | 100 % |
| mips | Đợt 2 | sar | 7 | 100 % | 100 % | 100 % |
| mips | R1 (chưa responder) | sar | 7 | 100 % | 100 % | 100 % |
| x86 | Lần 1 (3 máy) | sar | 6 | 100 % | 100 % | 100 % |
| x86 | Đợt 1 (1 máy) | strace | 7 | 100 % | 100 % | 100 % |
| x86 | Lần 1 (3 máy) | strace | 7 | 100 % | 100 % | 100 % |
| x86 | Đợt 2 | strace | 7 | 100 % | 100 % | 100 % |
