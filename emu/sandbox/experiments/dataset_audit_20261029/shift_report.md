# E9 nhìn sandbox khác dataset ở đâu (đơn vị đầu ra mô hình)

## 1. Mã độc cùng hash: lệch đầu ra theo nhóm, nguồn (B1)

|Δlogit| TB (hash × tầm). `Mirai sb / ds`: % lần chấm `mirai` gọi là Mirai (chỉ hash Mirai). `cùng họ`: % lần chấm `malfam` ra cùng họ ở 2 bên. Nhiễu (mục 2) là mức sàn: dưới đó không phân biệt được với chạy lại.

| nhóm | chip | hash | strace mirai / malfam | sar mirai / malfam | pcap mirai / malfam | Mirai sb / ds (strace, sar, pcap) | cùng họ (strace, sar, pcap) |
|---|---|---|---|---|---|---|---|
| arm_A_q62 | arm | 7 | 0.00 / 0.17 | 1.97 / 4.44 | 4.16 / 4.34 | 100, 100, 87 % | 100, 83, 90 % |
| arm_K | arm | 7 | 0.01 / 0.32 | 2.93 / 4.51 | 4.28 / 4.42 | 100, 100, 90 % | 100, 83, 90 % |
| arm_K2 | arm | 7 | 0.00 / 0.16 | 1.41 / 4.39 | 3.54 / 4.25 | 100, 100, 87 % | 100, 83, 90 % |
| arm_K3_final | arm | 7 | 0.00 / 0.20 | 1.67 / 4.01 | 3.98 / 4.21 | 100, 100, 87 % | 100, 83, 90 % |
| arm_K3_rep1 | arm | 7 | 0.00 / 0.18 | 2.35 / 4.24 | 3.42 / 4.46 | 100, 100, 90 % | 100, 83, 90 % |
| arm_K3_rep2 | arm | 7 | 0.00 / 0.26 | 1.49 / 4.44 | 3.88 / 5.42 | 100, 100, 88 % | 100, 83, 87 % |
| arm_Kp | arm | 7 | 0.00 / 0.45 | 2.92 / 4.52 | 4.46 / 4.30 | 100, 100, 90 % | 100, 83, 90 % |
| arm_R1_silent_q82 | arm | 7 | 0.00 / 0.22 | 2.41 / 4.28 | 4.62 / 4.81 | 100, 100, 84 % | 100, 83, 87 % |
| arm_R2_isolated_q82 | arm | 7 | 0.00 / 0.17 | 1.76 / 4.18 | 3.92 / 4.15 | 100, 100, 90 % | 100, 83, 90 % |
| arm_batch1 | arm | 7 | 0.00 / 0.28 | 2.67 / 4.84 | 3.52 / 4.45 | 100, 100, 90 % | 100, 83, 89 % |
| arm_batch2 | arm | 7 | 0.00 / 0.31 | 2.38 / 4.23 | 4.10 / 4.21 | 100, 100, 87 % | 100, 83, 90 % |
| arm_set160 | arm | 31 | 0.00 / 0.30 | 1.69 / 2.02 | 2.78 / 2.99 | 100, 100, 91 % | 99, 97, 95 % |
| d29_arm_malware_nb | arm | 10 | 0.00 / 0.25 | 2.75 / 1.68 | 4.22 / 1.94 | 100, 100, 96 % | 100, 100, 98 % |
| nb1_arm | arm | 31 | 0.01 / 0.31 | 2.17 / 2.27 | 4.15 / 3.06 | 100, 100, 94 % | 99, 97, 96 % |
| nb2_arm | arm | 55 | 0.00 / 0.24 | 1.96 / 2.30 | 4.23 / 2.84 | 100, 100, 94 % | 99, 95, 92 % |
| d29_mips_malware_nb | mips | 10 | 0.01 / 0.49 | 10.24 / 2.51 | 3.69 / 2.58 | 100, 85, 87 % | 100, 90, 90 % |
| mips_A_1vm | mips | 10 | 0.21 / 0.73 | 6.05 / 3.07 | 4.53 / 7.03 | 100, 99, 86 % | 96, 93, 71 % |
| mips_A_q62 | mips | 10 | 0.00 / 0.65 | 10.38 / 5.25 | 5.59 / 6.75 | 100, 88, 81 % | 97, 76, 71 % |
| mips_K | mips | 10 | 0.21 / 0.98 | 12.19 / 4.17 | 5.61 / 7.93 | 100, 78, 79 % | 95, 79, 70 % |
| mips_K2_final | mips | 10 | 0.00 / 0.72 | 8.17 / 4.96 | 4.30 / 7.02 | 100, 96, 84 % | 97, 79, 71 % |
| mips_K2_rep1 | mips | 10 | 0.21 / 0.95 | 9.34 / 3.45 | 4.63 / 7.43 | 100, 93, 84 % | 93, 88, 71 % |
| mips_K2_rep2 | mips | 10 | 0.00 / 0.73 | 7.56 / 4.49 | 4.47 / 6.78 | 100, 95, 88 % | 97, 81, 69 % |
| mips_K3_2vm | mips | 10 | 0.00 / 0.95 | 7.95 / 5.17 | 4.20 / 6.87 | 100, 95, 90 % | 94, 80, 71 % |
| mips_K4 | mips | 10 | 0.21 / 0.99 | 8.79 / 4.98 | 4.48 / 6.93 | 100, 94, 84 % | 93, 78, 71 % |
| mips_K_1vm | mips | 10 | 0.21 / 0.96 | 12.10 / 4.11 | 4.73 / 6.87 | 100, 79, 90 % | 95, 81, 71 % |
| mips_Kp | mips | 10 | 0.21 / 0.81 | 12.34 / 4.35 | 4.77 / 7.27 | 100, 76, 81 % | 95, 79, 71 % |
| mips_Kp_1vm | mips | 10 | 0.00 / 0.98 | 11.71 / 5.63 | 5.82 / 7.42 | 100, 84, 74 % | 93, 74, 70 % |
| mips_R1_3vm_q82 | mips | 10 | 0.21 / 0.74 | 12.58 / 5.62 | 5.62 / 6.77 | 100, 78, 78 % | 95, 76, 71 % |
| mips_R3_1vm_q82 | mips | 10 | 0.00 / 0.62 | 7.24 / 4.54 | 4.33 / 6.77 | 100, 94, 88 % | 97, 84, 71 % |
| mips_batch1 | mips | 10 | 0.21 / 0.95 | 11.49 / 4.79 | 5.66 / 7.16 | 100, 83, 76 % | 94, 78, 71 % |
| mips_batch2 | mips | 10 | 0.00 / 0.92 | 9.45 / 5.22 | 5.25 / 7.03 | 100, 91, 84 % | 93, 79, 71 % |
| mips_set160 | mips | 37 | 0.07 / 0.38 | 9.37 / 2.20 | 5.47 / 2.88 | 100, 91, 85 % | 99, 95, 93 % |
| nb1_mips | mips | 37 | 0.07 / 0.47 | 9.76 / 2.35 | 3.48 / 2.52 | 100, 82, 94 % | 98, 95, 93 % |
| nb2_mips | mips | 55 | 0.15 / 0.37 | 7.35 / 2.03 | 3.35 / 2.39 | 100, 93, 95 % | 100, 97, 93 % |
| d29_mipsel_malware_nb | mipsel | 10 | 0.00 / 0.30 | 8.71 / 2.34 | 1.98 / 1.92 | 100, 93, 100 % | 100, 93, 98 % |
| mipsel_batch1 | mipsel | 7 | 0.00 / 0.30 | 10.49 / 3.75 | 6.32 / 5.09 | 100, 93, 78 % | 100, 80, 85 % |
| mipsel_batch2 | mipsel | 7 | 0.00 / 0.35 | 10.83 / 4.09 | 4.77 / 4.71 | 100, 82, 88 % | 100, 80, 85 % |
| mipsel_round1 | mipsel | 7 | 0.00 / 0.29 | 10.00 / 4.02 | 5.27 / 4.46 | 100, 91, 85 % | 100, 80, 85 % |
| mipsel_set160 | mipsel | 31 | 0.00 / 0.36 | 8.70 / 1.97 | 4.44 / 2.57 | 100, 93, 85 % | 100, 96, 96 % |
| nb1_mipsel | mipsel | 31 | 0.00 / 0.38 | 7.13 / 2.09 | 1.92 / 2.40 | 100, 86, 99 % | 100, 97, 96 % |
| nb2_mipsel | mipsel | 55 | 0.00 / 0.40 | 6.82 / 1.79 | 2.60 / 2.18 | 100, 92, 96 % | 100, 98, 98 % |
| d29_x86_malware_1vm | x86 | 10 | 0.00 / 0.32 | 16.15 / 3.55 | 6.32 / 3.49 | 100, 66, 65 % | 100, 90, 89 % |
| x86_3vm_day | x86 | 20 | 0.00 / 0.30 | 18.89 / 2.62 | 6.65 / 3.35 | 100, 56, 72 % | 100, 95, 95 % |
| x86_3vm_nb_day | x86 | 20 | 0.00 / 0.26 | 14.48 / 2.35 | 3.16 / 2.32 | 100, 65, 92 % | 100, 96, 95 % |
| x86_batch1_1vm | x86 | 9 | 0.00 / 0.71 | 11.26 / 5.19 | 3.89 / 5.18 | 100, 81, 87 % | 98, 68, 77 % |
| x86_batch2_1vm | x86 | 9 | 0.00 / 0.66 | 12.13 / 6.25 | 3.95 / 5.52 | 100, 82, 85 % | 98, 68, 77 % |
| x86_round1_3vm | x86 | 9 | 0.00 / 0.74 | 13.37 / 5.54 | 5.35 / 5.16 | 100, 75, 77 % | 96, 66, 77 % |
| x86_set160_1vm | x86 | 33 | 0.00 / 0.32 | 10.47 / 2.68 | 4.84 / 3.46 | 100, 85, 79 % | 99, 94, 93 % |

