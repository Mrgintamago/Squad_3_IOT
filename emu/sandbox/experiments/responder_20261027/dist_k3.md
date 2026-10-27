# Phân phối từng đặc trưng: sandbox vs dataset cùng hash (KS-D, W/σ) và nhiễu nền dataset

Mỗi ô: `KS-D / W/σ`. **Nền** = trung vị dataset-vs-dataset (hash khác, cùng tỉ lệ họ). Lệch ≤ nền ≈ khớp.

## silent+q62+hw8x2 qemu6.2.0 · 27/10 10:51 · arm · 10 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_readlink | 0.03 / 0.04 | 0.19 / 1.84 | 0.2 ✅ |
| strace | Call_getppid | 0.02 / 0.02 | 0.11 / 2.31 | 0.2 ✅ |
| strace | Call_sendto | 0.08 / 0.14 | 0.18 / 0.66 | 0.4 ✅ |
| strace | Call_read | 0.07 / 0.17 | 0.37 / 0.61 | 0.2 ✅ |
| strace | Call_gettimeofday | 0.03 / 0.03 | 0.06 / 0.27 | 0.5 ✅ |
| strace | Call_getdents | 0.02 / 0.03 | 0.11 / 0.27 | 0.1 ✅ |
| strace | Call_nanosleep | 0.01 / 0.03 | 0.04 / 0.17 | 0.3 ✅ |
| strace | Call_recvfrom | 0.02 / 0.12 | 0.02 / 0.15 | 1.1 ⚠️ |
| strace | Call_rt_sigprocmask | 0.01 / 0.03 | 0.04 / 0.29 | 0.3 ✅ |
| strace | Call_close | 0.03 / 0.08 | 0.24 / 0.75 | 0.1 ✅ |
| strace | Call_lseek | 0.00 / 0.01 | 0.00 / 0.48 | nan |
| strace | Call_open | 0.01 / 0.03 | 0.25 / 0.78 | 0.0 ✅ |
| strace | Call_fcntl64 | 0.02 / 0.10 | 0.02 / 0.16 | 1.2 ⚠️ |
| strace | Call_rt_sigaction | 0.01 / 0.03 | 0.03 / 0.16 | 0.2 ✅ |
| strace | Call_fstat64 | 0.01 / 0.04 | 0.04 / 0.14 | 0.2 ✅ |
| sar | cpu-load[0].usr | 0.10 / 0.12 | 0.15 / 0.25 | 0.7 ✅ |
| sar | cpu-load[0].sys | 0.09 / 0.06 | 0.17 / 0.31 | 0.5 ✅ |
| sar | cpu-load[0].idle | 0.09 / 0.03 | 0.18 / 0.29 | 0.5 ✅ |
| sar | queue.ldavg-1 | 0.12 / 0.12 | 0.18 / 0.33 | 0.7 ✅ |
| sar | queue.runq-sz | 0.02 / 0.03 | 0.12 / 0.19 | 0.1 ✅ |
| sar | process-and-context-switch.proc | 0.16 / 0.13 | 0.18 / 0.37 | 0.9 ✅ |
| sar | process-and-context-switch.cswch | 0.18 / 0.10 | 0.20 / 0.37 | 0.9 ✅ |
| sar | memory.memused-percent | 0.10 / 0.08 | 0.19 / 0.22 | 0.5 ✅ |
| sar | paging.fault | 0.00 / nan | 0.00 / nan | nan |
| sar | network.net-dev[0].rxpck | 0.02 / 0.01 | 0.01 / 0.02 | 1.6 ⚠️ |
| sar | network.net-dev[0].txpck | 0.02 / 0.01 | 0.01 / 0.02 | 1.6 ⚠️ |
| sar | network.net-dev[1].rxpck | 0.85 / 0.78 | 0.08 / 0.46 | 10.4 ❌ |
| sar | network.net-dev[1].txpck | 0.14 / 0.12 | 0.18 / 0.16 | 0.8 ✅ |
| pcap | Header_Length | 0.44 / 0.58 | 0.08 / 0.26 | 5.4 ❌ |
| pcap | Protocol Type | 0.07 / 0.25 | 0.04 / 0.16 | 1.8 ⚠️ |
| pcap | Time_To_Live | 0.29 / 0.47 | 0.06 / 0.22 | 4.8 ❌ |
| pcap | Rate | 0.54 / inf | 0.24 / inf | 2.3 ❌ |
| pcap | syn_flag_number | 0.53 / 0.78 | 0.06 / 0.13 | 8.7 ❌ |
| pcap | rst_flag_number | 0.29 / 0.49 | 0.04 / 0.16 | 8.3 ❌ |
| pcap | ack_flag_number | 0.39 / 0.59 | 0.08 / 0.27 | 5.1 ❌ |
| pcap | TCP | 0.40 / 0.56 | 0.06 / 0.13 | 6.6 ❌ |
| pcap | UDP | 0.24 / 0.39 | 0.07 / 0.15 | 3.4 ❌ |
| pcap | DNS | 0.02 / 0.11 | 0.01 / 0.05 | 4.5 ❌ |
| pcap | Telnet | 0.27 / 0.24 | 0.12 / 0.24 | 2.2 ❌ |
| pcap | HTTP | 0.09 / 0.24 | 0.01 / 0.09 | 7.0 ❌ |
| pcap | ICMP | 0.27 / 0.49 | 0.03 / 0.11 | 8.7 ❌ |
| pcap | Tot sum | 0.42 / 0.41 | 0.08 / 0.16 | 5.4 ❌ |
| pcap | AVG | 0.42 / 0.40 | 0.08 / 0.16 | 5.4 ❌ |
| pcap | Std | 0.42 / 0.51 | 0.08 / 0.21 | 5.1 ❌ |
| pcap | IAT | 0.55 / 0.68 | 0.24 / 0.16 | 2.3 ❌ |
| pcap | Number | 0.00 / 0.07 | 0.00 / 0.03 | 2.4 ❌ |

