### Báo động (luật any)

| Nhóm | n | Báo động |
|---|---|---|
| s300_arm | 75 | 75/75 |
| s300_arm_benign | 10 | 10/10 |
| s300_mips | 75 | 75/75 |
| s300_mips_benign | 10 | 10/10 |
| s300_mipsel | 75 | 75/75 |
| s300_mipsel_benign | 10 | 8/10 |
| s300_x86 | 75 | 75/75 |
| s300_x86_benign | 10 | 10/10 |

### |Δlogit| mã độc với dataset cùng hash (TB các tầm, TB hash)

| Chip | n | strace | sar | pcap |
|---|---|---|---|---|
| arm | 75 | 0.00 | 2.04 | 3.38 |
| mips | 75 | 0.10 | 5.31 | 3.56 |
| mipsel | 75 | 0.07 | 6.78 | 4.24 |
| x86 | 75 | 0.03 | 13.12 | 3.34 |

### So cặp cùng hash: đợt cũ → 2/11 (giảm > 0 = 2/11 giống dataset hơn)

| Chip | Cũ → 2/11 | Nguồn | n | Cũ | 2/11 | Giảm | CI95 |
|---|---|---|---|---|---|---|---|
| arm | d29_arm_malware_nb → s300_arm | strace | 10 | 0.00 | 0.00 | +0.00 | [-0.00, +0.00] |
| arm | d29_arm_malware_nb → s300_arm | sar | 10 | 2.75 | 1.93 | +0.82 | [-0.06, +1.70] |
| arm | d29_arm_malware_nb → s300_arm | pcap | 10 | 4.26 | 3.01 | +1.26 | [+0.01, +2.50] |
| mips | d29_mips_malware_nb → s300_mips | strace | 10 | 0.01 | 0.24 | -0.24 | [-0.70, +0.23] |
| mips | d29_mips_malware_nb → s300_mips | sar | 9 | 10.23 | 4.30 | +5.93 | [+3.15, +8.70] |
| mips | d29_mips_malware_nb → s300_mips | pcap | 10 | 3.69 | 3.30 | +0.39 | [-0.99, +1.77] |
| mipsel | d29_mipsel_malware_nb → s300_mipsel | strace | 10 | 0.00 | 0.00 | +0.00 | [-0.00, +0.00] |
| mipsel | d29_mipsel_malware_nb → s300_mipsel | sar | 9 | 8.71 | 4.65 | +4.06 | [+2.32, +5.80] |
| mipsel | d29_mipsel_malware_nb → s300_mipsel | pcap | 10 | 1.98 | 2.57 | -0.59 | [-1.73, +0.54] |
| x86 | d29_x86_malware_1vm → s300_x86 | strace | 10 | 0.00 | 0.00 | +0.00 | [-0.00, +0.01] |
| x86 | d29_x86_malware_1vm → s300_x86 | sar | 10 | 16.15 | 4.93 | +11.22 | [+9.41, +13.03] |
| x86 | d29_x86_malware_1vm → s300_x86 | pcap | 10 | 6.55 | 3.55 | +3.00 | [+1.74, +4.27] |
| arm | dns6_arm → s300_arm | strace | 31 | 0.00 | 0.00 | +0.00 | [-0.00, +0.00] |
| arm | dns6_arm → s300_arm | sar | 31 | 2.47 | 2.19 | +0.28 | [-0.23, +0.79] |
| arm | dns6_arm → s300_arm | pcap | 31 | 3.77 | 3.22 | +0.55 | [-0.42, +1.52] |
| mips | dns6_mips → s300_mips | strace | 37 | 0.02 | 0.13 | -0.11 | [-0.29, +0.07] |
| mips | dns6_mips → s300_mips | sar | 33 | 3.25 | 5.98 | -2.73 | [-3.61, -1.85] |
| mips | dns6_mips → s300_mips | pcap | 37 | 2.08 | 3.85 | -1.78 | [-2.62, -0.93] |
| mipsel | dns6_mipsel → s300_mipsel | strace | 31 | 0.01 | 0.00 | +0.00 | [-0.01, +0.01] |
| mipsel | dns6_mipsel → s300_mipsel | sar | 30 | 4.43 | 4.80 | -0.37 | [-1.42, +0.69] |
| mipsel | dns6_mipsel → s300_mipsel | pcap | 31 | 2.19 | 3.12 | -0.93 | [-1.83, -0.03] |
| x86 | ntpoff_x86 → s300_x86 | strace | 44 | 0.00 | 0.00 | -0.00 | [-0.00, +0.00] |
| x86 | ntpoff_x86 → s300_x86 | sar | 44 | 9.05 | 11.40 | -2.35 | [-4.77, +0.07] |
| x86 | ntpoff_x86 → s300_x86 | pcap | 44 | 3.06 | 3.20 | -0.14 | [-0.50, +0.22] |
| x86 | ntpoff_x86_r3 → s300_x86 | strace | 44 | 0.00 | 0.00 | +0.00 | [-0.00, +0.00] |
| x86 | ntpoff_x86_r3 → s300_x86 | sar | 44 | 17.41 | 11.40 | +6.01 | [+4.34, +7.68] |
| x86 | ntpoff_x86_r3 → s300_x86 | pcap | 44 | 3.48 | 3.20 | +0.28 | [-0.11, +0.66] |

### Lành tính cùng 10 chương trình / chip: báo động đợt cũ → 2/11

| Chip | Cũ → 2/11 | n | Cũ | 2/11 | mới báo / hết báo |
|---|---|---|---|---|---|
| arm | d29_arm_benign_nb → s300_arm_benign | 10 | 10 | 10 | 0 / 0 |
| mips | d29_mips_benign_nb → s300_mips_benign | 10 | 9 | 10 | 1 / 0 |
| mipsel | d29_mipsel_benign_nb → s300_mipsel_benign | 10 | 10 | 8 | 0 / 2 |
| x86 | d29_x86_benign_1vm → s300_x86_benign | 10 | 10 | 10 | 0 / 0 |
| arm | dns6_arm_benign → s300_arm_benign | 10 | 9 | 10 | 1 / 0 |
| mips | dns6_mips_benign → s300_mips_benign | 10 | 6 | 10 | 4 / 0 |
| mipsel | dns6_mipsel_benign → s300_mipsel_benign | 10 | 9 | 8 | 1 / 2 |
| x86 | dns6_x86_benign → s300_x86_benign | 10 | 10 | 10 | 0 / 0 |
| x86 | ntpoff_x86_benign → s300_x86_benign | 10 | 10 | 10 | 0 / 0 |
