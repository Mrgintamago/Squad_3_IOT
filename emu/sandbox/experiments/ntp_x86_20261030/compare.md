# So lượt với mốc (thước đầu ra E9, cùng hash)

## Mã độc: |Δlogit| sandbox vs dataset

`Mirai %` = mirai gọi Mirai trên hash dataset gọi Mirai (cùng tầm). Nhiễu chạy lại (A3): sar mirai 1,4–3,7, pcap 0,8–1,9, strace ≤ 0,2.

| chip | nhóm | hash | strace mirai | sar mirai / malfam | pcap mirai / malfam | Mirai % strace / sar / pcap |
|---|---|---|---|---|---|---|
| x86 | x86_dns6_44 | 44 | 0.00 | 11.00 / 2.43 | 4.90 / 3.11 | 100 / 81 / 80 % |
| x86 | ntpoff_x86 | 44 | 0.00 | 9.05 / 2.50 | 2.86 / 3.32 | 100 / 89 / 96 % |
| x86 | ntplate_x86 | 44 | 0.00 | 10.62 / 2.90 | 2.94 / 3.28 | 100 / 89 / 95 % |

## Mã độc: cột đổi nhiều nhất (mirai, sar + pcap)

Σ|đóng góp sb − ds| / hash theo cột gốc; `giá trị` = trung vị mốc / mới / dataset. Âm = mới gần dataset hơn.

**x86: x86_dns6_44 → ntplate_x86**

| nguồn | cột | mốc | mới | đổi | giá trị mốc / mới / ds |
|---|---|---|---|---|---|
| sar | memory_dirty | 8.56 | 23.42 | +14.86 | 84 / 76 / 97.9 |
| sar | network_net_udp_idgm | 3.56 | 10.91 | +7.35 | 1.81 / 1 / 1.93 |
| pcap | TCP | 19.11 | 13.75 | -5.36 | 0.42 / 0.56 / 0.243 |
| sar | queue_ldavg_5 | 12.75 | 17.18 | +4.43 | 0.25 / 0.32 / 0.182 |
| sar | queue_ldavg_15 | 8.42 | 12.21 | +3.79 | 0.08 / 0.11 / 0.06 |
| sar | io_io_writes_bwrtn | 2.41 | 5.85 | +3.44 | 19.2 / 53.5 / 17.4 |
| pcap | DNS | 7.03 | 3.74 | -3.29 | 0.06 / 0 / 0 |
| sar | process_and_context_switch_proc | 7.27 | 10.54 | +3.28 | 10 / 15.4 / 7 |
| pcap | DHCP | 20.94 | 17.89 | -3.05 | 0.1 / 0.15 / 0.36 |
| sar | network_net_sock_tcpsck | 18.71 | 21.33 | +2.62 | 3 / 3 / 3 |

## Lành tính: % gọi Mirai (bundle mirai)

Cùng hash ở mọi nhóm của dòng; ds_benign không cùng hash. `logit` = logit Mirai TB mọi tầm.

| chip | nhóm | hash | Mirai % strace / sar / pcap | tầm cuối | logit strace / sar / pcap |
|---|---|---|---|---|---|
| x86 | ntpoff_x86_benign | 10 | 10 / 94 / 75 % | 0 / 100 / 90 % | -12.28 / +6.68 / +2.01 |
| x86 | ntplate_x86_benign | 10 | 10 / 61 / 76 % | 0 / 100 / 80 % | -12.26 / +0.28 / +1.93 |
| x86 | ds_benign | 150 | 11 / 0 / 1 % | 0 / 0 / 0 % | -13.13 / -17.88 / -9.41 |
