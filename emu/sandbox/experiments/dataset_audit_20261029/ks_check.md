# Kiểm chéo thước E9 bằng KS-D / Wasserstein (phần E9 nhìn, 15 cột gốc `mirai` mỗi nguồn)

KS / W = TB theo % gain của 15 cột. Nền = dataset so với dataset (2 bộ hash mã độc khác nhau, cùng số hash).
Mã độc: so cùng hash ở dataset, |Δlogit| càng nhỏ càng tốt. Lành tính: so 150 hash Benign dataset, cột E9 = logit
Mirai TB (càng âm càng giống). Chiều: ↓ = mới gần dataset hơn mốc.

| chip | mốc → mới | hash | nguồn | E9 | KS-D | W/σ | KS nền | E9 vs KS |
|---|---|---|---|---|---|---|---|---|
| arm | nb2_arm → dns6_arm | 31 | sar | 2.06 → 2.47 ↑ | 0.021 → 0.025 ↑ | 0.28 → 0.05 | 0.031 | cùng |
| arm | nb2_arm → dns6_arm | 31 | pcap | 3.88 → 3.75 ↓ | 0.415 → 0.433 ↑ | 0.91 → 0.97 | 0.112 | **ngược** |
| mips | nb2_mips → dns6_mips | 34 | sar | 7.49 → 3.37 ↓ | 0.121 → 0.110 ↓ | 0.45 → 0.32 | 0.058 | cùng |
| mips | nb2_mips → dns6_mips | 34 | pcap | 3.37 → 2.14 ↓ | 0.217 → 0.316 ↑ | 0.36 → 0.54 | 0.058 | **ngược** |
| mipsel | nb2_mipsel → dns6_mipsel | 30 | sar | 6.90 → 4.48 ↓ | 0.118 → 0.107 ↓ | 0.28 → 0.27 | 0.076 | cùng |
| mipsel | nb2_mipsel → dns6_mipsel | 30 | pcap | 2.37 → 2.21 ↓ | 0.212 → 0.307 ↑ | 0.39 → 0.53 | 0.090 | **ngược** |
| x86 | x86_set160_1vm → dns6_x86 | 20 | sar | 13.03 → 10.14 ↓ | 0.165 → 0.152 ↓ | 130.76 → 130.79 | 0.063 | cùng |
| x86 | x86_set160_1vm → dns6_x86 | 20 | pcap | 5.22 → 4.89 ↓ | 0.219 → 0.316 ↑ | 2.42 → 3.29 | 0.130 | **ngược** |
| arm | dns6_arm → bc_arm | 31 | sar | 2.47 → 3.85 ↑ | 0.025 → 0.059 ↑ | 0.05 → 0.84 | 0.031 | cùng |
| arm | dns6_arm → bc_arm | 31 | pcap | 3.75 → 3.70 ↓ | 0.433 → 0.316 ↓ | 0.97 → 0.69 | 0.112 | cùng |
| mips | dns6_mips → bc_mips | 35 | sar | 3.31 → 13.59 ↑ | 0.111 → 0.164 ↑ | 0.32 → 0.89 | 0.056 | cùng |
| mips | dns6_mips → bc_mips | 35 | pcap | 2.11 → 5.20 ↑ | 0.314 → 0.177 ↓ | 0.53 → 0.27 | 0.080 | **ngược** |
| mipsel | dns6_mipsel → bc_mipsel | 30 | sar | 4.48 → 12.20 ↑ | 0.107 → 0.166 ↑ | 0.27 → 0.69 | 0.076 | cùng |
| mipsel | dns6_mipsel → bc_mipsel | 30 | pcap | 2.21 → 4.06 ↑ | 0.307 → 0.208 ↓ | 0.53 → 0.42 | 0.090 | **ngược** |
| x86 | dns6_x86 → bc_x86 | 20 | sar | 10.14 → 17.53 ↑ | 0.152 → 0.203 ↑ | 130.79 → 130.56 | 0.063 | cùng |
| x86 | dns6_x86 → bc_x86 | 20 | pcap | 4.89 → 3.63 ↓ | 0.316 → 0.295 ↓ | 3.29 → 1.06 | 0.130 | cùng |
| arm | nb2_arm → arm_set160 | 31 | sar | 2.06 → 1.69 ↓ | 0.021 → 0.018 ↓ | 0.28 → 0.06 | 0.031 | cùng |
| arm | nb2_arm → arm_set160 | 31 | pcap | 3.88 → 2.78 ↓ | 0.415 → 0.362 ↓ | 0.91 → 0.86 | 0.112 | cùng |
| x86 | dns6_x86 → nbd_x86 | 20 | sar | 10.14 → 17.80 ↑ | 0.152 → 0.209 ↑ | 130.79 → 130.65 | 0.063 | cùng |
| x86 | dns6_x86 → nbd_x86 | 20 | pcap | 4.89 → 5.16 ↑ | 0.316 → 0.356 ↑ | 3.29 → 1.35 | 0.130 | cùng |
| x86 | x86_base44 → x86_dns6_44 | 44 | sar | 10.23 → 11.00 ↑ | 0.156 → 0.153 ↓ | 16.91 → 16.86 | 0.036 | **ngược** |
| x86 | x86_base44 → x86_dns6_44 | 44 | pcap | 4.31 → 4.90 ↑ | 0.243 → 0.305 ↑ | 1.61 → 2.21 | 0.097 | cùng |
| x86 | x86_dns6_44 → ntpoff_x86 | 44 | sar | 11.00 → 9.05 ↓ | 0.153 → 0.178 ↑ | 16.86 → 16.81 | 0.036 | **ngược** |
| x86 | x86_dns6_44 → ntpoff_x86 | 44 | pcap | 4.90 → 2.86 ↓ | 0.305 → 0.334 ↑ | 2.21 → 1.89 | 0.097 | **ngược** |
| x86 | x86_dns6_44 → ntplate_x86 | 43 | sar | 11.04 → 10.62 ↓ | 0.154 → 0.178 ↑ | 16.67 → 16.63 | 0.046 | **ngược** |
| x86 | x86_dns6_44 → ntplate_x86 | 43 | pcap | 4.90 → 2.89 ↓ | 0.303 → 0.337 ↑ | 2.19 → 1.78 | 0.076 | **ngược** |
| x86 | ntpoff_x86 → ntplate_x86 | 43 | sar | 9.10 → 10.62 ↑ | 0.179 → 0.178 ↓ | 16.63 → 16.63 | 0.046 | **ngược** |
| x86 | ntpoff_x86 → ntplate_x86 | 43 | pcap | 2.81 → 2.89 ↑ | 0.331 → 0.337 ↑ | 1.88 → 1.78 | 0.076 | cùng |
| arm lành | d29_arm_benign_nb → dns6_arm_benign | 10 | sar | 2.81 → -2.73 ↓ | 0.078 → 0.069 ↓ | 0.45 → 0.19 |  | cùng |
| arm lành | d29_arm_benign_nb → dns6_arm_benign | 10 | pcap | 2.57 → 2.41 ↓ | 0.410 → 0.422 ↑ | 14.09 → 15.36 |  | **ngược** |
| mips lành | d29_mips_benign_nb → dns6_mips_benign | 10 | sar | -5.62 → -4.83 ↑ | 0.189 → 0.174 ↓ | 0.47 → 0.44 |  | **ngược** |
| mips lành | d29_mips_benign_nb → dns6_mips_benign | 10 | pcap | -1.44 → -2.91 ↓ | 0.338 → 0.338 ↓ | 1.69 → 2.05 |  | cùng |
| mipsel lành | d29_mipsel_benign_nb → dns6_mipsel_benign | 10 | sar | -4.74 → 0.73 ↑ | 0.197 → 0.164 ↓ | 0.50 → 0.28 |  | **ngược** |
| mipsel lành | d29_mipsel_benign_nb → dns6_mipsel_benign | 10 | pcap | -2.49 → -0.15 ↑ | 0.315 → 0.348 ↑ | 1.31 → 1.95 |  | cùng |
| x86 lành | d29_x86_benign_1vm → dns6_x86_benign | 10 | sar | -3.04 → 8.77 ↑ | 0.261 → 0.241 ↓ | 3.97 → 4.02 |  | **ngược** |
| x86 lành | d29_x86_benign_1vm → dns6_x86_benign | 10 | pcap | -1.79 → 2.22 ↑ | 0.317 → 0.411 ↑ | 2.72 → 5.00 |  | cùng |
| x86 lành | dns6_x86_benign → ntpoff_x86_benign | 10 | sar | 8.77 → 6.68 ↓ | 0.241 → 0.253 ↑ | 4.02 → 4.03 |  | **ngược** |
| x86 lành | dns6_x86_benign → ntpoff_x86_benign | 10 | pcap | 2.22 → 2.01 ↓ | 0.411 → 0.397 ↓ | 5.00 → 4.90 |  | cùng |
| x86 lành | ntpoff_x86_benign → ntplate_x86_benign | 10 | sar | 6.68 → 0.28 ↓ | 0.253 → 0.254 ↑ | 4.03 → 3.86 |  | **ngược** |
| x86 lành | ntpoff_x86_benign → ntplate_x86_benign | 10 | pcap | 2.01 → 1.93 ↓ | 0.397 → 0.348 ↓ | 4.90 → 4.54 |  | cùng |

