# Mô hình (mirai) chấm sandbox vs dataset cùng hash

Mỗi ô tính trên mọi (hash, tầm) chấm được ở cả hai bên. `cùng họ` = mô hình ra cùng 1 kết luận; `Mirai` = gọi là Mirai (sandbox / dataset), chỉ hash nhãn Mirai; |Δπ| = chênh điểm tin cậy.

## Theo lần chạy và nguồn

| chip | lab | mod | lần chấm | cùng họ | Mirai sandbox | Mirai dataset | TB |Δπ| |
|---|---|---|---|---|---|---|---|
| arm | R1 (chưa responder) | strace | 46 | 100 % | 100 % | 100 % | 0.000 |
| arm | R1 (chưa responder) | pcap | 26 | 96 % | 96 % | 100 % | 0.007 |
| arm | R1 (chưa responder) | sar | 40 | 100 % | 100 % | 100 % | 0.000 |
| arm | Chốt (Lặp 2) | strace | 46 | 100 % | 100 % | 100 % | 0.000 |
| arm | Chốt (Lặp 2) | pcap | 26 | 96 % | 96 % | 100 % | 0.007 |
| arm | Chốt (Lặp 2) | sar | 40 | 100 % | 100 % | 100 % | 0.000 |
| mips | R1 (chưa responder) | strace | 66 | 100 % | 100 % | 100 % | 0.000 |
| mips | R1 (chưa responder) | pcap | 41 | 78 % | 78 % | 100 % | 0.055 |
| mips | R1 (chưa responder) | sar | 56 | 80 % | 80 % | 100 % | 0.004 |
| mips | Chốt (K⁗) | strace | 66 | 100 % | 100 % | 100 % | 0.000 |
| mips | Chốt (K⁗) | pcap | 41 | 85 % | 85 % | 100 % | 0.030 |
| mips | Chốt (K⁗) | sar | 56 | 96 % | 96 % | 100 % | 0.002 |
| mipsel | Lần 1 | strace | 45 | 100 % | 100 % | 100 % | 0.000 |
| mipsel | Lần 1 | pcap | 28 | 82 % | 82 % | 100 % | 0.077 |
| mipsel | Lần 1 | sar | 32 | 97 % | 97 % | 100 % | 0.000 |
| x86 | Lần 1 (3 máy) | strace | 60 | 100 % | 100 % | 100 % | 0.000 |
| x86 | Lần 1 (3 máy) | pcap | 35 | 69 % | 69 % | 100 % | 0.067 |
| x86 | Lần 1 (3 máy) | sar | 40 | 72 % | 72 % | 100 % | 0.006 |
| x86 | Đợt 1 (1 máy) | strace | 60 | 100 % | 100 % | 100 % | 0.000 |
| x86 | Đợt 1 (1 máy) | pcap | 35 | 83 % | 83 % | 100 % | 0.047 |
| x86 | Đợt 1 (1 máy) | sar | 48 | 83 % | 83 % | 100 % | 0.002 |
| arm | Đợt 2 | strace | 46 | 100 % | 100 % | 100 % | 0.000 |
| arm | Đợt 2 | pcap | 26 | 92 % | 92 % | 100 % | 0.016 |
| arm | Đợt 2 | sar | 40 | 100 % | 100 % | 100 % | 0.000 |
| mips | Đợt 2 | strace | 66 | 100 % | 100 % | 100 % | 0.000 |
| mips | Đợt 2 | pcap | 41 | 83 % | 83 % | 100 % | 0.056 |
| mips | Đợt 2 | sar | 56 | 93 % | 93 % | 100 % | 0.001 |
| mipsel | Đợt 2 | strace | 45 | 100 % | 100 % | 100 % | 0.000 |
| mipsel | Đợt 2 | pcap | 28 | 86 % | 86 % | 100 % | 0.049 |
| mipsel | Đợt 2 | sar | 32 | 81 % | 81 % | 100 % | 0.001 |
| x86 | Đợt 2 | strace | 60 | 100 % | 100 % | 100 % | 0.000 |
| x86 | Đợt 2 | pcap | 34 | 82 % | 82 % | 100 % | 0.038 |
| x86 | Đợt 2 | sar | 48 | 90 % | 90 % | 100 % | 0.001 |

## Theo phần của tập chia (train = dataset trong mẫu)