## silent+q62+hw8x3 qemu6.2.0 · 27/10 11:04 · mips · 10 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.08 / 0.15 | 0.48 / 0.96 | 0.2 ✅ |
| strace | Call_sendto | 0.08 / 0.10 | 0.24 / 0.55 | 0.3 ✅ |
| strace | Call_getdents64 | 0.04 / 0.08 | 0.13 / 0.33 | 0.3 ✅ |
| strace | Call_close | 0.09 / 0.24 | 0.43 / 1.27 | 0.2 ✅ |
| strace | Call_open | 0.09 / 0.23 | 0.42 / 1.19 | 0.2 ✅ |
| strace | Call_fcntl | 0.02 / 0.03 | 0.09 / 0.26 | 0.2 ✅ |
| strace | Call_nanosleep | 0.01 / 0.03 | 0.16 / 0.38 | 0.1 ✅ |
| strace | Call_getppid | 0.09 / 0.25 | 0.19 / 0.50 | 0.5 ✅ |
| strace | Call_getpid | 0.09 / 0.25 | 0.20 / 0.50 | 0.4 ✅ |
| strace | Call_fstat | 0.02 / 0.06 | 0.07 / 0.23 | 0.3 ✅ |
| strace | Call_socket | 0.00 / 0.01 | 0.05 / 0.24 | 0.1 ✅ |
| strace | Call_connect | 0.01 / 0.02 | 0.04 / 0.26 | 0.2 ✅ |
| strace | Call_time | 0.01 / 0.04 | 0.09 / 0.24 | 0.1 ✅ |
| strace | Call_rt_sigprocmask | 0.04 / 0.12 | 0.08 / 0.30 | 0.4 ✅ |
| strace | Call_rt_sigaction | 0.02 / 0.09 | 0.07 / 0.28 | 0.3 ✅ |
| sar | cpu-load[0].usr | 0.07 / 0.08 | 0.16 / 0.21 | 0.5 ✅ |
| sar | cpu-load[0].sys | 0.03 / 0.04 | 0.14 / 0.23 | 0.2 ✅ |
| sar | cpu-load[0].idle | 0.04 / 0.03 | 0.19 / 0.21 | 0.2 ✅ |
| sar | queue.ldavg-1 | 0.32 / 0.44 | 0.23 / 0.29 | 1.4 ⚠️ |
| sar | queue.runq-sz | 0.05 / 0.15 | 0.06 / 0.10 | 0.8 ✅ |
| sar | process-and-context-switch.proc | 0.53 / 0.49 | 0.20 / 0.26 | 2.7 ❌ |
| sar | process-and-context-switch.cswch | 0.51 / 0.46 | 0.23 / 0.44 | 2.2 ❌ |
| sar | memory.memused-percent | 0.37 / 0.44 | 0.19 / 0.38 | 2.0 ⚠️ |
| sar | paging.fault | 0.55 / 0.64 | 0.23 / 0.39 | 2.4 ❌ |
| sar | network.net-dev[0].rxpck | 0.02 / 0.14 | 0.01 / 0.09 | 2.1 ❌ |
| sar | network.net-dev[0].txpck | 0.02 / 0.14 | 0.01 / 0.09 | 2.1 ❌ |
| sar | network.net-dev[1].rxpck | 0.93 / 0.88 | 0.10 / 0.28 | 9.2 ❌ |
| sar | network.net-dev[1].txpck | 0.44 / 0.53 | 0.20 / 0.37 | 2.2 ❌ |
| pcap | Header_Length | 0.29 / 0.69 | 0.12 / 0.33 | 2.5 ❌ |
| pcap | Protocol Type | 0.02 / 0.06 | 0.02 / 0.12 | 1.1 ⚠️ |
| pcap | Time_To_Live | 0.26 / 0.49 | 0.07 / 0.13 | 3.6 ❌ |
| pcap | Rate | 0.63 / nan | 0.16 / inf | 4.0 ❌ |
| pcap | syn_flag_number | 0.36 / 0.66 | 0.13 / 0.26 | 2.8 ❌ |
| pcap | rst_flag_number | 0.35 / 0.57 | 0.07 / 0.17 | 5.0 ❌ |
| pcap | ack_flag_number | 0.35 / 0.57 | 0.08 / 0.17 | 4.6 ❌ |
| pcap | TCP | 0.27 / 0.44 | 0.10 / 0.20 | 2.6 ❌ |
| pcap | UDP | 0.05 / 0.13 | 0.07 / 0.11 | 0.7 ✅ |
| pcap | DNS | 0.12 / 0.72 | 0.02 / 0.06 | 5.8 ❌ |
| pcap | Telnet | 0.27 / 0.48 | 0.17 / 0.30 | 1.6 ⚠️ |
| pcap | HTTP | 0.11 / 0.29 | 0.06 / 0.20 | 1.9 ⚠️ |
| pcap | ICMP | 0.36 / 0.59 | 0.06 / 0.13 | 5.7 ❌ |
| pcap | Tot sum | 0.18 / 0.32 | 0.09 / 0.14 | 1.9 ⚠️ |
| pcap | AVG | 0.18 / 0.32 | 0.09 / 0.13 | 1.9 ⚠️ |
| pcap | Std | 0.29 / 0.39 | 0.11 / 0.16 | 2.5 ❌ |
| pcap | IAT | 0.64 / 1.14 | 0.16 / 0.13 | 4.1 ❌ |
| pcap | Number | 0.00 / 0.10 | 0.00 / 0.02 | 4.2 ❌ |

