# So lượt với mốc (thước đầu ra E9, cùng hash)

## Mã độc: |Δlogit| sandbox vs dataset

`Mirai %` = mirai gọi Mirai trên hash dataset gọi Mirai (cùng tầm). Nhiễu chạy lại (A3): sar mirai 1,4–3,7, pcap 0,8–1,9, strace ≤ 0,2.

| chip | nhóm | hash | strace mirai | sar mirai / malfam | pcap mirai / malfam | Mirai % strace / sar / pcap |
|---|---|---|---|---|---|---|
| x86 | x86_set160_1vm | 20 | 0.00 | 13.03 / 2.57 | 5.22 / 2.68 | 100 / 77 / 73 % |
| x86 | x86_3vm_day | 20 | 0.00 | 18.89 / 2.62 | 6.65 / 3.35 | 100 / 56 / 72 % |
| x86 | x86_3vm_nb_day | 20 | 0.00 | 14.48 / 2.35 | 3.16 / 2.32 | 100 / 65 / 92 % |
| x86 | dns6_x86 | 20 | 0.00 | 10.14 / 2.03 | 4.89 / 2.72 | 100 / 83 / 79 % |
| x86 | bc_x86 | 20 | 0.00 | 17.53 / 2.63 | 3.63 / 2.37 | 100 / 56 / 92 % |
| x86 | nbd_x86 | 20 | 0.00 | 17.80 / 2.63 | 5.16 / 2.48 | 100 / 57 / 80 % |
| x86 | dns6_x86 | 20 | 0.00 | 10.14 / 2.03 | 4.89 / 2.72 | 100 / 83 / 79 % |
| x86 | nbd_x86 | 20 | 0.00 | 17.80 / 2.63 | 5.16 / 2.48 | 100 / 57 / 80 % |

## Mã độc: cột đổi nhiều nhất (mirai, sar + pcap)

Σ|đóng góp sb − ds| / hash theo cột gốc; `giá trị` = trung vị mốc / mới / dataset. Âm = mới gần dataset hơn.

**x86: x86_set160_1vm → nbd_x86**

| nguồn | cột | mốc | mới | đổi | giá trị mốc / mới / ds |
|---|---|---|---|---|---|
| sar | memory_dirty | 5.50 | 14.58 | +9.08 | 93.3 / 44.8 / 100 |
| sar | network_net_sock_tcpsck | 10.80 | 17.74 | +6.95 | 3 / 3 / 3 |
| pcap | TCP | 6.62 | 11.16 | +4.54 | 0.327 / 0.462 / 0.26 |
| sar | network_softnet_1_total | 17.95 | 13.56 | -4.39 | 2.56 / 3.99 / 10.5 |
| sar | memory_pgtbl | 4.05 | 7.34 | +3.30 | 786 / 880 / 714 |
| sar | queue_plist_sz | 0.76 | 3.47 | +2.72 | 72.6 / 77.9 / 70 |
| sar | network_net_ip_idel | 3.75 | 6.26 | +2.52 | 1.1 / 0.875 / 1.88 |
| sar | network_net_udp_idgm | 0.85 | 3.04 | +2.19 | 0.8 / 0.896 / 1.93 |
| pcap | Telnet | 14.91 | 12.74 | -2.17 | 0.335 / 0.64 / 0.4 |
| sar | memory_anonpg | 1.46 | 3.43 | +1.97 | 1.9e+03 / 2.47e+03 / 1.69e+03 |

**x86: dns6_x86 → nbd_x86**

| nguồn | cột | mốc | mới | đổi | giá trị mốc / mới / ds |
|---|---|---|---|---|---|
| sar | network_net_sock_tcpsck | 6.93 | 17.74 | +10.81 | 3 / 3 / 3 |
| sar | memory_dirty | 4.28 | 14.58 | +10.30 | 84 / 44.8 / 100 |
| sar | kernel_file_nr | 3.88 | 10.78 | +6.89 | 224 / 256 / 224 |
| sar | queue_ldavg_5 | 5.42 | 10.76 | +5.34 | 0.227 / 0.436 / 0.176 |
| sar | queue_ldavg_15 | 3.59 | 7.94 | +4.35 | 0.0739 / 0.138 / 0.06 |
| sar | memory_pgtbl | 3.68 | 7.34 | +3.67 | 756 / 880 / 714 |
| sar | process_and_context_switch_proc | 2.95 | 6.18 | +3.22 | 8.68 / 20.4 / 6.31 |
| pcap | DNS | 3.09 | 5.74 | +2.66 | 0 / 0.299 / 0 |
| sar | queue_plist_sz | 1.34 | 3.47 | +2.14 | 72.8 / 77.9 / 70 |
| sar | kernel_dentunusd | 1.44 | 3.50 | +2.07 | 2.02e+03 / 2e+03 / 2.02e+03 |

## Lành tính: % gọi Mirai (bundle mirai)

Cùng hash ở mọi nhóm của dòng; ds_benign không cùng hash. `logit` = logit Mirai TB mọi tầm.

| chip | nhóm | hash | Mirai % strace / sar / pcap | tầm cuối | logit strace / sar / pcap |
|---|---|---|---|---|---|
| x86 | x86_benign_3vm_nb | 10 | 10 / 41 / 28 % | 0 / 80 / 70 % | -12.21 / -4.35 / -1.48 |
| x86 | dns6_x86_benign | 10 | 10 / 100 / 80 % | 0 / 100 / 90 % | -12.28 / +8.77 / +2.22 |
| x86 | bc_x86_benign | 10 | 10 / 42 / 7 % | 0 / 100 / 10 % | -12.18 / -3.59 / -5.12 |
| x86 | nbd_x86_benign | 10 | 11 / 36 / 13 % | 0 / 90 / 70 % | -12.13 / -5.00 / -4.81 |
| x86 | ds_benign | 150 | 11 / 0 / 1 % | 0 / 0 / 0 % | -13.13 / -17.88 / -9.41 |
