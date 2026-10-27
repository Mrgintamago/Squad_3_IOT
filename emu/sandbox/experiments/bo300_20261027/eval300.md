# Bộ 300 hash có đại diện cho dataset không?

KS-D giữa bộ chọn và mọi hash mã độc của dataset (cùng chip), theo số đo từng hash. **Ngẫu nhiên** = KS-D của 200 bộ cùng cỡ, cùng tỉ lệ họ bốc ngẫu nhiên từ dataset: trung vị [p95]. Bộ chọn ≤ p95 ngẫu nhiên → không lệch hơn một bộ ngẫu nhiên.

## arm: 75 / 75 hash có trong dataset (dataset 2924 hash mã độc)

| số đo / hash | bộ chọn: trung vị | dataset: trung vị | KS-D bộ chọn | ngẫu nhiên: trung vị [p95] | |
|---|---|---|---|---|---|
| strace | 71 | 34 | 0.119 | 0.082 [0.137] | ✅ |
| pcap | 30 | 31 | 0.092 | 0.087 [0.128] | ✅ |
| sar | 119 | 119 | 0.061 | 0.041 [0.099] | ✅ |
| sendto | 0 | 0 | 0.062 | 0.062 [0.104] | ✅ |

Họ: Mirai 72, DarkNexus 2, Generic 1. Hash 'chết' (pcap ≤ 2 cửa sổ hoặc strace ≤ 20): 25 (dataset: 42 % hash). Trùng hashes10: 8.

## mips: 75 / 75 hash có trong dataset (dataset 1691 hash mã độc)

| số đo / hash | bộ chọn: trung vị | dataset: trung vị | KS-D bộ chọn | ngẫu nhiên: trung vị [p95] | |
|---|---|---|---|---|---|
| strace | 4665 | 4613 | 0.087 | 0.094 [0.155] | ✅ |
| pcap | 333 | 353 | 0.064 | 0.092 [0.161] | ✅ |
| sar | 88 | 87 | 0.076 | 0.074 [0.139] | ✅ |
| sendto | 31697 | 33303 | 0.116 | 0.085 [0.156] | ✅ |

Họ: Mirai 72, DarkNexus 2, Gafgyt 1. Hash 'chết' (pcap ≤ 2 cửa sổ hoặc strace ≤ 20): 3 (dataset: 8 % hash). Trùng hashes10: 9.

## mipsel: 75 / 75 hash có trong dataset (dataset 1603 hash mã độc)

| số đo / hash | bộ chọn: trung vị | dataset: trung vị | KS-D bộ chọn | ngẫu nhiên: trung vị [p95] | |
|---|---|---|---|---|---|
| strace | 4869 | 4320 | 0.108 | 0.091 [0.150] | ✅ |
| pcap | 365 | 344 | 0.075 | 0.088 [0.149] | ✅ |
| sar | 86 | 86 | 0.046 | 0.072 [0.130] | ✅ |
| sendto | 34967 | 31170 | 0.124 | 0.084 [0.152] | ✅ |

Họ: Mirai 72, DarkNexus 2, Gafgyt 1. Hash 'chết' (pcap ≤ 2 cửa sổ hoặc strace ≤ 20): 2 (dataset: 7 % hash). Trùng hashes10: 0.

## x86: 75 / 75 hash có trong dataset (dataset 1731 hash mã độc)

| số đo / hash | bộ chọn: trung vị | dataset: trung vị | KS-D bộ chọn | ngẫu nhiên: trung vị [p95] | |
|---|---|---|---|---|---|
| strace | 2893 | 2779 | 0.075 | 0.087 [0.137] | ✅ |
| pcap | 151 | 169 | 0.093 | 0.088 [0.142] | ✅ |
| sar | 120 | 120 | 0.029 | 0.021 [0.041] | ✅ |
| sendto | 1976 | 0 | 0.089 | 0.080 [0.136] | ✅ |

Họ: Mirai 72, DarkNexus 2, Gafgyt 1. Hash 'chết' (pcap ≤ 2 cửa sổ hoặc strace ≤ 20): 16 (dataset: 18 % hash). Trùng hashes10: 0.