## 2. Nhiễu chạy lại (A3): cùng thước giữa các lần chạy y nguyên

| chip | cặp | hash | strace mirai / malfam | sar mirai / malfam | pcap mirai / malfam |
|---|---|---|---|---|---|
| arm | arm_K3_final – arm_K3_rep1 | 7.0 | 0.00 / 0.10 | 2.09 / 1.15 | 1.09 / 1.27 |
| arm | arm_K3_final – arm_K3_rep2 | 7.0 | 0.00 / 0.16 | 1.37 / 1.34 | 1.45 / 1.28 |
| arm | arm_K3_rep1 – arm_K3_rep2 | 7.0 | 0.00 / 0.13 | 2.12 / 1.39 | 0.81 / 0.94 |
| mips | mips_K2_final – mips_K2_rep1 | 10.0 | 0.20 / 0.51 | 3.72 / 1.20 | 1.67 / 1.91 |
| mips | mips_K2_final – mips_K2_rep2 | 10.0 | 0.00 / 0.22 | 2.22 / 1.53 | 1.90 / 1.67 |
| mips | mips_K2_rep1 – mips_K2_rep2 | 10.0 | 0.20 / 0.50 | 2.94 / 1.44 | 1.86 / 2.05 |

## 3. Cột gây lệch đầu ra (mã độc cùng hash, gộp mọi nhóm cấu hình chốt)

