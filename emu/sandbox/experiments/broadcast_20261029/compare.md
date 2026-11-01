# So lượt với mốc (thước đầu ra E9, cùng hash)

## Mã độc: |Δlogit| sandbox vs dataset

`Mirai %` = mirai gọi Mirai trên hash dataset gọi Mirai (cùng tầm). Nhiễu chạy lại (A3): sar mirai 1,4–3,7, pcap 0,8–1,9, strace ≤ 0,2.

| chip | nhóm | hash | strace mirai | sar mirai / malfam | pcap mirai / malfam | Mirai % strace / sar / pcap |
|---|---|---|---|---|---|---|
| arm | dns6_arm | 31 | 0.00 | 2.47 / 2.09 | 3.75 / 2.95 | 100 / 100 / 97 % |
| arm | bc_arm | 31 | 0.00 | 3.85 / 2.39 | 3.70 / 2.63 | 100 / 100 / 92 % |
| mips | dns6_mips | 37 | 0.03 | 3.31 / 1.75 | 2.08 / 2.76 | 100 / 98 / 99 % |
| mips | bc_mips | 37 | 0.01 | 13.38 / 2.55 | 5.00 / 2.58 | 100 / 71 / 87 % |
| mipsel | dns6_mipsel | 31 | 0.01 | 4.48 / 1.76 | 2.19 / 2.31 | 100 / 99 / 98 % |
| mipsel | bc_mipsel | 31 | 0.01 | 12.20 / 2.32 | 3.97 / 2.55 | 100 / 71 / 90 % |
| x86 | x86_set160_1vm | 20 | 0.00 | 13.03 / 2.57 | 5.22 / 2.68 | 100 / 77 / 73 % |
| x86 | x86_3vm_nb_day | 20 | 0.00 | 14.48 / 2.35 | 3.16 / 2.32 | 100 / 65 / 92 % |
| x86 | dns6_x86 | 20 | 0.00 | 10.14 / 2.03 | 4.89 / 2.72 | 100 / 83 / 79 % |
| x86 | bc_x86 | 20 | 0.00 | 17.53 / 2.63 | 3.63 / 2.37 | 100 / 56 / 92 % |

## Mã độc: cột đổi nhiều nhất (mirai, sar + pcap)

Σ|đóng góp sb − ds| / hash theo cột gốc; `giá trị` = trung vị mốc / mới / dataset. Âm = mới gần dataset hơn.

**arm: dns6_arm → bc_arm**

| nguồn | cột | mốc | mới | đổi | giá trị mốc / mới / ds |
|---|---|---|---|---|---|
| sar | memory_cached | 6.75 | 12.38 | +5.63 | 4.79e+03 / 4.76e+03 / 4.79e+03 |
| pcap | DHCP | 11.54 | 8.68 | -2.87 | 0.1 / 0.252 / 0.68 |
| sar | memory_pgtbl | 2.21 | 4.43 | +2.22 | 276 / 296 / 267 |
| sar | queue_ldavg_15 | 0.89 | 2.98 | +2.08 | 0.06 / 0.0834 / 0.054 |
| sar | memory_dirty | 15.66 | 13.60 | -2.05 | 96 / 84 / 104 |
| sar | disk_0_await | 2.66 | 4.54 | +1.88 | 0.658 / 1.28 / 0 |
| sar | queue_ldavg_5 | 1.92 | 3.76 | +1.84 | 0.195 / 0.257 / 0.17 |
| pcap | TCP | 12.40 | 10.58 | -1.82 | 0.8 / 0.4 / 0.102 |
| pcap | IAT | 10.34 | 11.95 | +1.61 | 0.214 / 0.437 / 0.289 |
| sar | process_and_context_switch_cswch | 4.64 | 6.09 | +1.45 | 473 / 406 / 541 |

**mips: dns6_mips → bc_mips**

| nguồn | cột | mốc | mới | đổi | giá trị mốc / mới / ds |
|---|---|---|---|---|---|
| sar | network_softnet_1_total | 6.58 | 14.04 | +7.46 | 8.77 / 5.21 / 22.7 |
| sar | network_net_sock_tcpsck | 11.16 | 18.07 | +6.91 | 3.4 / 3 / 3 |
| sar | process_and_context_switch_cswch | 3.77 | 10.61 | +6.83 | 719 / 424 / 798 |
| sar | disk_0_avgqu_sz | 4.78 | 11.59 | +6.81 | 0.0033 / 0.00782 / 0.0092 |
| pcap | Telnet | 8.04 | 13.21 | +5.17 | 0.88 / 0.54 / 0.66 |
| sar | network_net_ip_idel | 2.87 | 7.66 | +4.80 | 0.685 / 1.12 / 0.543 |
| sar | queue_ldavg_15 | 2.49 | 7.10 | +4.61 | 0.08 / 0.178 / 0.065 |
| sar | memory_dirty | 5.78 | 9.99 | +4.21 | 110 / 85 / 120 |
| sar | queue_ldavg_5 | 4.02 | 8.23 | +4.21 | 0.236 / 0.52 / 0.206 |
| pcap | IAT | 5.72 | 9.90 | +4.19 | 0.0691 / 0.148 / 0.0722 |

