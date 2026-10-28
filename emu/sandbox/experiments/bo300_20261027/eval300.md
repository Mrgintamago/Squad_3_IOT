# Bộ 300 hash có đại diện cho dataset không?

KS-D giữa bộ chọn và mọi hash mã độc của dataset (cùng chip), theo số đo từng hash. **Ngẫu nhiên** = KS-D của 200 bộ cùng cỡ, cùng tỉ lệ họ bốc ngẫu nhiên từ dataset: trung vị [p95]. Bộ chọn ≤ p95 ngẫu nhiên → không lệch hơn một bộ ngẫu nhiên.

## arm: 75 / 75 hash có trong dataset (dataset 2924 hash mã độc)

| số đo / hash | bộ chọn: trung vị | dataset: trung vị | KS-D bộ chọn | ngẫu nhiên: trung vị [p95] | |
|---|---|---|---|---|---|
| strace | 34 | 34 | 0.108 | 0.082 [0.137] | ✅ |
| pcap | 29 | 31 | 0.113 | 0.087 [0.128] | ✅ |
| sar | 119 | 119 | 0.061 | 0.041 [0.099] | ✅ |
| sendto | 0 | 0 | 0.055 | 0.062 [0.104] | ✅ |

Họ: Mirai 72, DarkNexus 2, Generic 1. Hash 'chết' (pcap ≤ 2 cửa sổ hoặc strace ≤ 20): 32 (dataset: 42 % hash). Trùng hashes10: 5.

## mips: 75 / 75 hash có trong dataset (dataset 1691 hash mã độc)

| số đo / hash | bộ chọn: trung vị | dataset: trung vị | KS-D bộ chọn | ngẫu nhiên: trung vị [p95] | |
|---|---|---|---|---|---|
| strace | 4469 | 4613 | 0.113 | 0.094 [0.155] | ✅ |
| pcap | 333 | 353 | 0.089 | 0.092 [0.161] | ✅ |
| sar | 88 | 87 | 0.105 | 0.074 [0.139] | ✅ |
| sendto | 29735 | 33303 | 0.102 | 0.085 [0.156] | ✅ |

Họ: Mirai 72, DarkNexus 2, Gafgyt 1. Hash 'chết' (pcap ≤ 2 cửa sổ hoặc strace ≤ 20): 6 (dataset: 8 % hash). Trùng hashes10: 9.

## mipsel: 75 / 75 hash có trong dataset (dataset 1603 hash mã độc)

| số đo / hash | bộ chọn: trung vị | dataset: trung vị | KS-D bộ chọn | ngẫu nhiên: trung vị [p95] | |
|---|---|---|---|---|---|
| strace | 4523 | 4320 | 0.080 | 0.091 [0.150] | ✅ |
| pcap | 365 | 344 | 0.059 | 0.088 [0.149] | ✅ |
| sar | 86 | 86 | 0.045 | 0.072 [0.130] | ✅ |
| sendto | 33948 | 31170 | 0.074 | 0.084 [0.152] | ✅ |

Họ: Mirai 72, DarkNexus 2, Gafgyt 1. Hash 'chết' (pcap ≤ 2 cửa sổ hoặc strace ≤ 20): 5 (dataset: 7 % hash). Trùng hashes10: 0.

## x86: 75 / 75 hash có trong dataset (dataset 1731 hash mã độc)

| số đo / hash | bộ chọn: trung vị | dataset: trung vị | KS-D bộ chọn | ngẫu nhiên: trung vị [p95] | |
|---|---|---|---|---|---|
| strace | 3036 | 2779 | 0.079 | 0.087 [0.137] | ✅ |
| pcap | 170 | 169 | 0.051 | 0.088 [0.142] | ✅ |
| sar | 120 | 120 | 0.029 | 0.021 [0.041] | ✅ |
| sendto | 15560 | 0 | 0.105 | 0.080 [0.136] | ✅ |

Họ: Mirai 72, DarkNexus 2, Gafgyt 1. Hash 'chết' (pcap ≤ 2 cửa sổ hoặc strace ≤ 20): 13 (dataset: 18 % hash). Trùng hashes10: 0.