Nhóm cấu hình chốt: bộ 160, hàng xóm lượt 2, đợt 29/10. Σ|Δđóng góp| theo cột gốc; `%` = phần của tổng nguồn; `Δ` = TB (sandbox − dataset), mirai: + là đẩy về Mirai; `giá trị sb / ds` = trung vị giá trị đặc trưng.

**mirai · arm**

| nguồn | cột | % | Δ | giá trị sb / ds |
|---|---|---|---|---|
| pcap | Telnet | 19 | +0.601 | 0.7 / 0.00429 |
| pcap | TCP | 12 | +0.296 | 0.46 / 0.1 |
| pcap | DHCP | 11 | -0.344 | 0.1 / 0.7 |
| pcap | IAT | 11 | -0.292 | 0.235 / 0.289 |
| pcap | Rate | 6 | +0.001 | 10.2 / 3.32 |
| pcap | syn_flag_number | 6 | +0.152 | 0.249 / 0.06 |
| sar | memory_dirty | 14 | -0.282 | 84.5 / 100 |
| sar | memory_cached | 5 | -0.048 | 4.78e+03 / 4.79e+03 |
| sar | io_io_writes_bwrtn | 5 | +0.017 | 52.2 / 51.7 |
| sar | process_and_context_switch_cswch | 5 | +0.084 | 485 / 536 |
| sar | disk_0_avgqu_sz | 4 | +0.040 | 0 / 0 |
| sar | kernel_dentunusd | 3 | +0.023 | 952 / 955 |
| strace | set_tid_address | 39 | +0.079 | 0 / 0 |
| strace | setsid | 16 | +0.218 | 0.04 / 0.04 |
| strace | ioctl | 10 | +0.013 | 0.387 / 0.387 |
| strace | mprotect | 8 | +0.018 | 0 / 0 |
| strace | mmap | 6 | +0.008 | 0 / 0.02 |
| strace | writev | 5 | +0.010 | 0 / 0 |