## silent+resp-1ddfae+q62+hw8x2 qemu6.2.0 · 27/10 15:29 · arm · 10 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_readlink | 0.06 / 0.09 | 0.19 / 1.84 | 0.3 ✅ |
| strace | Call_getppid | 0.06 / 0.12 | 0.11 / 2.31 | 0.6 ✅ |
| strace | Call_sendto | 0.06 / 0.13 | 0.18 / 0.66 | 0.3 ✅ |
| strace | Call_read | 0.04 / 0.09 | 0.37 / 0.61 | 0.1 ✅ |
| strace | Call_gettimeofday | 0.01 / 0.03 | 0.06 / 0.27 | 0.2 ✅ |
| strace | Call_getdents | 0.01 / 0.04 | 0.11 / 0.27 | 0.1 ✅ |
| strace | Call_nanosleep | 0.00 / 0.01 | 0.04 / 0.17 | 0.1 ✅ |
| strace | Call_recvfrom | 0.06 / 0.62 | 0.02 / 0.15 | 3.2 ❌ |
| strace | Call_rt_sigprocmask | 0.01 / 0.03 | 0.04 / 0.29 | 0.2 ✅ |
| strace | Call_close | 0.02 / 0.12 | 0.24 / 0.75 | 0.1 ✅ |
| strace | Call_lseek | 0.01 / 0.04 | 0.00 / 0.48 | nan |
| strace | Call_open | 0.02 / 0.06 | 0.25 / 0.78 | 0.1 ✅ |
| strace | Call_fcntl64 | 0.06 / 0.49 | 0.02 / 0.16 | 2.8 ❌ |
| strace | Call_rt_sigaction | 0.01 / 0.03 | 0.03 / 0.16 | 0.2 ✅ |
| strace | Call_fstat64 | 0.02 / 0.10 | 0.04 / 0.14 | 0.6 ✅ |
| sar | cpu-load[0].usr | 0.09 / 0.10 | 0.15 / 0.25 | 0.6 ✅ |
| sar | cpu-load[0].sys | 0.15 / 0.06 | 0.17 / 0.31 | 0.9 ✅ |
| sar | cpu-load[0].idle | 0.18 / 0.04 | 0.18 / 0.29 | 1.0 ✅ |
| sar | queue.ldavg-1 | 0.11 / 0.18 | 0.18 / 0.33 | 0.6 ✅ |
| sar | queue.runq-sz | 0.01 / 0.03 | 0.12 / 0.19 | 0.1 ✅ |
| sar | process-and-context-switch.proc | 0.03 / 0.04 | 0.18 / 0.37 | 0.2 ✅ |
| sar | process-and-context-switch.cswch | 0.19 / 0.06 | 0.20 / 0.37 | 0.9 ✅ |
| sar | memory.memused-percent | 0.13 / 0.10 | 0.19 / 0.22 | 0.7 ✅ |
| sar | paging.fault | 0.00 / nan | 0.00 / nan | nan |
| sar | network.net-dev[0].rxpck | 0.01 / 0.00 | 0.01 / 0.02 | 1.2 ⚠️ |
| sar | network.net-dev[0].txpck | 0.01 / 0.00 | 0.01 / 0.02 | 1.2 ⚠️ |
| sar | network.net-dev[1].rxpck | 0.51 / 0.45 | 0.08 / 0.46 | 6.2 ❌ |
| sar | network.net-dev[1].txpck | 0.07 / 0.12 | 0.18 / 0.16 | 0.4 ✅ |
| pcap | Header_Length | 0.30 / 1.00 | 0.08 / 0.26 | 3.7 ❌ |
| pcap | Protocol Type | 0.08 / 0.27 | 0.04 / 0.16 | 2.0 ⚠️ |
| pcap | Time_To_Live | 0.21 / 0.33 | 0.06 / 0.22 | 3.5 ❌ |
| pcap | Rate | 0.11 / 1.02 | 0.24 / inf | 0.5 ✅ |
| pcap | syn_flag_number | 0.14 / 0.15 | 0.06 / 0.13 | 2.3 ❌ |
| pcap | rst_flag_number | 0.29 / 0.46 | 0.04 / 0.16 | 8.3 ❌ |
| pcap | ack_flag_number | 0.36 / 1.07 | 0.08 / 0.27 | 4.6 ❌ |
| pcap | TCP | 0.31 / 0.49 | 0.06 / 0.13 | 5.2 ❌ |
| pcap | UDP | 0.24 / 0.42 | 0.07 / 0.15 | 3.4 ❌ |
| pcap | DNS | 0.02 / 0.09 | 0.01 / 0.05 | 3.2 ❌ |
| pcap | Telnet | 0.20 / 0.21 | 0.12 / 0.24 | 1.6 ⚠️ |
| pcap | HTTP | 0.09 / 0.24 | 0.01 / 0.09 | 7.0 ❌ |
| pcap | ICMP | 0.07 / 0.18 | 0.03 / 0.11 | 2.4 ❌ |
| pcap | Tot sum | 0.26 / 0.40 | 0.08 / 0.16 | 3.3 ❌ |
| pcap | AVG | 0.26 / 0.39 | 0.08 / 0.16 | 3.3 ❌ |
| pcap | Std | 0.34 / 0.51 | 0.08 / 0.21 | 4.1 ❌ |
| pcap | IAT | 0.11 / 0.51 | 0.24 / 0.16 | 0.5 ✅ |
| pcap | Number | 0.00 / 0.02 | 0.00 / 0.03 | 1.3 ⚠️ |