**mipsel: dns6_mipsel → bc_mipsel**

| nguồn | cột | mốc | mới | đổi | giá trị mốc / mới / ds |
|---|---|---|---|---|---|
| sar | network_net_sock_tcpsck | 10.48 | 18.64 | +8.16 | 3.6 / 3 / 3.6 |
| sar | network_net_ip_idel | 4.42 | 9.40 | +4.98 | 0.934 / 1.51 / 0.6 |
| sar | process_and_context_switch_cswch | 5.19 | 9.60 | +4.42 | 646 / 422 / 726 |
| sar | queue_ldavg_5 | 3.98 | 8.19 | +4.22 | 0.264 / 0.51 / 0.211 |
| sar | queue_ldavg_15 | 2.67 | 6.67 | +4.00 | 0.09 / 0.17 / 0.07 |
| pcap | Telnet | 4.75 | 7.67 | +2.93 | 0.84 / 0.65 / 0.66 |
| sar | kernel_file_nr | 1.37 | 3.95 | +2.57 | 354 / 359 / 353 |
| pcap | DNS | 2.85 | 5.24 | +2.38 | 0.0485 / 0.359 / 0.147 |
| sar | disk_0_avgqu_sz | 7.41 | 9.58 | +2.17 | 0.004 / 0.00685 / 0.00951 |
| pcap | TCP | 4.90 | 6.86 | +1.96 | 0.82 / 0.347 / 0.442 |

**x86: x86_set160_1vm → bc_x86**

| nguồn | cột | mốc | mới | đổi | giá trị mốc / mới / ds |
|---|---|---|---|---|---|
| sar | memory_dirty | 5.50 | 13.18 | +7.68 | 93.3 / 46.8 / 100 |
| sar | network_softnet_1_total | 17.95 | 11.40 | -6.55 | 2.56 / 6.5 / 10.5 |
| sar | network_net_sock_tcpsck | 10.80 | 16.82 | +6.02 | 3 / 3 / 3 |
| pcap | Telnet | 14.91 | 9.38 | -5.54 | 0.335 / 0.64 / 0.4 |
| sar | disk_0_avgqu_sz | 8.49 | 13.50 | +5.00 | 0.00357 / 0.00522 / 0.00912 |
| sar | memory_pgtbl | 4.05 | 7.23 | +3.18 | 786 / 869 / 714 |
| sar | queue_plist_sz | 0.76 | 3.46 | +2.71 | 72.6 / 77.6 / 70 |
| pcap | DHCP | 11.15 | 8.71 | -2.44 | 0.1 / 0.13 / 0.366 |
| sar | io_io_writes_bwrtn | 1.06 | 3.42 | +2.36 | 18.7 / 40.6 / 17.6 |
| sar | network_net_udp_idgm | 0.85 | 2.94 | +2.09 | 0.8 / 0.882 / 1.93 |

## Lành tính: % gọi Mirai (bundle mirai)

Cùng hash ở mọi nhóm của dòng; ds_benign không cùng hash. `logit` = logit Mirai TB mọi tầm.

| chip | nhóm | hash | Mirai % strace / sar / pcap | tầm cuối | logit strace / sar / pcap |
|---|---|---|---|---|---|
| arm | dns6_arm_benign | 10 | 12 / 38 / 70 % | 0 / 90 / 50 % | -9.45 / -2.73 / +2.41 |
| arm | bc_arm_benign | 10 | 12 / 71 / 72 % | 0 / 20 / 100 % | -9.45 / +3.05 / +1.70 |
| arm | ds_benign | 150 | 18 / 0 / 9 % | 0 / 0 / 1 % | -10.17 / -15.58 / -2.72 |
| mips | dns6_mips_benign | 10 | 10 / 35 / 23 % | 0 / 80 / 60 % | -12.28 / -4.83 / -2.91 |
| mips | bc_mips_benign | 10 | 10 / 34 / 7 % | 0 / 90 / 30 % | -12.28 / -6.15 / -5.97 |
| mips | ds_benign | 150 | 10 / 0 / 0 % | 0 / 0 / 0 % | -13.16 / -17.64 / -10.03 |
| mipsel | dns6_mipsel_benign | 10 | 10 / 60 / 48 % | 0 / 100 / 60 % | -12.28 / +0.73 / -0.15 |
| mipsel | bc_mipsel_benign | 10 | 10 / 35 / 10 % | 0 / 80 / 20 % | -12.28 / -5.04 / -5.33 |
| mipsel | ds_benign | 150 | 10 / 0 / 0 % | 0 / 0 / 0 % | -13.15 / -17.82 / -10.30 |
| x86 | x86_benign_3vm_nb | 10 | 10 / 41 / 28 % | 0 / 80 / 70 % | -12.21 / -4.35 / -1.48 |
| x86 | dns6_x86_benign | 10 | 10 / 100 / 80 % | 0 / 100 / 90 % | -12.28 / +8.77 / +2.22 |
| x86 | bc_x86_benign | 10 | 10 / 42 / 7 % | 0 / 100 / 10 % | -12.18 / -3.59 / -5.12 |
| x86 | ds_benign | 150 | 11 / 0 / 1 % | 0 / 0 / 0 % | -13.13 / -17.88 / -9.41 |