**mirai · mips**

| nguồn | cột | % | Δ | giá trị sb / ds |
|---|---|---|---|---|
| pcap | Telnet | 18 | -1.098 | 0.56 / 0.609 |
| pcap | IAT | 11 | -0.316 | 0.174 / 0.0793 |
| pcap | TCP | 9 | -0.194 | 0.402 / 0.42 |
| pcap | DHCP | 9 | +0.044 | 0.08 / 0.198 |
| pcap | syn_flag_number | 7 | +0.023 | 0.4 / 0.4 |
| pcap | DNS | 5 | -0.018 | 0.264 / 0.109 |
| sar | network_softnet_1_total | 8 | -0.964 | 3.19 / 19.9 |
| sar | network_net_sock_tcpsck | 8 | +0.013 | 3 / 3 |
| sar | network_net_dev_3_rxmcst | 6 | -0.506 | 0 / 3.19 |
| sar | memory_dirty | 5 | +0.217 | 100 / 116 |
| sar | process_and_context_switch_cswch | 5 | +0.248 | 580 / 778 |
| sar | disk_0_avgqu_sz | 4 | +0.207 | 0.004 / 0.00917 |
| strace | set_tid_address | 28 | +0.048 | 0 / 0 |
| strace | writev | 16 | -0.029 | 0 / 0 |
| strace | setsid | 12 | +0.200 | 0.04 / 0.04 |
| strace | chmod | 6 | -0.110 | 0 / 0 |
| strace | ioctl | 6 | +0.002 | 0 / 0 |
| strace | mprotect | 3 | +0.011 | 0 / 0 |

**mirai · mipsel**

| nguồn | cột | % | Δ | giá trị sb / ds |
|---|---|---|---|---|
| pcap | Telnet | 12 | -0.312 | 0.65 / 0.655 |
| pcap | IAT | 10 | -0.254 | 0.153 / 0.0795 |
| pcap | DHCP | 10 | +0.078 | 0.065 / 0.2 |
| pcap | TCP | 10 | -0.077 | 0.54 / 0.435 |
| pcap | syn_flag_number | 7 | +0.037 | 0.515 / 0.373 |
| pcap | Time_To_Live | 6 | -0.032 | 62.4 / 64 |
| sar | network_softnet_1_total | 8 | -0.859 | 3.68 / 21.5 |
| sar | network_net_sock_tcpsck | 7 | +0.005 | 3 / 3.5 |
| sar | network_net_dev_3_rxmcst | 6 | -0.482 | 0 / 3.29 |
| sar | disk_0_avgqu_sz | 5 | +0.242 | 0.004 / 0.00955 |
| sar | process_and_context_switch_cswch | 5 | +0.252 | 555 / 752 |
| sar | memory_dirty | 4 | +0.175 | 87.2 / 100 |
| strace | set_tid_address | 35 | +0.016 | 0 / 0 |
| strace | setsid | 10 | +0.041 | 0.04 / 0.04 |
| strace | mprotect | 7 | +0.005 | 0 / 0 |
| strace | ioctl | 7 | +0.004 | 0 / 0 |
| strace | readlink | 5 | +0.004 | 0.04 / 0.04 |
| strace | fcntl | 5 | +0.004 | 0.784 / 0.76 |

**mirai · x86**