| chip | lab | part | lần chấm | cùng họ | Mirai sandbox | Mirai dataset | TB |Δπ| |
|---|---|---|---|---|---|---|---|
| arm | R1 (chưa responder) | train | 65 | 98 % | 98 % | 100 % | 0.003 |
| arm | R1 (chưa responder) | val | 47 | 100 % | 100 % | 100 % | 0.000 |
| arm | Chốt (Lặp 2) | train | 65 | 98 % | 98 % | 100 % | 0.003 |
| arm | Chốt (Lặp 2) | val | 47 | 100 % | 100 % | 100 % | 0.000 |
| mips | R1 (chưa responder) | train | 115 | 85 % | 85 % | 100 % | 0.016 |
| mips | R1 (chưa responder) | val | 48 | 94 % | 94 % | 100 % | 0.013 |
| mips | Chốt (K⁗) | train | 115 | 93 % | 93 % | 100 % | 0.012 |
| mips | Chốt (K⁗) | val | 48 | 100 % | 100 % | 100 % | 0.000 |
| mipsel | Lần 1 | val | 23 | 91 % | 91 % | 100 % | 0.027 |
| mipsel | Lần 1 | train | 82 | 95 % | 95 % | 100 % | 0.019 |
| x86 | Lần 1 (3 máy) | train | 111 | 82 % | 82 % | 100 % | 0.021 |
| x86 | Lần 1 (3 máy) | val | 24 | 92 % | 92 % | 100 % | 0.011 |
| x86 | Đợt 1 (1 máy) | train | 119 | 91 % | 91 % | 100 % | 0.012 |
| x86 | Đợt 1 (1 máy) | val | 24 | 88 % | 88 % | 100 % | 0.013 |
| arm | Đợt 2 | train | 66 | 97 % | 97 % | 100 % | 0.006 |
| arm | Đợt 2 | val | 46 | 100 % | 100 % | 100 % | 0.000 |
| mips | Đợt 2 | train | 115 | 92 % | 92 % | 100 % | 0.017 |
| mips | Đợt 2 | val | 48 | 96 % | 96 % | 100 % | 0.008 |
| mipsel | Đợt 2 | val | 23 | 96 % | 96 % | 100 % | 0.017 |
| mipsel | Đợt 2 | train | 82 | 89 % | 89 % | 100 % | 0.013 |
| x86 | Đợt 2 | train | 118 | 92 % | 92 % | 100 % | 0.011 |
| x86 | Đợt 2 | val | 24 | 96 % | 96 % | 100 % | 0.001 |

## Tầm cuối của từng nguồn (kết luận của mô hình cho cả lần chạy)

| chip | lần chạy | nguồn | hash | cùng họ | Mirai sandbox | Mirai dataset |
|---|---|---|---|---|---|---|
| arm | R1 (chưa responder) | pcap | 5 | 100 % | 100 % | 100 % |
| arm | Chốt (Lặp 2) | pcap | 5 | 100 % | 100 % | 100 % |
| x86 | Đợt 2 | pcap | 6 | 83 % | 83 % | 100 % |
| arm | Đợt 2 | pcap | 5 | 100 % | 100 % | 100 % |
| mips | Chốt (K⁗) | pcap | 7 | 86 % | 86 % | 100 % |
| x86 | Lần 1 (3 máy) | pcap | 6 | 83 % | 83 % | 100 % |
| mipsel | Đợt 2 | pcap | 5 | 100 % | 100 % | 100 % |
| mipsel | Đợt 2 | strace | 5 | 100 % | 100 % | 100 % |
| mips | R1 (chưa responder) | pcap | 7 | 86 % | 86 % | 100 % |
| mips | Đợt 2 | pcap | 7 | 100 % | 100 % | 100 % |
| mipsel | Lần 1 | pcap | 5 | 100 % | 100 % | 100 % |
| mipsel | Lần 1 | strace | 5 | 100 % | 100 % | 100 % |
| x86 | Đợt 1 (1 máy) | pcap | 6 | 100 % | 100 % | 100 % |
| arm | R1 (chưa responder) | strace | 5 | 100 % | 100 % | 100 % |
| mips | Chốt (K⁗) | strace | 7 | 100 % | 100 % | 100 % |
| mips | Đợt 2 | strace | 7 | 100 % | 100 % | 100 % |
| mips | R1 (chưa responder) | strace | 7 | 100 % | 100 % | 100 % |
| arm | Chốt (Lặp 2) | strace | 5 | 100 % | 100 % | 100 % |
| arm | Đợt 2 | strace | 5 | 100 % | 100 % | 100 % |
| mips | Đợt 2 | sar | 7 | 100 % | 100 % | 100 % |
| arm | Chốt (Lặp 2) | sar | 5 | 100 % | 100 % | 100 % |
| mips | Chốt (K⁗) | sar | 7 | 100 % | 100 % | 100 % |
| x86 | Đợt 1 (1 máy) | sar | 6 | 100 % | 100 % | 100 % |
| x86 | Đợt 2 | sar | 6 | 100 % | 100 % | 100 % |
| mips | R1 (chưa responder) | sar | 7 | 100 % | 100 % | 100 % |
| arm | R1 (chưa responder) | sar | 5 | 100 % | 100 % | 100 % |
| mipsel | Đợt 2 | sar | 4 | 100 % | 100 % | 100 % |
| mipsel | Lần 1 | sar | 4 | 100 % | 100 % | 100 % |
| x86 | Lần 1 (3 máy) | sar | 5 | 100 % | 100 % | 100 % |
| arm | Đợt 2 | sar | 5 | 100 % | 100 % | 100 % |
| x86 | Đợt 2 | strace | 6 | 100 % | 100 % | 100 % |
| x86 | Lần 1 (3 máy) | strace | 6 | 100 % | 100 % | 100 % |
| x86 | Đợt 1 (1 máy) | strace | 6 | 100 % | 100 % | 100 % |
