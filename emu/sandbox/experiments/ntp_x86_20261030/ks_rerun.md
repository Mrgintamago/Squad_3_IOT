# Kiểm chéo thước E9 bằng KS-D / Wasserstein (phần E9 nhìn, 15 cột gốc `mirai` mỗi nguồn)

KS / W = TB theo % gain của 15 cột. Nền = dataset so với dataset (2 bộ hash mã độc khác nhau, cùng số hash).
Mã độc: so cùng hash ở dataset, |Δlogit| càng nhỏ càng tốt. Lành tính: so 150 hash Benign dataset, cột E9 = logit
Mirai TB (càng âm càng giống). Chiều: ↓ = mới gần dataset hơn mốc.

| chip | mốc → mới | hash | nguồn | E9 | KS-D | W/σ | KS nền | E9 vs KS |
|---|---|---|---|---|---|---|---|---|
| x86 | x86_dns6_44 → dns6_x86_r2 | 44 | sar | 11.00 → 20.35 ↑ | 0.153 → 0.213 ↑ | 16.86 → 16.97 | 0.036 | cùng |
| x86 | x86_dns6_44 → dns6_x86_r2 | 44 | pcap | 4.90 → 10.09 ↑ | 0.305 → 0.196 ↓ | 2.21 → 0.59 | 0.097 | **ngược** |
| x86 | ntpoff_x86 → ntpoff_x86_r2 | 44 | sar | 9.05 → 18.42 ↑ | 0.178 → 0.226 ↑ | 16.81 → 17.17 | 0.036 | cùng |
| x86 | ntpoff_x86 → ntpoff_x86_r2 | 44 | pcap | 2.86 → 4.13 ↑ | 0.334 → 0.245 ↓ | 1.89 → 0.54 | 0.097 | **ngược** |
| x86 | dns6_x86_r2 → ntpoff_x86_r2 | 44 | sar | 20.35 → 18.42 ↓ | 0.213 → 0.226 ↑ | 16.97 → 17.17 | 0.036 | **ngược** |
| x86 | dns6_x86_r2 → ntpoff_x86_r2 | 44 | pcap | 10.09 → 4.13 ↓ | 0.196 → 0.245 ↑ | 0.59 → 0.54 | 0.097 | **ngược** |
| x86 | x86_dns6_44 → ntpoff_x86 | 44 | sar | 11.00 → 9.05 ↓ | 0.153 → 0.178 ↑ | 16.86 → 16.81 | 0.036 | **ngược** |
| x86 | x86_dns6_44 → ntpoff_x86 | 44 | pcap | 4.90 → 2.86 ↓ | 0.305 → 0.334 ↑ | 2.21 → 1.89 | 0.097 | **ngược** |

## Cột đổi KS-D nhiều nhất (mốc → mới)

- x86 x86_dns6_44 → dns6_x86_r2 sar: `queue_ldavg_5` 0.25 → 0.60, `queue_ldavg_15` 0.26 → 0.59, `network_softnet_1_total` 0.60 → 0.81, `memory_dirty` 0.06 → 0.25, `filesystems_0_ufsused` 0.07 → 0.23
- x86 x86_dns6_44 → dns6_x86_r2 pcap: `IAT` 0.18 → 0.47, `Rate` 0.18 → 0.46, `TCP` 0.36 → 0.16, `Std` 0.50 → 0.33, `Telnet` 0.27 → 0.10
- x86 ntpoff_x86 → ntpoff_x86_r2 sar: `queue_ldavg_5` 0.30 → 0.65, `queue_ldavg_15` 0.33 → 0.66, `filesystems_0_fsused` 0.10 → 0.26, `filesystems_0_ufsused` 0.10 → 0.26, `memory_cached` 0.12 → 0.28
- x86 ntpoff_x86 → ntpoff_x86_r2 pcap: `Rate` 0.27 → 0.65, `IAT` 0.28 → 0.65, `Std` 0.52 → 0.30, `DHCP` 0.53 → 0.34, `AVG` 0.53 → 0.34
- x86 dns6_x86_r2 → ntpoff_x86_r2 sar: `queue_ldavg_15` 0.59 → 0.66, `network_softnet_1_total` 0.81 → 0.87, `memory_cached` 0.23 → 0.28, `queue_ldavg_5` 0.60 → 0.65, `filesystems_0_fsused` 0.23 → 0.26
- x86 dns6_x86_r2 → ntpoff_x86_r2 pcap: `Rate` 0.46 → 0.65, `IAT` 0.47 → 0.65, `syn_flag_number` 0.17 → 0.31, `DNS` 0.14 → 0.04, `ICMP` 0.12 → 0.21
- x86 x86_dns6_44 → ntpoff_x86 sar: `network_softnet_1_total` 0.60 → 0.74, `memory_dirty` 0.06 → 0.18, `queue_ldavg_15` 0.26 → 0.33, `network_net_ip_idel` 0.15 → 0.21, `queue_ldavg_5` 0.25 → 0.30
- x86 x86_dns6_44 → ntpoff_x86 pcap: `IAT` 0.18 → 0.28, `Rate` 0.18 → 0.27, `syn_flag_number` 0.21 → 0.27, `TCP` 0.36 → 0.39, `DNS` 0.05 → 0.02