| nguồn | cột | % | Δ | giá trị sb / ds |
|---|---|---|---|---|
| pcap | Telnet | 17 | -1.247 | 0.2 / 0.3 |
| pcap | IAT | 13 | -0.522 | 0.311 / 0.122 |
| pcap | DHCP | 12 | -0.327 | 0.111 / 0.4 |
| pcap | TCP | 9 | -0.254 | 0.309 / 0.25 |
| pcap | Rate | 6 | +0.108 | 4.17 / 8.98 |
| pcap | DNS | 5 | +0.020 | 0.2 / 0 |
| sar | network_softnet_1_total | 10 | -1.185 | 2.9 / 11 |
| sar | power_management_cpu_frequency_0_frequency | 6 | -1.390 | 3.19e+03 / 2.92e+03 |
| sar | network_net_sock_tcpsck | 6 | -0.114 | 3 / 3 |
| sar | power_management_cpu_frequency_1_frequency | 5 | -1.296 | 3.19e+03 / 2.92e+03 |
| sar | queue_ldavg_5 | 4 | -0.370 | 0.29 / 0.181 |
| sar | kernel_file_nr | 4 | -0.444 | 224 / 224 |
| strace | set_tid_address | 45 | +0.050 | 0 / 0 |
| strace | readlink | 9 | +0.015 | 0.02 / 0 |
| strace | setsid | 8 | +0.051 | 0.04 / 0.04 |
| strace | ioctl | 6 | +0.005 | 0 / 0 |
| strace | mprotect | 6 | +0.005 | 0 / 0 |
| strace | listen | 4 | +0.022 | 0.04 / 0.04 |

**malfam · arm**

| nguồn | cột | % | Δ | giá trị sb / ds |
|---|---|---|---|---|
| pcap | Rate | 14 | +0.061 | 10.2 / 3.32 |
| pcap | IAT | 14 | -0.046 | 0.235 / 0.289 |
| pcap | Header_Length | 9 | -0.147 | 16 / 8 |
| pcap | Std | 7 | -0.034 | 46 / 69.7 |
| pcap | Tot_sum | 6 | +0.069 | 824 / 2.55e+03 |
| pcap | Time_To_Live | 6 | +0.008 | 63.1 / 62.1 |
| sar | memory_active | 6 | -0.060 | 4.86e+03 / 4.83e+03 |
| sar | memory_anonpg | 5 | -0.040 | 1.63e+03 / 1.58e+03 |
| sar | process_and_context_switch_cswch | 5 | +0.062 | 465 / 518 |
| sar | memory_dirty | 4 | -0.002 | 84.7 / 100 |
| sar | memory_inactive | 4 | -0.016 | 2.02e+03 / 2.02e+03 |
| sar | interrupts_65_all | 4 | -0.111 | 0 / 1.9 |
| strace | sendto | 10 | +0.021 | 0 / 0 |
| strace | open | 10 | -0.011 | 0.24 / 0.325 |
| strace | close | 9 | +0.005 | 0.65 / 0.653 |
| strace | connect | 6 | -0.011 | 0.196 / 0.147 |
| strace | read | 6 | -0.015 | 0 / 0 |
| strace | mmap | 5 | -0.005 | 0 / 0 |

**malfam · mips**

| nguồn | cột | % | Δ | giá trị sb / ds |
|---|---|---|---|---|
| pcap | IAT | 11 | +0.041 | 0.174 / 0.0793 |
| pcap | Header_Length | 10 | -0.125 | 15.8 / 14 |
| pcap | Rate | 9 | +0.025 | 11 / 46.9 |
| pcap | DNS | 9 | +0.108 | 0.264 / 0.109 |
| pcap | Tot_sum | 8 | +0.160 | 801 / 1.1e+03 |
| pcap | Std | 7 | -0.060 | 52.4 / 94.5 |
| sar | process_and_context_switch_cswch | 7 | +0.094 | 577 / 777 |
| sar | memory_dirty | 3 | -0.030 | 100 / 116 |
| sar | network_net_etcp_retrseg | 3 | -0.081 | 0.449 / 0.35 |
| sar | serial_0_xmtin | 3 | -0.047 | 3.39 / 5.56 |
| sar | memory_cached | 3 | -0.034 | 1.27e+04 / 1.28e+04 |
| sar | network_net_dev_1_rxkB | 3 | +0.034 | 0.17 / 1.34 |
| strace | open | 10 | -0.011 | 0.849 / 0.854 |
| strace | close | 9 | -0.004 | 0.971 / 0.97 |
| strace | sendto | 7 | -0.033 | 0 / 0.07 |
| strace | read | 7 | -0.021 | 1 / 1 |
| strace | sigprocmask | 5 | -0.000 | 0.458 / 0.443 |
| strace | connect | 5 | +0.003 | 0.4 / 0.4 |

**malfam · mipsel**

