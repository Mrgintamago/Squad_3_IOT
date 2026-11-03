# Kiểm chéo thước E9 bằng KS-D / Wasserstein (phần E9 nhìn, 15 cột gốc `mirai` mỗi nguồn)

KS / W = TB theo % gain của 15 cột. Nền = dataset so với dataset (2 bộ hash mã độc khác nhau, cùng số hash).
Mã độc: so cùng hash ở dataset, |Δlogit| càng nhỏ càng tốt. Lành tính: so 150 hash Benign dataset, cột E9 = logit
Mirai TB (càng âm càng giống). Chiều: ↓ = mới gần dataset hơn mốc.

| chip | mốc → mới | hash | nguồn | E9 | KS-D | W/σ | KS nền | E9 vs KS |
|---|---|---|---|---|---|---|---|---|
| arm | d29_arm_malware_nb → s300_arm | 10 | sar | 2.75 → 1.93 ↓ | 0.057 → 0.053 ↓ | 0.12 → 0.10 | 0.065 | cùng |
| arm | d29_arm_malware_nb → s300_arm | 10 | pcap | 4.22 → 2.96 ↓ | 0.380 → 0.348 ↓ | 0.75 → 0.76 | 0.194 | cùng |
| mips | d29_mips_malware_nb → s300_mips | 9 | sar | 10.23 → 4.30 ↓ | 0.134 → 0.110 ↓ | 0.31 → 0.24 | 0.097 | cùng |
| mips | d29_mips_malware_nb → s300_mips | 9 | pcap | 3.71 → 2.86 ↓ | 0.292 → 0.472 ↑ | 0.58 → 1.23 | 0.177 | **ngược** |
| mipsel | d29_mipsel_malware_nb → s300_mipsel | 9 | sar | 8.71 → 4.65 ↓ | 0.162 → 0.125 ↓ | 0.34 → 0.23 | 0.109 | cùng |
| mipsel | d29_mipsel_malware_nb → s300_mipsel | 9 | pcap | 2.06 → 2.68 ↑ | 0.252 → 0.373 ↑ | 0.47 → 0.65 | 0.110 | cùng |
| x86 | d29_x86_malware_1vm → s300_x86 | 10 | sar | 16.15 → 4.93 ↓ | 0.193 → 0.163 ↓ | 711.47 → 711.01 | 0.080 | cùng |
| x86 | d29_x86_malware_1vm → s300_x86 | 10 | pcap | 6.32 → 3.29 ↓ | 0.247 → 0.294 ↑ | 1.48 → 3.01 | 0.194 | **ngược** |
| mips | dns6_mips → s300_mips | 33 | sar | 3.25 → 5.98 ↑ | 0.109 → 0.107 ↓ | 0.32 → 0.21 | 0.050 | **ngược** |
| mips | dns6_mips → s300_mips | 33 | pcap | 2.17 → 3.54 ↑ | 0.320 → 0.289 ↓ | 0.54 → 0.46 | 0.061 | **ngược** |
| x86 | ntpoff_x86 → s300_x86 | 44 | sar | 9.05 → 11.40 ↑ | 0.178 → 0.174 ↓ | 16.81 → 16.81 | 0.036 | **ngược** |
| x86 | ntpoff_x86 → s300_x86 | 44 | pcap | 2.86 → 3.05 ↑ | 0.334 → 0.314 ↓ | 1.89 → 1.83 | 0.097 | **ngược** |
| arm lành | d29_arm_benign_nb → s300_arm_benign | 10 | sar | 2.81 → -0.02 ↓ | 0.078 → 0.071 ↓ | 0.45 → 0.30 |  | cùng |
| arm lành | d29_arm_benign_nb → s300_arm_benign | 10 | pcap | 2.57 → 2.81 ↑ | 0.410 → 0.397 ↓ | 14.09 → 14.21 |  | **ngược** |
| mips lành | d29_mips_benign_nb → s300_mips_benign | 10 | sar | -5.62 → -0.11 ↑ | 0.189 → 0.165 ↓ | 0.47 → 0.33 |  | **ngược** |
| mips lành | d29_mips_benign_nb → s300_mips_benign | 10 | pcap | -1.44 → -0.61 ↑ | 0.338 → 0.357 ↑ | 1.69 → 2.23 |  | cùng |
| mipsel lành | d29_mipsel_benign_nb → s300_mipsel_benign | 10 | sar | -4.74 → -0.75 ↑ | 0.197 → 0.162 ↓ | 0.50 → 0.26 |  | **ngược** |
| mipsel lành | d29_mipsel_benign_nb → s300_mipsel_benign | 10 | pcap | -2.49 → 0.23 ↑ | 0.315 → 0.347 ↑ | 1.31 → 1.99 |  | cùng |
| x86 lành | d29_x86_benign_1vm → s300_x86_benign | 10 | sar | -3.04 → 8.91 ↑ | 0.261 → 0.250 ↓ | 3.97 → 4.03 |  | **ngược** |
| x86 lành | d29_x86_benign_1vm → s300_x86_benign | 10 | pcap | -1.79 → 2.21 ↑ | 0.317 → 0.407 ↑ | 2.72 → 4.96 |  | cùng |

## Cột đổi KS-D nhiều nhất (mốc → mới)