## silent+resp-835db3+q62+hw8x3 qemu6.2.0 · 27/10 15:43 · mips · 10 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.04 / 0.08 | 0.48 / 0.96 | 0.1 ✅ |
| strace | Call_sendto | 0.05 / 0.06 | 0.24 / 0.55 | 0.2 ✅ |
| strace | Call_getdents64 | 0.02 / 0.04 | 0.13 / 0.33 | 0.1 ✅ |
| strace | Call_close | 0.02 / 0.06 | 0.43 / 1.27 | 0.1 ✅ |
| strace | Call_open | 0.02 / 0.05 | 0.42 / 1.19 | 0.1 ✅ |
| strace | Call_fcntl | 0.01 / 0.02 | 0.09 / 0.26 | 0.1 ✅ |
| strace | Call_nanosleep | 0.00 / 0.00 | 0.16 / 0.38 | 0.0 ✅ |
| strace | Call_getppid | 0.03 / 0.09 | 0.19 / 0.50 | 0.1 ✅ |
| strace | Call_getpid | 0.03 / 0.09 | 0.20 / 0.50 | 0.1 ✅ |
| strace | Call_fstat | 0.01 / 0.04 | 0.07 / 0.23 | 0.2 ✅ |
| strace | Call_socket | 0.00 / 0.01 | 0.05 / 0.24 | 0.1 ✅ |
| strace | Call_connect | 0.01 / 0.01 | 0.04 / 0.26 | 0.1 ✅ |
| strace | Call_time | 0.00 / 0.01 | 0.09 / 0.24 | 0.0 ✅ |
| strace | Call_rt_sigprocmask | 0.02 / 0.09 | 0.08 / 0.30 | 0.2 ✅ |
| strace | Call_rt_sigaction | 0.01 / 0.06 | 0.07 / 0.28 | 0.2 ✅ |
| sar | cpu-load[0].usr | 0.03 / 0.04 | 0.16 / 0.21 | 0.2 ✅ |
| sar | cpu-load[0].sys | 0.09 / 0.06 | 0.14 / 0.23 | 0.6 ✅ |
| sar | cpu-load[0].idle | 0.08 / 0.02 | 0.19 / 0.21 | 0.4 ✅ |
| sar | queue.ldavg-1 | 0.17 / 0.21 | 0.23 / 0.29 | 0.7 ✅ |
| sar | queue.runq-sz | 0.02 / 0.09 | 0.06 / 0.10 | 0.4 ✅ |
| sar | process-and-context-switch.proc | 0.36 / 0.29 | 0.20 / 0.26 | 1.9 ⚠️ |
| sar | process-and-context-switch.cswch | 0.30 / 0.25 | 0.23 / 0.44 | 1.3 ⚠️ |
| sar | memory.memused-percent | 0.52 / 0.47 | 0.19 / 0.38 | 2.8 ❌ |
| sar | paging.fault | 0.39 / 0.35 | 0.23 / 0.39 | 1.6 ⚠️ |
| sar | network.net-dev[0].rxpck | 0.02 / 0.14 | 0.01 / 0.09 | 2.1 ❌ |
| sar | network.net-dev[0].txpck | 0.02 / 0.14 | 0.01 / 0.09 | 2.1 ❌ |
| sar | network.net-dev[1].rxpck | 0.86 / 0.86 | 0.10 / 0.28 | 8.5 ❌ |
| sar | network.net-dev[1].txpck | 0.31 / 0.33 | 0.20 / 0.37 | 1.6 ⚠️ |
| pcap | Header_Length | 0.31 / 0.68 | 0.12 / 0.33 | 2.7 ❌ |
| pcap | Protocol Type | 0.02 / 0.12 | 0.02 / 0.12 | 1.1 ⚠️ |
| pcap | Time_To_Live | 0.18 / 0.40 | 0.07 / 0.13 | 2.5 ❌ |
| pcap | Rate | 0.56 / nan | 0.16 / inf | 3.6 ❌ |
| pcap | syn_flag_number | 0.33 / 0.63 | 0.13 / 0.26 | 2.6 ❌ |
| pcap | rst_flag_number | 0.18 / 0.39 | 0.07 / 0.17 | 2.5 ❌ |
| pcap | ack_flag_number | 0.16 / 0.36 | 0.08 / 0.17 | 2.2 ❌ |
| pcap | TCP | 0.34 / 0.54 | 0.10 / 0.20 | 3.3 ❌ |
| pcap | UDP | 0.14 / 0.22 | 0.07 / 0.11 | 2.0 ❌ |
| pcap | DNS | 0.07 / 0.41 | 0.02 / 0.06 | 3.2 ❌ |
| pcap | Telnet | 0.36 / 0.61 | 0.17 / 0.30 | 2.1 ❌ |
| pcap | HTTP | 0.11 / 0.29 | 0.06 / 0.20 | 1.9 ⚠️ |
| pcap | ICMP | 0.34 / 0.57 | 0.06 / 0.13 | 5.3 ❌ |
| pcap | Tot sum | 0.22 / 0.40 | 0.09 / 0.14 | 2.4 ❌ |
| pcap | AVG | 0.22 / 0.40 | 0.09 / 0.13 | 2.4 ❌ |
| pcap | Std | 0.36 / 0.51 | 0.11 / 0.16 | 3.2 ❌ |
| pcap | IAT | 0.55 / 0.68 | 0.16 / 0.13 | 3.5 ❌ |
| pcap | Number | 0.00 / 0.07 | 0.00 / 0.02 | 2.5 ❌ |