| nguồn | cột | % | Δ | giá trị sb / ds |
|---|---|---|---|---|
| pcap | Header_Length | 10 | -0.151 | 16.1 / 13.2 |
| pcap | IAT | 10 | +0.049 | 0.153 / 0.0795 |
| pcap | Tot_sum | 9 | +0.168 | 773 / 1.09e+03 |
| pcap | Rate | 8 | -0.019 | 14.1 / 56.8 |
| pcap | DNS | 8 | +0.051 | 0.24 / 0.136 |
| pcap | Time_To_Live | 7 | -0.018 | 62.4 / 64 |
| sar | process_and_context_switch_cswch | 7 | +0.066 | 554 / 757 |
| sar | memory_cached | 3 | -0.011 | 1.27e+04 / 1.27e+04 |
| sar | memory_dirty | 3 | -0.029 | 87.2 / 100 |
| sar | network_net_etcp_retrseg | 3 | -0.048 | 0.456 / 0.446 |
| sar | network_net_dev_1_rxkB | 3 | +0.038 | 0.23 / 1.31 |
| sar | memory_anonpg | 3 | -0.009 | 3.39e+03 / 3.23e+03 |
| strace | open | 9 | -0.001 | 0.846 / 0.8 |
| strace | close | 9 | +0.003 | 1 / 1 |
| strace | read | 8 | -0.001 | 1 / 0.906 |
| strace | sendto | 8 | -0.030 | 2.89 / 3.26 |
| strace | connect | 6 | +0.009 | 0.463 / 0.433 |
| strace | sigprocmask | 5 | +0.001 | 0.5 / 0.49 |

**malfam · x86**

| nguồn | cột | % | Δ | giá trị sb / ds |
|---|---|---|---|---|
| pcap | IAT | 13 | +0.056 | 0.311 / 0.122 |
| pcap | Rate | 11 | +0.161 | 4.17 / 8.98 |
| pcap | Header_Length | 10 | -0.107 | 11.4 / 9.6 |
| pcap | DNS | 8 | +0.214 | 0.2 / 0 |
| pcap | Std | 7 | -0.090 | 84.8 / 109 |
| pcap | Tot_sum | 6 | +0.061 | 1.01e+03 / 1.83e+03 |
| sar | process_and_context_switch_cswch | 5 | -0.055 | 341 / 352 |
| sar | memory_anonpg | 4 | -0.088 | 1.8e+03 / 1.71e+03 |
| sar | serial_0_xmtin | 3 | +0.027 | 2.25 / 10.8 |
| sar | memory_commit | 3 | -0.085 | 7.6e+03 / 7.37e+03 |
| sar | memory_pgtbl | 3 | +0.030 | 759 / 717 |
| sar | network_net_dev_1_rxkB | 3 | +0.036 | 0.0809 / 0.975 |
| strace | open | 8 | -0.000 | 0.806 / 0.809 |
| strace | close | 8 | -0.006 | 1 / 1 |
| strace | sendto | 8 | +0.009 | 1.5 / 2.02 |
| strace | read | 6 | -0.004 | 1.66 / 1.68 |
| strace | sigprocmask | 5 | +0.001 | 0.49 / 0.49 |
| strace | connect | 5 | +0.010 | 0.46 / 0.452 |

## 4. Lành tính (B2): % gọi là Mirai và cột đẩy về Mirai, so Benign dataset

`Mirai %` theo nguồn (strace, sar, pcap) trên mọi tầm; ds_benign = 150 hash Benign train + val / chip.

