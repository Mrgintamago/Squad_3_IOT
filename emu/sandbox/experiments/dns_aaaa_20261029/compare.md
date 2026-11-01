# So lượt với mốc (thước đầu ra E9, cùng hash)

## Mã độc: |Δlogit| sandbox vs dataset

`Mirai %` = mirai gọi Mirai trên hash dataset gọi Mirai (cùng tầm). Nhiễu chạy lại (A3): sar mirai 1,4–3,7, pcap 0,8–1,9, strace ≤ 0,2.

| chip | nhóm | hash | strace mirai | sar mirai / malfam | pcap mirai / malfam | Mirai % strace / sar / pcap |
|---|---|---|---|---|---|---|
| arm | nb2_arm | 31 | 0.00 | 2.06 / 2.08 | 3.88 / 2.94 | 100 / 100 / 96 % |
| arm | dns6_arm | 31 | 0.00 | 2.47 / 2.09 | 3.75 / 2.95 | 100 / 100 / 97 % |
| mips | nb2_mips | 37 | 0.14 | 7.35 / 2.12 | 3.23 / 2.32 | 100 / 94 / 95 % |
| mips | dns6_mips | 37 | 0.03 | 3.31 / 1.75 | 2.08 / 2.76 | 100 / 98 / 99 % |
| mipsel | nb2_mipsel | 31 | 0.00 | 6.88 / 1.94 | 2.32 / 2.44 | 100 / 93 / 98 % |
| mipsel | dns6_mipsel | 31 | 0.01 | 4.48 / 1.76 | 2.19 / 2.31 | 100 / 99 / 98 % |
| x86 | x86_set160_1vm | 20 | 0.00 | 13.03 / 2.57 | 5.22 / 2.68 | 100 / 77 / 73 % |
| x86 | dns6_x86 | 20 | 0.00 | 10.14 / 2.03 | 4.89 / 2.72 | 100 / 83 / 79 % |

## Mã độc: cột đổi nhiều nhất (mirai, sar + pcap)

Σ|đóng góp sb − ds| / hash theo cột gốc; `giá trị` = trung vị mốc / mới / dataset. Âm = mới gần dataset hơn.

**arm: nb2_arm → dns6_arm**

| nguồn | cột | mốc | mới | đổi | giá trị mốc / mới / ds |
|---|---|---|---|---|---|
| sar | memory_cached | 4.85 | 6.75 | +1.90 | 4.79e+03 / 4.79e+03 / 4.79e+03 |
| sar | disk_0_avgqu_sz | 3.88 | 5.07 | +1.20 | 0 / 0 / 0 |
| sar | memory_dirty | 16.77 | 15.66 | -1.11 | 84.3 / 96 / 104 |
| sar | memory_active | 1.67 | 2.59 | +0.93 | 4.87e+03 / 4.85e+03 / 4.83e+03 |
| sar | disk_0_await | 1.88 | 2.66 | +0.78 | 0.548 / 0.658 / 0 |
| sar | memory_pgtbl | 1.43 | 2.21 | +0.77 | 277 / 276 / 267 |
| sar | queue_ldavg_5 | 1.32 | 1.92 | +0.60 | 0.184 / 0.195 / 0.17 |
| sar | process_and_context_switch_cswch | 4.05 | 4.64 | +0.60 | 514 / 473 / 541 |
| sar | network_net_udp_idgm | 1.40 | 1.99 | +0.59 | 0 / 0 / 0 |
| sar | filesystems_0_fsused | 2.85 | 3.31 | +0.46 | 3.7 / 3.7 / 3.7 |

**mips: nb2_mips → dns6_mips**

| nguồn | cột | mốc | mới | đổi | giá trị mốc / mới / ds |
|---|---|---|---|---|---|
| sar | memory_dirty | 10.19 | 5.78 | -4.42 | 104 / 110 / 120 |
| sar | network_softnet_1_total | 10.86 | 6.58 | -4.27 | 5.1 / 8.77 / 22.7 |
| sar | process_and_context_switch_cswch | 8.01 | 3.77 | -4.23 | 594 / 719 / 798 |
| sar | queue_ldavg_5 | 6.50 | 4.02 | -2.49 | 0.3 / 0.236 / 0.206 |
| pcap | Telnet | 10.49 | 8.04 | -2.44 | 0.65 / 0.88 / 0.66 |
| sar | queue_ldavg_15 | 4.87 | 2.49 | -2.39 | 0.1 / 0.08 / 0.065 |
| sar | paging_fault | 4.58 | 2.58 | -2.00 | 3.03e+03 / 4.31e+03 / 5.13e+03 |
| sar | network_net_sock_tcpsck | 12.95 | 11.16 | -1.79 | 3 / 3.4 / 3 |
| sar | process_and_context_switch_proc | 4.78 | 3.12 | -1.65 | 29.9 / 37.1 / 43.4 |
| sar | cpu_load_0_usr | 4.88 | 3.53 | -1.35 | 48.1 / 45.2 / 45.8 |

**mipsel: nb2_mipsel → dns6_mipsel**