## silent+resp-4635c3+q62+hw8x2 qemu6.2.0 · 27/10 16:36 · arm · 10 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_readlink | 0.06 / 0.09 | 0.19 / 1.84 | 0.3 ✅ |
| strace | Call_getppid | 0.09 / 0.16 | 0.11 / 2.31 | 0.8 ✅ |
| strace | Call_sendto | 0.08 / 0.18 | 0.18 / 0.66 | 0.4 ✅ |
| strace | Call_read | 0.04 / 0.04 | 0.37 / 0.61 | 0.1 ✅ |
| strace | Call_gettimeofday | 0.03 / 0.05 | 0.06 / 0.27 | 0.4 ✅ |
| strace | Call_getdents | 0.01 / 0.03 | 0.11 / 0.27 | 0.1 ✅ |
| strace | Call_nanosleep | 0.00 / 0.01 | 0.04 / 0.17 | 0.1 ✅ |
| strace | Call_recvfrom | 0.04 / 0.34 | 0.02 / 0.15 | 1.8 ⚠️ |
| strace | Call_rt_sigprocmask | 0.00 / 0.01 | 0.04 / 0.29 | 0.1 ✅ |
| strace | Call_close | 0.02 / 0.13 | 0.24 / 0.75 | 0.1 ✅ |
| strace | Call_lseek | 0.01 / 0.04 | 0.00 / 0.48 | nan |
| strace | Call_open | 0.02 / 0.06 | 0.25 / 0.78 | 0.1 ✅ |
| strace | Call_fcntl64 | 0.04 / 0.40 | 0.02 / 0.16 | 2.0 ⚠️ |
| strace | Call_rt_sigaction | 0.00 / 0.01 | 0.03 / 0.16 | 0.1 ✅ |
| strace | Call_fstat64 | 0.02 / 0.10 | 0.04 / 0.14 | 0.6 ✅ |
| sar | cpu-load[0].usr | 0.11 / 0.14 | 0.15 / 0.25 | 0.8 ✅ |
| sar | cpu-load[0].sys | 0.08 / 0.07 | 0.17 / 0.31 | 0.5 ✅ |
| sar | cpu-load[0].idle | 0.07 / 0.04 | 0.18 / 0.29 | 0.4 ✅ |
| sar | queue.ldavg-1 | 0.08 / 0.07 | 0.18 / 0.33 | 0.5 ✅ |
| sar | queue.runq-sz | 0.02 / 0.04 | 0.12 / 0.19 | 0.1 ✅ |
| sar | process-and-context-switch.proc | 0.16 / 0.11 | 0.18 / 0.37 | 0.9 ✅ |
| sar | process-and-context-switch.cswch | 0.20 / 0.09 | 0.20 / 0.37 | 1.0 ✅ |
| sar | memory.memused-percent | 0.12 / 0.10 | 0.19 / 0.22 | 0.6 ✅ |
| sar | paging.fault | 0.00 / nan | 0.00 / nan | nan |
| sar | network.net-dev[0].rxpck | 0.02 / 0.01 | 0.01 / 0.02 | 1.7 ⚠️ |
| sar | network.net-dev[0].txpck | 0.02 / 0.01 | 0.01 / 0.02 | 1.7 ⚠️ |
| sar | network.net-dev[1].rxpck | 0.53 / 0.53 | 0.08 / 0.46 | 6.4 ❌ |
| sar | network.net-dev[1].txpck | 0.14 / 0.16 | 0.18 / 0.16 | 0.8 ✅ |
| pcap | Header_Length | 0.28 / 0.95 | 0.08 / 0.26 | 3.4 ❌ |
| pcap | Protocol Type | 0.07 / 0.26 | 0.04 / 0.16 | 1.9 ⚠️ |
| pcap | Time_To_Live | 0.15 / 0.32 | 0.06 / 0.22 | 2.4 ❌ |
| pcap | Rate | 0.35 / inf | 0.24 / inf | 1.4 ⚠️ |
| pcap | syn_flag_number | 0.14 / 0.15 | 0.06 / 0.13 | 2.4 ❌ |
| pcap | rst_flag_number | 0.10 / 0.23 | 0.04 / 0.16 | 2.9 ❌ |
| pcap | ack_flag_number | 0.19 / 0.77 | 0.08 / 0.27 | 2.4 ❌ |
| pcap | TCP | 0.29 / 0.45 | 0.06 / 0.13 | 4.8 ❌ |
| pcap | UDP | 0.24 / 0.40 | 0.07 / 0.15 | 3.4 ❌ |
| pcap | DNS | 0.02 / 0.10 | 0.01 / 0.05 | 4.1 ❌ |
| pcap | Telnet | 0.20 / 0.20 | 0.12 / 0.24 | 1.6 ⚠️ |
| pcap | HTTP | 0.09 / 0.24 | 0.01 / 0.09 | 7.0 ❌ |
| pcap | ICMP | 0.07 / 0.17 | 0.03 / 0.11 | 2.1 ❌ |
| pcap | Tot sum | 0.26 / 0.38 | 0.08 / 0.16 | 3.3 ❌ |
| pcap | AVG | 0.25 / 0.37 | 0.08 / 0.16 | 3.2 ❌ |
| pcap | Std | 0.31 / 0.48 | 0.08 / 0.21 | 3.8 ❌ |
| pcap | IAT | 0.35 / 0.61 | 0.24 / 0.16 | 1.4 ⚠️ |
| pcap | Number | 0.00 / 0.04 | 0.00 / 0.03 | 1.6 ⚠️ |