| nhóm | chip | hash | Mirai % strace | sar | pcap | tầm cuối strace / sar / pcap |
|---|---|---|---|---|---|---|
| b27_model-claude-haiku-5-5 | arm | 46 | 11 | 71 | 98 | 0 / 59 / 100 |
| b27_model-claude-haiku-5-5+inetsim | arm | 27 | 12 | 65 | 66 | 0 / 59 / 52 |
| b27_model-gpt-5.6-luna+inetsim | arm | 20 | 12 | 67 | 42 | 0 / 65 / 55 |
| b27_model-llm-handwritten | arm | 4 | 12 | 59 | 56 | 0 / 25 / 75 |
| b27_model-llm-handwritten+inetsim | arm | 4 | 13 | 78 | 53 | 0 / 75 / 75 |
| b27_model-llm-prompted | arm | 7 | 10 | 64 | 83 | 0 / 29 / 100 |
| b27_model-llm-prompted+inetsim | arm | 7 | 10 | 66 | 47 | 0 / 71 / 57 |
| d29_arm_benign_nb | arm | 10 | 12 | 72 | 81 | 0 / 20 / 100 |
| ds_benign | arm | 150 | 18 | 0 | 9 | 0 / 0 / 1 |
| b27_model-claude-haiku-5-5 | mips | 34 | 10 | 71 | 80 | 0 / 100 / 100 |
| b27_model-claude-haiku-5-5+inetsim | mips | 24 | 10 | 35 | 27 | 0 / 92 / 46 |
| b27_model-gpt-5.6-luna+inetsim | mips | 20 | 10 | 37 | 29 | 0 / 95 / 80 |
| b27_model-llm-handwritten | mips | 4 | 10 | 62 | 55 | 0 / 100 / 100 |
| b27_model-llm-handwritten+inetsim | mips | 4 | 10 | 34 | 33 | 0 / 75 / 100 |
| b27_model-llm-prompted | mips | 7 | 10 | 64 | 67 | 0 / 100 / 100 |
| b27_model-llm-prompted+inetsim | mips | 7 | 10 | 43 | 24 | 0 / 100 / 57 |
| d29_mips_benign_nb | mips | 10 | 10 | 35 | 38 | 0 / 90 / 100 |
| ds_benign | mips | 150 | 10 | 0 | 0 | 0 / 0 / 0 |
| b27_model-claude-haiku-5-5 | mipsel | 34 | 10 | 66 | 78 | 0 / 97 / 100 |
| b27_model-claude-haiku-5-5+inetsim | mipsel | 21 | 10 | 23 | 9 | 0 / 62 / 24 |
| b27_model-gpt-5.6-luna+inetsim | mipsel | 20 | 10 | 24 | 16 | 0 / 70 / 60 |
| b27_model-llm-handwritten | mipsel | 4 | 10 | 56 | 50 | 0 / 100 / 75 |
| b27_model-llm-handwritten+inetsim | mipsel | 4 | 10 | 9 | 27 | 0 / 0 / 100 |
| b27_model-llm-prompted | mipsel | 7 | 10 | 57 | 71 | 0 / 71 / 100 |
| b27_model-llm-prompted+inetsim | mipsel | 7 | 10 | 7 | 17 | 0 / 29 / 43 |
| d29_mipsel_benign_nb | mipsel | 10 | 10 | 38 | 25 | 0 / 80 / 80 |
| ds_benign | mipsel | 150 | 10 | 0 | 0 | 0 / 0 / 0 |
| b27_model-claude-haiku-5-5 | x86 | 34 | 11 | 42 | 73 | 0 / 94 / 97 |
| b27_model-claude-haiku-5-5+inetsim | x86 | 1 | 12 | 0 | 0 | 0 / 0 / 0 |
| b27_model-gpt-5.6-luna+inetsim | x86 | 5 | 10 | 28 | 31 | 0 / 40 / 100 |
| b27_model-llm-handwritten | x86 | 4 | 10 | 34 | 60 | 0 / 75 / 100 |
| b27_model-llm-handwritten+inetsim | x86 | 2 | 11 | 12 | 60 | 0 / 0 / 100 |
| b27_model-llm-prompted | x86 | 7 | 10 | 39 | 86 | 0 / 86 / 100 |
| b27_model-llm-prompted+inetsim | x86 | 2 | 12 | 6 | 20 | 0 / 0 / 50 |
| d29_x86_benign_1vm | x86 | 10 | 11 | 48 | 33 | 0 / 80 / 80 |
| ds_benign | x86 | 150 | 11 | 0 | 1 | 0 / 0 / 0 |
| x86_benign_3vm_nb | x86 | 10 | 10 | 41 | 28 | 0 / 80 / 70 |

**Cột đẩy lành tính Phần I (đợt 29/10) về Mirai so với Benign dataset** — Δ = TB đóng góp (lành sb) − TB (Benign ds), theo cột gốc; mỗi (hash, tầm) 1 điểm, cột vắng = 0.

**arm**