## Cột đổi KS-D nhiều nhất (mốc → mới)

- arm nb2_arm → dns6_arm sar: `queue_ldavg_15` 0.10 → 0.24, `queue_ldavg_5` 0.09 → 0.21, `memory_cached` 0.04 → 0.03, `filesystems_0_ufsused` 0.04 → 0.03, `filesystems_0_fsused` 0.04 → 0.03
- arm nb2_arm → dns6_arm pcap: `Telnet` 0.39 → 0.41, `IAT` 0.34 → 0.36, `syn_flag_number` 0.36 → 0.34, `Rate` 0.34 → 0.36, `TCP` 0.53 → 0.55
- mips nb2_mips → dns6_mips sar: `queue_ldavg_15` 0.36 → 0.16, `queue_ldavg_5` 0.34 → 0.16, `network_softnet_1_total` 0.56 → 0.44, `network_net_sock_tcpsck` 0.10 → 0.22, `memory_dirty` 0.11 → 0.03
- mips nb2_mips → dns6_mips pcap: `TCP` 0.27 → 0.48, `IAT` 0.40 → 0.19, `syn_flag_number` 0.30 → 0.50, `Rate` 0.40 → 0.20, `Header_Length` 0.31 → 0.48
- mipsel nb2_mipsel → dns6_mipsel sar: `queue_ldavg_15` 0.29 → 0.20, `queue_ldavg_5` 0.29 → 0.21, `network_softnet_1_total` 0.59 → 0.53, `memory_cached` 0.09 → 0.04, `network_net_ip_idel` 0.32 → 0.28
- mipsel nb2_mipsel → dns6_mipsel pcap: `TCP` 0.22 → 0.39, `syn_flag_number` 0.23 → 0.37, `Telnet` 0.13 → 0.27, `Header_Length` 0.29 → 0.42, `IAT` 0.38 → 0.32
- x86 x86_set160_1vm → dns6_x86 sar: `queue_ldavg_5` 0.28 → 0.16, `queue_ldavg_15` 0.28 → 0.17, `network_softnet_1_total` 0.63 → 0.55, `network_net_sock_tcpsck` 0.08 → 0.13, `network_net_ip_idel` 0.20 → 0.17
- x86 x86_set160_1vm → dns6_x86 pcap: `DNS` 0.50 → 0.04, `TCP` 0.18 → 0.42, `Header_Length` 0.22 → 0.44, `syn_flag_number` 0.07 → 0.26, `Telnet` 0.10 → 0.24
- arm dns6_arm → bc_arm sar: `queue_ldavg_5` 0.21 → 0.47, `queue_ldavg_15` 0.24 → 0.50, `filesystems_0_fsused` 0.03 → 0.09, `filesystems_0_ufsused` 0.03 → 0.09, `memory_cached` 0.03 → 0.09
- arm dns6_arm → bc_arm pcap: `AVG` 0.57 → 0.40, `DHCP` 0.57 → 0.41, `Tot_sum` 0.57 → 0.41, `Header_Length` 0.57 → 0.42, `TCP` 0.55 → 0.41
- mips dns6_mips → bc_mips sar: `queue_ldavg_15` 0.16 → 0.71, `queue_ldavg_5` 0.16 → 0.69, `network_net_ip_idel` 0.30 → 0.08, `network_softnet_1_total` 0.45 → 0.67, `memory_dirty` 0.03 → 0.24
- mips dns6_mips → bc_mips pcap: `Std` 0.47 → 0.16, `AVG` 0.44 → 0.18, `Tot_sum` 0.44 → 0.18, `TCP` 0.48 → 0.24, `DHCP` 0.39 → 0.17
- mipsel dns6_mipsel → bc_mipsel sar: `queue_ldavg_15` 0.20 → 0.65, `queue_ldavg_5` 0.21 → 0.65, `network_net_ip_idel` 0.28 → 0.06, `memory_cached` 0.04 → 0.22, `filesystems_0_fsused` 0.04 → 0.22
- mipsel dns6_mipsel → bc_mipsel pcap: `DHCP` 0.32 → 0.16, `Rate` 0.33 → 0.21, `AVG` 0.36 → 0.25, `Tot_sum` 0.36 → 0.25, `IAT` 0.32 → 0.21
- x86 dns6_x86 → bc_x86 sar: `queue_ldavg_5` 0.16 → 0.50, `queue_ldavg_15` 0.17 → 0.49, `memory_dirty` 0.06 → 0.23, `filesystems_0_fsused` 0.07 → 0.19, `filesystems_0_ufsused` 0.07 → 0.19
- x86 dns6_x86 → bc_x86 pcap: `ICMP` 0.30 → 0.03, `Std` 0.61 → 0.39, `Tot_sum` 0.60 → 0.48, `Time_To_Live` 0.28 → 0.40, `AVG` 0.60 → 0.48
- arm nb2_arm → arm_set160 sar: `queue_ldavg_5` 0.09 → 0.17, `queue_ldavg_15` 0.10 → 0.18, `memory_dirty` 0.04 → 0.02, `memory_cached` 0.04 → 0.02, `filesystems_0_ufsused` 0.04 → 0.02
- arm nb2_arm → arm_set160 pcap: `syn_flag_number` 0.36 → 0.24, `DHCP` 0.56 → 0.46, `AVG` 0.56 → 0.46, `Tot_sum` 0.56 → 0.47, `TCP` 0.53 → 0.44
- x86 dns6_x86 → nbd_x86 sar: `queue_ldavg_5` 0.16 → 0.45, `queue_ldavg_15` 0.17 → 0.44, `memory_dirty` 0.06 → 0.22, `filesystems_0_fsused` 0.07 → 0.22, `filesystems_0_ufsused` 0.07 → 0.22
- x86 dns6_x86 → nbd_x86 pcap: `ICMP` 0.30 → 0.02, `IAT` 0.15 → 0.28, `Header_Length` 0.44 → 0.54, `DNS` 0.04 → 0.13, `DHCP` 0.60 → 0.69
- x86 x86_base44 → x86_dns6_44 sar: `network_net_ip_idel` 0.22 → 0.15, `queue_ldavg_15` 0.19 → 0.26, `queue_ldavg_5` 0.18 → 0.25, `network_softnet_1_total` 0.58 → 0.60, `disk_0_await` 0.15 → 0.14
- x86 x86_base44 → x86_dns6_44 pcap: `DNS` 0.32 → 0.05, `TCP` 0.22 → 0.36, `Header_Length` 0.28 → 0.40, `Telnet` 0.17 → 0.27, `syn_flag_number` 0.14 → 0.21
- x86 x86_dns6_44 → ntpoff_x86 sar: `network_softnet_1_total` 0.60 → 0.74, `memory_dirty` 0.06 → 0.18, `queue_ldavg_15` 0.26 → 0.33, `network_net_ip_idel` 0.15 → 0.21, `queue_ldavg_5` 0.25 → 0.30
- x86 x86_dns6_44 → ntpoff_x86 pcap: `IAT` 0.18 → 0.28, `Rate` 0.18 → 0.27, `syn_flag_number` 0.21 → 0.27, `TCP` 0.36 → 0.39, `DNS` 0.05 → 0.02
- x86 x86_dns6_44 → ntplate_x86 sar: `queue_ldavg_5` 0.25 → 0.36, `queue_ldavg_15` 0.26 → 0.37, `memory_dirty` 0.06 → 0.16, `memory_cached` 0.09 → 0.12, `filesystems_0_MBfsfree` 0.07 → 0.10
- x86 x86_dns6_44 → ntplate_x86 pcap: `IAT` 0.19 → 0.30, `Rate` 0.19 → 0.29, `syn_flag_number` 0.21 → 0.28, `TCP` 0.36 → 0.41, `Min` 0.14 → 0.17
- x86 ntpoff_x86 → ntplate_x86 sar: `network_softnet_1_total` 0.74 → 0.62, `network_net_ip_idel` 0.21 → 0.14, `queue_ldavg_5` 0.30 → 0.36, `queue_ldavg_15` 0.33 → 0.37, `memory_dirty` 0.18 → 0.16
- x86 ntpoff_x86 → ntplate_x86 pcap: `Min` 0.15 → 0.17, `Header_Length` 0.41 → 0.43, `TCP` 0.39 → 0.41, `ICMP` 0.24 → 0.23, `syn_flag_number` 0.26 → 0.28
- arm lành d29_arm_benign_nb → dns6_arm_benign sar: `queue_ldavg_5` 0.97 → 0.54, `queue_ldavg_15` 0.96 → 0.54, `memory_dirty` 0.06 → 0.10, `memory_cached` 0.12 → 0.15, `filesystems_0_ufsused` 0.10 → 0.13
- arm lành d29_arm_benign_nb → dns6_arm_benign pcap: `Rate` 0.40 → 0.45, `HTTP` 0.70 → 0.74, `Header_Length` 0.96 → 0.99, `TCP` 0.96 → 0.99, `AVG` 0.91 → 0.94
- mips lành d29_mips_benign_nb → dns6_mips_benign sar: `queue_ldavg_15` 0.71 → 0.43, `queue_ldavg_5` 0.68 → 0.45, `network_softnet_1_total` 0.30 → 0.44, `network_net_ip_idel` 0.32 → 0.19, `network_net_sock_tcpsck` 0.09 → 0.07
- mips lành d29_mips_benign_nb → dns6_mips_benign pcap: `DNS` 0.61 → 0.05, `HTTP` 0.67 → 0.84, `Header_Length` 0.77 → 0.89, `TCP` 0.77 → 0.89, `Tot_sum` 0.76 → 0.66
- mipsel lành d29_mipsel_benign_nb → dns6_mipsel_benign sar: `queue_ldavg_5` 0.87 → 0.31, `queue_ldavg_15` 0.85 → 0.32, `network_net_ip_idel` 0.30 → 0.19, `memory_cached` 0.26 → 0.19, `network_softnet_1_total` 0.38 → 0.44
- mipsel lành d29_mipsel_benign_nb → dns6_mipsel_benign pcap: `DNS` 0.68 → 0.05, `HTTP` 0.62 → 0.84, `Rate` 0.11 → 0.33, `IAT` 0.10 → 0.31, `Header_Length` 0.72 → 0.92
- x86 lành d29_x86_benign_1vm → dns6_x86_benign sar: `queue_ldavg_5` 0.58 → 0.10, `queue_ldavg_15` 0.57 → 0.13, `network_softnet_1_total` 0.42 → 0.18, `network_net_ip_idel` 0.26 → 0.50, `network_net_sock_tcpsck` 0.18 → 0.29
- x86 lành d29_x86_benign_1vm → dns6_x86_benign pcap: `DNS` 0.67 → 0.21, `HTTP` 0.53 → 0.93, `TCP` 0.67 → 0.98, `Header_Length` 0.67 → 0.98, `syn_flag_number` 0.45 → 0.72
- x86 lành dns6_x86_benign → ntpoff_x86_benign sar: `network_softnet_1_total` 0.18 → 0.35, `network_net_ip_idel` 0.50 → 0.33, `queue_ldavg_5` 0.10 → 0.26, `queue_ldavg_15` 0.13 → 0.24, `memory_dirty` 0.17 → 0.24
- x86 lành dns6_x86_benign → ntpoff_x86_benign pcap: `IAT` 0.45 → 0.37, `DNS` 0.21 → 0.16, `Rate` 0.44 → 0.39, `DHCP` 0.85 → 0.81, `AVG` 0.84 → 0.81
- x86 lành ntpoff_x86_benign → ntplate_x86_benign sar: `queue_ldavg_5` 0.26 → 0.43, `queue_ldavg_15` 0.24 → 0.40, `network_net_sock_tcpsck` 0.28 → 0.15, `memory_dirty` 0.24 → 0.19, `network_net_ip_idel` 0.33 → 0.28
- x86 lành ntpoff_x86_benign → ntplate_x86_benign pcap: `DHCP` 0.81 → 0.64, `Rate` 0.39 → 0.25, `Std` 0.38 → 0.24, `Tot_sum` 0.80 → 0.68, `AVG` 0.81 → 0.69