- arm d29_arm_malware_nb → s300_arm sar: `queue_ldavg_5` 0.31 → 0.38, `queue_ldavg_15` 0.36 → 0.40, `memory_dirty` 0.10 → 0.08, `filesystems_0_ufsused` 0.10 → 0.08, `filesystems_0_MBfsfree` 0.09 → 0.08
- arm d29_arm_malware_nb → s300_arm pcap: `syn_flag_number` 0.37 → 0.22, `ICMP` 0.02 → 0.11, `TCP` 0.52 → 0.43, `Header_Length` 0.54 → 0.46, `Min` 0.22 → 0.16
- mips d29_mips_malware_nb → s300_mips sar: `queue_ldavg_15` 0.50 → 0.16, `queue_ldavg_5` 0.45 → 0.17, `network_softnet_1_total` 0.70 → 0.47, `memory_dirty` 0.14 → 0.04, `disk_0_await` 0.08 → 0.14
- mips d29_mips_malware_nb → s300_mips pcap: `Telnet` 0.24 → 0.53, `TCP` 0.28 → 0.56, `syn_flag_number` 0.30 → 0.55, `Header_Length` 0.35 → 0.56, `Rate` 0.31 → 0.16
- mipsel d29_mipsel_malware_nb → s300_mipsel sar: `queue_ldavg_15` 0.58 → 0.16, `queue_ldavg_5` 0.60 → 0.18, `network_net_sock_tcpsck` 0.08 → 0.24, `network_softnet_1_total` 0.71 → 0.59, `filesystems_0_ufsused` 0.18 → 0.08
- mipsel d29_mipsel_malware_nb → s300_mipsel pcap: `TCP` 0.22 → 0.45, `syn_flag_number` 0.24 → 0.46, `Header_Length` 0.29 → 0.49, `Telnet` 0.18 → 0.35, `Rate` 0.48 → 0.39
- x86 d29_x86_malware_1vm → s300_x86 sar: `queue_ldavg_5` 0.42 → 0.15, `queue_ldavg_15` 0.37 → 0.13, `filesystems_0_ufsused` 0.18 → 0.05, `filesystems_0_fsused` 0.18 → 0.05, `memory_cached` 0.20 → 0.08
- x86 d29_x86_malware_1vm → s300_x86 pcap: `DNS` 0.49 → 0.01, `TCP` 0.15 → 0.45, `Header_Length` 0.26 → 0.53, `syn_flag_number` 0.08 → 0.31, `IAT` 0.34 → 0.15
- mips dns6_mips → s300_mips sar: `network_softnet_1_total` 0.44 → 0.56, `queue_ldavg_15` 0.15 → 0.27, `queue_ldavg_5` 0.15 → 0.25, `network_net_ip_idel` 0.28 → 0.20, `memory_dirty` 0.03 → 0.11
- mips dns6_mips → s300_mips pcap: `IAT` 0.19 → 0.34, `Rate` 0.20 → 0.34, `Std` 0.47 → 0.40, `syn_flag_number` 0.51 → 0.45, `TCP` 0.49 → 0.43
- x86 ntpoff_x86 → s300_x86 sar: `queue_ldavg_15` 0.33 → 0.30, `disk_0_await` 0.13 → 0.11, `filesystems_0_fsused` 0.10 → 0.12, `filesystems_0_ufsused` 0.10 → 0.12, `memory_cached` 0.12 → 0.14
- x86 ntpoff_x86 → s300_x86 pcap: `Telnet` 0.29 → 0.26, `Std` 0.52 → 0.50, `Time_To_Live` 0.23 → 0.21, `TCP` 0.39 → 0.38, `Header_Length` 0.41 → 0.42
- arm lành d29_arm_benign_nb → s300_arm_benign sar: `queue_ldavg_15` 0.96 → 0.73, `queue_ldavg_5` 0.97 → 0.75, `memory_dirty` 0.06 → 0.08, `filesystems_0_MBfsfree` 0.03 → 0.03, `filesystems_0_fsused` 0.11 → 0.10
- arm lành d29_arm_benign_nb → s300_arm_benign pcap: `HTTP` 0.70 → 0.59, `DHCP` 0.93 → 0.88, `Time_To_Live` 0.35 → 0.40, `Header_Length` 0.96 → 0.92, `AVG` 0.91 → 0.87
- mips lành d29_mips_benign_nb → s300_mips_benign sar: `queue_ldavg_15` 0.71 → 0.24, `queue_ldavg_5` 0.68 → 0.25, `network_softnet_1_total` 0.30 → 0.43, `network_net_ip_idel` 0.32 → 0.20, `network_net_sock_tcpsck` 0.09 → 0.06
- mips lành d29_mips_benign_nb → s300_mips_benign pcap: `DNS` 0.61 → 0.03, `syn_flag_number` 0.56 → 0.75, `HTTP` 0.67 → 0.85, `Header_Length` 0.77 → 0.93, `Rate` 0.20 → 0.35
- mipsel lành d29_mipsel_benign_nb → s300_mipsel_benign sar: `queue_ldavg_5` 0.87 → 0.25, `queue_ldavg_15` 0.85 → 0.25, `network_net_ip_idel` 0.30 → 0.19, `network_softnet_1_total` 0.38 → 0.45, `memory_cached` 0.26 → 0.20
- mipsel lành d29_mipsel_benign_nb → s300_mipsel_benign pcap: `DNS` 0.68 → 0.05, `HTTP` 0.62 → 0.84, `Rate` 0.11 → 0.32, `IAT` 0.10 → 0.31, `Header_Length` 0.72 → 0.92
- x86 lành d29_x86_benign_1vm → s300_x86_benign sar: `queue_ldavg_15` 0.57 → 0.13, `queue_ldavg_5` 0.58 → 0.15, `network_net_ip_idel` 0.26 → 0.38, `network_net_sock_tcpsck` 0.18 → 0.30, `network_softnet_1_total` 0.42 → 0.33
- x86 lành d29_x86_benign_1vm → s300_x86_benign pcap: `DNS` 0.67 → 0.19, `HTTP` 0.53 → 0.92, `TCP` 0.67 → 0.98, `Header_Length` 0.67 → 0.98, `syn_flag_number` 0.45 → 0.74