| nguồn | cột | Δ đóng góp (→ Mirai +) | giá trị sb / ds |
|---|---|---|---|
| pcap | TCP | +4.174 | 0.5 / 0 |
| pcap | syn_flag_number | +1.779 | 0.168 / 0 |
| pcap | UDP | +1.224 | 0.278 / 0.94 |
| pcap | Min | +0.974 | 58 / 222 |
| pcap | Rate | +0.601 | 3.3 / 2.49 |
| sar | filesystems_0_fsused | +5.276 | 3.68 / 3.68 |
| sar | filesystems_0_MBfsfree | +2.767 | 0.5 / 0.497 |
| sar | memory_active | +1.556 | 4.86e+03 / 4.7e+03 |
| sar | process_and_context_switch_cswch | +1.298 | 409 / 395 |
| sar | kernel_dentunusd | +0.638 | 934 / 956 |
| strace | ioctl | +1.295 | 0.686 / 0 |
| strace | mmap | +0.916 | 0.787 / 0.938 |
| strace | set_thread_area | +0.608 | 0.4 / 0.9 |
| strace | read | +0.212 | 0.3 / 0.562 |
| strace | statx | +0.194 | 0 / 0 |

**mips**

| nguồn | cột | Δ đóng góp (→ Mirai +) | giá trị sb / ds |
|---|---|---|---|
| pcap | TCP | +2.623 | 0.339 / 0 |
| pcap | syn_flag_number | +0.912 | 0.12 / 0 |
| pcap | Telnet | +0.883 | 0 / 0 |
| pcap | DNS | +0.850 | 0.4 / 0.3 |
| pcap | Time_To_Live | +0.756 | 62.7 / 61.6 |
| sar | disk_0_avgqu_sz | +5.856 | 0.004 / 0.0345 |
| sar | disk_0_await | +3.695 | 0.927 / 4.41 |
| sar | process_and_context_switch_cswch | +1.187 | 384 / 653 |
| sar | serial_0_xmtin | +1.173 | 0 / 29.3 |
| sar | cpu_load_0_usr | +0.625 | 42.2 / 44.6 |
| strace | ioctl | +0.769 | 0.604 / 0.12 |
| strace | set_tid_address | +0.307 | 0.3 / 0.59 |
| strace | connect | +0.115 | 0.462 / 0 |
| strace | mkdir | +0.069 | 0 / 0 |
| strace | sigprocmask | +0.043 | 0 / 1.13 |

**mipsel**

| nguồn | cột | Δ đóng góp (→ Mirai +) | giá trị sb / ds |
|---|---|---|---|
| pcap | TCP | +1.944 | 0.282 / 0 |
| pcap | DNS | +1.125 | 0.5 / 0.328 |
| pcap | Telnet | +0.889 | 0 / 0 |
| pcap | Time_To_Live | +0.819 | 65 / 63 |
| pcap | Header_Length | +0.808 | 11.2 / 7 |
| sar | disk_0_avgqu_sz | +4.731 | 0.00903 / 0.04 |
| sar | disk_0_await | +3.281 | 1.46 / 4.73 |
| sar | process_and_context_switch_cswch | +1.372 | 318 / 633 |
| sar | serial_0_xmtin | +1.148 | 0 / 31 |
| sar | cpu_load_0_usr | +1.085 | 45.2 / 52.5 |
| strace | ioctl | +0.758 | 0.588 / 0.1 |
| strace | set_tid_address | +0.342 | 0.3 / 0.6 |
| strace | connect | +0.107 | 0.474 / 0 |
| strace | mkdir | +0.070 | 0 / 0 |
| strace | sigprocmask | +0.051 | 0 / 1.2 |

**x86**

| nguồn | cột | Δ đóng góp (→ Mirai +) | giá trị sb / ds |
|---|---|---|---|
| pcap | TCP | +2.023 | 0.303 / 0 |
| pcap | DNS | +1.119 | 0.4 / 0.202 |
| pcap | Telnet | +0.876 | 0 / 0 |
| pcap | Header_Length | +0.764 | 14.7 / 7 |
| pcap | Time_To_Live | +0.732 | 61.9 / 59.9 |
| sar | disk_0_avgqu_sz | +4.436 | 0.008 / 0.0315 |
| sar | disk_0_await | +3.671 | 1.18 / 4.64 |
| sar | power_management_cpu_frequency_0_frequency | +2.374 | 3.19e+03 / 3.41e+03 |
| sar | process_and_context_switch_cswch | +1.016 | 345 / 484 |
| sar | cpu_load_0_usr | +0.932 | 38.7 / 41.6 |
| strace | ioctl | +0.890 | 0.548 / 0.05 |
| strace | set_tid_address | +0.392 | 0.4 / 0.6 |
| strace | connect | +0.098 | 0.4 / 0 |
| strace | mkdir | +0.073 | 0 / 0 |
| strace | rename | +0.050 | 0 / 0 |