| nguồn | cột | mốc | mới | đổi | giá trị mốc / mới / ds |
|---|---|---|---|---|---|
| sar | process_and_context_switch_cswch | 7.38 | 5.19 | -2.20 | 554 / 646 / 726 |
| sar | queue_ldavg_15 | 4.71 | 2.67 | -2.05 | 0.106 / 0.09 / 0.07 |
| sar | queue_ldavg_5 | 6.00 | 3.98 | -2.02 | 0.322 / 0.264 / 0.211 |
| sar | network_softnet_1_total | 10.69 | 8.85 | -1.84 | 4.93 / 5.75 / 20 |
| sar | kernel_file_nr | 2.63 | 1.37 | -1.25 | 355 / 354 / 353 |
| sar | network_net_sock_udpsck | 0.97 | 1.86 | +0.89 | 3 / 2.79 / 3 |
| sar | memory_dirty | 6.83 | 5.98 | -0.85 | 84 / 88 / 92.6 |
| sar | network_net_udp_idgm | 3.49 | 4.33 | +0.84 | 0.741 / 0.199 / 0.543 |
| pcap | syn_flag_number | 3.51 | 4.32 | +0.81 | 0.62 / 0.8 / 0.4 |
| pcap | IAT | 5.24 | 6.00 | +0.76 | 0.131 / 0.106 / 0.0824 |

**x86: x86_set160_1vm → dns6_x86**

| nguồn | cột | mốc | mới | đổi | giá trị mốc / mới / ds |
|---|---|---|---|---|---|
| sar | kernel_file_nr | 9.74 | 3.88 | -5.86 | 256 / 224 / 224 |
| sar | queue_ldavg_5 | 9.30 | 5.42 | -3.89 | 0.32 / 0.227 / 0.176 |
| sar | network_net_sock_tcpsck | 10.80 | 6.93 | -3.87 | 3 / 3 / 3 |
| pcap | TCP | 6.62 | 10.23 | +3.62 | 0.327 / 0.449 / 0.26 |
| pcap | DNS | 6.30 | 3.09 | -3.22 | 0.3 / 0 / 0 |
| sar | process_and_context_switch_proc | 5.73 | 2.95 | -2.78 | 13.6 / 8.68 / 6.31 |
| pcap | Telnet | 14.91 | 12.16 | -2.75 | 0.335 / 0.51 / 0.4 |
| sar | queue_ldavg_15 | 6.26 | 3.59 | -2.67 | 0.11 / 0.0739 / 0.06 |
| sar | network_softnet_1_total | 17.95 | 15.50 | -2.45 | 2.56 / 4.67 / 10.5 |
| pcap | Rate | 4.99 | 3.44 | -1.55 | 7.65 / 14.5 / 8.52 |

## Lành tính: % gọi Mirai (bundle mirai)

Cùng hash ở mọi nhóm của dòng; ds_benign không cùng hash. `logit` = logit Mirai TB mọi tầm.

| chip | nhóm | hash | Mirai % strace / sar / pcap | tầm cuối | logit strace / sar / pcap |
|---|---|---|---|---|---|
| arm | d29_arm_benign_nb | 10 | 12 / 72 / 81 % | 0 / 20 / 100 % | -9.45 / +2.81 / +2.57 |
| arm | dns6_arm_benign | 10 | 12 / 38 / 70 % | 0 / 90 / 50 % | -9.45 / -2.73 / +2.41 |
| arm | ds_benign | 150 | 18 / 0 / 9 % | 0 / 0 / 1 % | -10.17 / -15.58 / -2.72 |
| mips | d29_mips_benign_nb | 10 | 10 / 35 / 38 % | 0 / 90 / 100 % | -12.28 / -5.62 / -1.44 |
| mips | dns6_mips_benign | 10 | 10 / 35 / 23 % | 0 / 80 / 60 % | -12.28 / -4.83 / -2.91 |
| mips | ds_benign | 150 | 10 / 0 / 0 % | 0 / 0 / 0 % | -13.16 / -17.64 / -10.03 |
| mipsel | d29_mipsel_benign_nb | 10 | 10 / 38 / 25 % | 0 / 80 / 80 % | -12.19 / -4.74 / -2.49 |
| mipsel | dns6_mipsel_benign | 10 | 10 / 60 / 48 % | 0 / 100 / 60 % | -12.28 / +0.73 / -0.15 |
| mipsel | ds_benign | 150 | 10 / 0 / 0 % | 0 / 0 / 0 % | -13.15 / -17.82 / -10.30 |
| x86 | d29_x86_benign_1vm | 10 | 11 / 48 / 33 % | 0 / 80 / 80 % | -12.08 / -3.04 / -1.79 |
| x86 | dns6_x86_benign | 10 | 10 / 100 / 80 % | 0 / 100 / 90 % | -12.28 / +8.77 / +2.22 |
| x86 | ds_benign | 150 | 11 / 0 / 1 % | 0 / 0 / 0 % | -13.13 / -17.88 / -9.41 |