## silent+resp-835db3+q62+hw8x2 qemu6.2.0 · 27/10 16:49 · mips · 10 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.04 / 0.09 | 0.48 / 0.96 | 0.1 ✅ |
| strace | Call_sendto | 0.08 / 0.10 | 0.24 / 0.55 | 0.3 ✅ |
| strace | Call_getdents64 | 0.02 / 0.03 | 0.13 / 0.33 | 0.1 ✅ |
| strace | Call_close | 0.04 / 0.11 | 0.43 / 1.27 | 0.1 ✅ |
| strace | Call_open | 0.04 / 0.09 | 0.42 / 1.19 | 0.1 ✅ |
| strace | Call_fcntl | 0.02 / 0.05 | 0.09 / 0.26 | 0.2 ✅ |
| strace | Call_nanosleep | 0.01 / 0.02 | 0.16 / 0.38 | 0.1 ✅ |
| strace | Call_getppid | 0.03 / 0.10 | 0.19 / 0.50 | 0.2 ✅ |
| strace | Call_getpid | 0.03 / 0.10 | 0.20 / 0.50 | 0.2 ✅ |
| strace | Call_fstat | 0.01 / 0.03 | 0.07 / 0.23 | 0.2 ✅ |
| strace | Call_socket | 0.03 / 0.06 | 0.05 / 0.24 | 0.6 ✅ |
| strace | Call_connect | 0.03 / 0.06 | 0.04 / 0.26 | 0.7 ✅ |
| strace | Call_time | 0.00 / 0.02 | 0.09 / 0.24 | 0.0 ✅ |
| strace | Call_rt_sigprocmask | 0.02 / 0.09 | 0.08 / 0.30 | 0.2 ✅ |
| strace | Call_rt_sigaction | 0.01 / 0.06 | 0.07 / 0.28 | 0.2 ✅ |
| sar | cpu-load[0].usr | 0.09 / 0.08 | 0.16 / 0.21 | 0.6 ✅ |
| sar | cpu-load[0].sys | 0.06 / 0.06 | 0.14 / 0.23 | 0.5 ✅ |
| sar | cpu-load[0].idle | 0.03 / 0.04 | 0.19 / 0.21 | 0.2 ✅ |
| sar | queue.ldavg-1 | 0.17 / 0.27 | 0.23 / 0.29 | 0.8 ✅ |
| sar | queue.runq-sz | 0.04 / 0.13 | 0.06 / 0.10 | 0.7 ✅ |
| sar | process-and-context-switch.proc | 0.39 / 0.39 | 0.20 / 0.26 | 2.0 ⚠️ |
| sar | process-and-context-switch.cswch | 0.36 / 0.34 | 0.23 / 0.44 | 1.6 ⚠️ |
| sar | memory.memused-percent | 0.44 / 0.41 | 0.19 / 0.38 | 2.4 ❌ |
| sar | paging.fault | 0.41 / 0.48 | 0.23 / 0.39 | 1.8 ⚠️ |
| sar | network.net-dev[0].rxpck | 0.02 / 0.14 | 0.01 / 0.09 | 2.1 ❌ |
| sar | network.net-dev[0].txpck | 0.02 / 0.14 | 0.01 / 0.09 | 2.1 ❌ |
| sar | network.net-dev[1].rxpck | 0.87 / 0.86 | 0.10 / 0.28 | 8.6 ❌ |
| sar | network.net-dev[1].txpck | 0.34 / 0.42 | 0.20 / 0.37 | 1.7 ⚠️ |
| pcap | Header_Length | 0.31 / 0.77 | 0.12 / 0.33 | 2.6 ❌ |
| pcap | Protocol Type | 0.02 / 0.09 | 0.02 / 0.12 | 1.0 ⚠️ |
| pcap | Time_To_Live | 0.19 / 0.40 | 0.07 / 0.13 | 2.6 ❌ |
| pcap | Rate | 0.55 / nan | 0.16 / inf | 3.5 ❌ |
| pcap | syn_flag_number | 0.31 / 0.60 | 0.13 / 0.26 | 2.5 ❌ |
| pcap | rst_flag_number | 0.18 / 0.38 | 0.07 / 0.17 | 2.6 ❌ |
| pcap | ack_flag_number | 0.17 / 0.36 | 0.08 / 0.17 | 2.2 ❌ |
| pcap | TCP | 0.32 / 0.51 | 0.10 / 0.20 | 3.1 ❌ |
| pcap | UDP | 0.11 / 0.17 | 0.07 / 0.11 | 1.6 ⚠️ |
| pcap | DNS | 0.08 / 0.51 | 0.02 / 0.06 | 3.9 ❌ |
| pcap | Telnet | 0.32 / 0.57 | 0.17 / 0.30 | 1.9 ⚠️ |
| pcap | HTTP | 0.11 / 0.29 | 0.06 / 0.20 | 1.9 ⚠️ |
| pcap | ICMP | 0.34 / 0.58 | 0.06 / 0.13 | 5.5 ❌ |
| pcap | Tot sum | 0.20 / 0.36 | 0.09 / 0.14 | 2.2 ❌ |
| pcap | AVG | 0.20 / 0.36 | 0.09 / 0.13 | 2.2 ❌ |
| pcap | Std | 0.34 / 0.48 | 0.11 / 0.16 | 3.0 ❌ |
| pcap | IAT | 0.54 / 0.81 | 0.16 / 0.13 | 3.4 ❌ |
| pcap | Number | 0.00 / 0.10 | 0.00 / 0.02 | 3.8 ❌ |

