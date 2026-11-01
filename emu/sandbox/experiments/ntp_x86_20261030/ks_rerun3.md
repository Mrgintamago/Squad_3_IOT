... x86 ['dns6_x86_r3', 'ntpoff_x86_r3'] xong
... x86 ['dns6_x86_r2', 'dns6_x86_r3'] xong
... x86 ['x86_dns6_44', 'dns6_x86_r3'] xong
# Kiểm chéo thước E9 bằng KS-D / Wasserstein (phần E9 nhìn, 15 cột gốc `mirai` mỗi nguồn)

KS / W = TB theo % gain của 15 cột. Nền = dataset so với dataset (2 bộ hash mã độc khác nhau, cùng số hash).
Mã độc: so cùng hash ở dataset, |Δlogit| càng nhỏ càng tốt. Lành tính: so 150 hash Benign dataset, cột E9 = logit
Mirai TB (càng âm càng giống). Chiều: ↓ = mới gần dataset hơn mốc.

| chip | mốc → mới | hash | nguồn | E9 | KS-D | W/σ | KS nền | E9 vs KS |
|---|---|---|---|---|---|---|---|---|
| x86 | dns6_x86_r3 → ntpoff_x86_r3 | 44 | sar | 20.21 → 17.41 ↓ | 0.209 → 0.217 ↑ | 16.95 → 16.97 | 0.036 | **ngược** |
| x86 | dns6_x86_r3 → ntpoff_x86_r3 | 44 | pcap | 8.41 → 3.33 ↓ | 0.247 → 0.302 ↑ | 0.53 → 0.61 | 0.097 | **ngược** |
| x86 | dns6_x86_r2 → dns6_x86_r3 | 44 | sar | 20.35 → 20.21 ↓ | 0.213 → 0.209 ↓ | 16.97 → 16.95 | 0.036 | cùng |
| x86 | dns6_x86_r2 → dns6_x86_r3 | 44 | pcap | 10.09 → 8.41 ↓ | 0.196 → 0.247 ↑ | 0.59 → 0.53 | 0.097 | **ngược** |
| x86 | x86_dns6_44 → dns6_x86_r3 | 44 | sar | 11.00 → 20.21 ↑ | 0.153 → 0.209 ↑ | 16.86 → 16.95 | 0.036 | cùng |
| x86 | x86_dns6_44 → dns6_x86_r3 | 44 | pcap | 4.90 → 8.41 ↑ | 0.305 → 0.247 ↓ | 2.21 → 0.53 | 0.097 | **ngược** |

## Cột đổi KS-D nhiều nhất (mốc → mới)

- x86 dns6_x86_r3 → ntpoff_x86_r3 sar: `queue_ldavg_15` 0.51 → 0.60, `queue_ldavg_5` 0.50 → 0.58, `network_softnet_1_total` 0.80 → 0.83, `memory_cached` 0.22 → 0.24, `network_net_ip_idel` 0.22 → 0.23
- x86 dns6_x86_r3 → ntpoff_x86_r3 pcap: `Header_Length` 0.27 → 0.39, `TCP` 0.22 → 0.33, `syn_flag_number` 0.21 → 0.31, `DNS` 0.12 → 0.02, `Telnet` 0.15 → 0.21
- x86 dns6_x86_r2 → dns6_x86_r3 sar: `queue_ldavg_5` 0.60 → 0.50, `queue_ldavg_15` 0.59 → 0.51, `network_net_sock_tcpsck` 0.05 → 0.03, `memory_dirty` 0.25 → 0.23, `disk_0_await` 0.08 → 0.10
- x86 dns6_x86_r2 → dns6_x86_r3 pcap: `Std` 0.33 → 0.43, `AVG` 0.37 → 0.46, `Tot_sum` 0.38 → 0.47, `DHCP` 0.37 → 0.47, `ICMP` 0.12 → 0.20
- x86 x86_dns6_44 → dns6_x86_r3 sar: `queue_ldavg_5` 0.25 → 0.50, `queue_ldavg_15` 0.26 → 0.51, `network_softnet_1_total` 0.60 → 0.80, `memory_dirty` 0.06 → 0.23, `filesystems_0_fsused` 0.07 → 0.21
- x86 x86_dns6_44 → dns6_x86_r3 pcap: `Rate` 0.18 → 0.50, `IAT` 0.18 → 0.49, `TCP` 0.36 → 0.22, `Header_Length` 0.40 → 0.27, `Telnet` 0.27 → 0.15
