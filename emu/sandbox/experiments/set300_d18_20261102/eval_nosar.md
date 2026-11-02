### Báo động (luật any)

| Nhóm | n | Báo động |
|---|---|---|
| s300_arm | 75 | 70/75 |
| s300_arm_benign | 10 | 4/10 |
| s300_mips | 75 | 75/75 |
| s300_mips_benign | 10 | 1/10 |
| s300_mipsel | 75 | 75/75 |
| s300_mipsel_benign | 10 | 2/10 |
| s300_x86 | 75 | 73/75 |
| s300_x86_benign | 10 | 2/10 |

### |Δlogit| mã độc với dataset cùng hash (TB các tầm, TB hash)

| Chip | n | strace | pcap |
|---|---|---|---|
| arm | 75 | 1.01 | 3.38 |
| mips | 75 | 2.42 | 3.56 |
| mipsel | 75 | 2.15 | 4.24 |
| x86 | 75 | 1.58 | 3.34 |

### So cặp cùng hash: đợt cũ → 2/11 (giảm > 0 = 2/11 giống dataset hơn)

| Chip | Cũ → 2/11 | Nguồn | n | Cũ | 2/11 | Giảm | CI95 |
|---|---|---|---|---|---|---|---|
| arm | d29_arm_malware_nb → s300_arm | strace | 5 | 2.00 | 1.65 | +0.35 | [-0.09, +0.78] |
| arm | d29_arm_malware_nb → s300_arm | pcap | 10 | 4.26 | 3.01 | +1.26 | [+0.01, +2.50] |
| mips | d29_mips_malware_nb → s300_mips | strace | 9 | 2.38 | 3.12 | -0.74 | [-5.38, +3.90] |
| mips | d29_mips_malware_nb → s300_mips | pcap | 10 | 3.69 | 3.30 | +0.39 | [-0.99, +1.77] |
| mipsel | d29_mipsel_malware_nb → s300_mipsel | strace | 10 | 2.58 | 1.99 | +0.58 | [-0.29, +1.45] |
| mipsel | d29_mipsel_malware_nb → s300_mipsel | pcap | 10 | 1.98 | 2.57 | -0.59 | [-1.73, +0.54] |
| x86 | d29_x86_malware_1vm → s300_x86 | strace | 9 | 1.10 | 0.79 | +0.31 | [-0.22, +0.84] |
| x86 | d29_x86_malware_1vm → s300_x86 | pcap | 10 | 6.55 | 3.55 | +3.00 | [+1.74, +4.27] |
| arm | dns6_arm → s300_arm | strace | 15 | 1.16 | 1.38 | -0.22 | [-0.71, +0.28] |
| arm | dns6_arm → s300_arm | pcap | 31 | 3.77 | 3.22 | +0.55 | [-0.42, +1.52] |
| mips | dns6_mips → s300_mips | strace | 33 | 0.83 | 2.61 | -1.78 | [-3.42, -0.13] |
| mips | dns6_mips → s300_mips | pcap | 37 | 2.08 | 3.85 | -1.78 | [-2.62, -0.93] |
| mipsel | dns6_mipsel → s300_mipsel | strace | 28 | 1.44 | 1.78 | -0.34 | [-0.88, +0.20] |
| mipsel | dns6_mipsel → s300_mipsel | pcap | 31 | 2.19 | 3.12 | -0.93 | [-1.83, -0.03] |
| x86 | ntpoff_x86 → s300_x86 | strace | 34 | 1.18 | 1.20 | -0.02 | [-0.14, +0.10] |
| x86 | ntpoff_x86 → s300_x86 | pcap | 44 | 3.06 | 3.20 | -0.14 | [-0.50, +0.22] |
| x86 | ntpoff_x86_r3 → s300_x86 | strace | 34 | 1.48 | 1.20 | +0.28 | [+0.05, +0.52] |
| x86 | ntpoff_x86_r3 → s300_x86 | pcap | 44 | 3.48 | 3.20 | +0.28 | [-0.11, +0.66] |

### Lành tính cùng 10 chương trình / chip: báo động đợt cũ → 2/11

| Chip | Cũ → 2/11 | n | Cũ | 2/11 | mới báo / hết báo |
|---|---|---|---|---|---|
| arm | d29_arm_benign_nb → s300_arm_benign | 10 | 4 | 4 | 2 / 2 |
| mips | d29_mips_benign_nb → s300_mips_benign | 10 | 0 | 1 | 1 / 0 |
| mipsel | d29_mipsel_benign_nb → s300_mipsel_benign | 10 | 0 | 2 | 2 / 0 |
| x86 | d29_x86_benign_1vm → s300_x86_benign | 10 | 1 | 2 | 1 / 0 |
| arm | dns6_arm_benign → s300_arm_benign | 10 | 5 | 4 | 2 / 3 |
| mips | dns6_mips_benign → s300_mips_benign | 10 | 0 | 1 | 1 / 0 |
| mipsel | dns6_mipsel_benign → s300_mipsel_benign | 10 | 2 | 2 | 2 / 2 |
| x86 | dns6_x86_benign → s300_x86_benign | 10 | 4 | 2 | 0 / 2 |
| x86 | ntpoff_x86_benign → s300_x86_benign | 10 | 3 | 2 | 1 / 2 |