## Tóm tắt

Đếm đặc trưng theo lệch / nền: ✅ ≤ 1, ⚠️ 1–2, ❌ > 2 (bỏ đặc trưng không tính được nền). KS-D TB không phụ thuộc nền.

| Nhóm | Chip | strace ✅/⚠️/❌ | sar ✅/⚠️/❌ | pcap ✅/⚠️/❌ | KS-D TB strace / sar / pcap | ❌ |
|---|---|---|---|---|---|---|
| silent+q62+hw8x2 qemu6.2.0 · 27/10 10:51 | arm | 12/2/0 | 9/2/1 | 0/1/17 | 0.024 / 0.144 / 0.315 | net-dev[1].rxpck, Header_Length, Time_To_Live, Rate, syn, rst, ack, TCP, UDP, DNS, Telnet, HTTP, ICMP, Tot sum, AVG, Std, IAT, Number |
| silent+q62+hw8x3 qemu6.2.0 · 27/10 11:04 | mips | 15/0/0 | 4/2/7 | 1/5/12 | 0.046 / 0.299 / 0.264 | process-and-context-switch.proc, process-and-context-switch.cswch, paging.fault, net-dev[0].rxpck, net-dev[0].txpck, net-dev[1].rxpck, net-dev[1].txpck, Header_Length, Time_To_Live, Rate, syn, rst, ack, TCP, DNS, ICMP, Std, IAT, Number |
| silent+resp-1ddfae+q62+hw8x2 qemu6.2.0 · 27/10 15:29 | arm | 12/0/2 | 9/2/1 | 2/3/13 | 0.031 / 0.114 / 0.189 | Call_recvfrom, Call_fcntl64, net-dev[1].rxpck, Header_Length, Time_To_Live, syn, rst, ack, TCP, UDP, DNS, HTTP, ICMP, Tot sum, AVG, Std |
| silent+resp-835db3+q62+hw8x3 qemu6.2.0 · 27/10 15:43 | mips | 15/0/0 | 5/4/4 | 0/2/16 | 0.018 / 0.244 / 0.248 | memory.memused-percent, net-dev[0].rxpck, net-dev[0].txpck, net-dev[1].rxpck, Header_Length, Time_To_Live, Rate, syn, rst, ack, TCP, UDP, DNS, Telnet, ICMP, Tot sum, AVG, Std, IAT, Number |
| silent+resp-4635c3+q62+hw8x2 qemu6.2.0 · 27/10 16:36 | arm | 12/2/0 | 9/2/1 | 0/5/13 | 0.030 / 0.119 / 0.186 | net-dev[1].rxpck, Header_Length, Time_To_Live, syn, rst, ack, TCP, UDP, DNS, HTTP, ICMP, Tot sum, AVG, Std |
| silent+resp-835db3+q62+hw8x2 qemu6.2.0 · 27/10 16:49 | mips | 15/0/0 | 5/4/4 | 0/4/14 | 0.028 / 0.250 / 0.239 | memory.memused-percent, net-dev[0].rxpck, net-dev[0].txpck, net-dev[1].rxpck, Header_Length, Time_To_Live, Rate, syn, rst, ack, TCP, DNS, ICMP, Tot sum, AVG, Std, IAT, Number |
