# So lượt với mốc (thước đầu ra E9, cùng hash)

## Mã độc: |Δlogit| sandbox vs dataset

`Mirai %` = mirai gọi Mirai trên hash dataset gọi Mirai (cùng tầm). Nhiễu chạy lại (A3): sar mirai 1,4–3,7, pcap 0,8–1,9, strace ≤ 0,2.

| chip | nhóm | hash | strace mirai | sar mirai / malfam | pcap mirai / malfam | Mirai % strace / sar / pcap |
|---|---|---|---|---|---|---|
| x86 | x86_base44 | 44 | 0.00 | 10.23 / 2.50 | 4.31 / 3.13 | 100 / 86 / 83 % |
| x86 | x86_dns6_44 | 44 | 0.00 | 11.00 / 2.43 | 4.90 / 3.11 | 100 / 81 / 80 % |

## Mã độc: cột đổi nhiều nhất (mirai, sar + pcap)

Σ|đóng góp sb − ds| / hash theo cột gốc; `giá trị` = trung vị mốc / mới / dataset. Âm = mới gần dataset hơn.

**x86: x86_base44 → x86_dns6_44**

| nguồn | cột | mốc | mới | đổi | giá trị mốc / mới / ds |
|---|---|---|---|---|---|
| pcap | TCP | 7.76 | 9.56 | +1.80 | 0.379 / 0.42 / 0.243 |
| pcap | Telnet | 15.35 | 13.91 | -1.44 | 0.41 / 0.56 / 0.31 |
| sar | memory_pgtbl | 2.91 | 4.31 | +1.40 | 752 / 774 / 736 |
| pcap | IAT | 11.49 | 12.87 | +1.38 | 0.287 / 0.248 / 0.123 |
| sar | kernel_file_nr | 6.80 | 5.56 | -1.23 | 224 / 224 / 224 |
| sar | network_net_ip_idel | 4.10 | 5.31 | +1.22 | 1.6 / 1.96 / 1.9 |
| pcap | Rate | 5.30 | 4.31 | -0.99 | 7.2 / 17.4 / 9.54 |
| sar | network_net_udp_idgm | 0.79 | 1.78 | +0.99 | 1.57 / 1.81 / 1.93 |
| pcap | DNS | 4.43 | 3.52 | -0.91 | 0.2 / 0.06 / 0 |
| sar | network_softnet_1_total | 17.29 | 16.43 | -0.85 | 3.53 / 4.09 / 11.5 |

## Lành tính: % gọi Mirai (bundle mirai)

Cùng hash ở mọi nhóm của dòng; ds_benign không cùng hash. `logit` = logit Mirai TB mọi tầm.

| chip | nhóm | hash | Mirai % strace / sar / pcap | tầm cuối | logit strace / sar / pcap |
|---|---|---|---|---|---|
