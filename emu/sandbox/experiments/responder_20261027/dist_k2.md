# Phân phối từng đặc trưng: sandbox vs dataset cùng hash (KS-D, W/σ) và nhiễu nền dataset

Mỗi ô: `KS-D / W/σ`. **Nền** = trung vị dataset-vs-dataset (hash khác, cùng tỉ lệ họ). Lệch ≤ nền ≈ khớp.

## silent+hw8x2 qemu8.2.2 · 27/10 01:22 · arm · 10 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_readlink | 0.02 / 0.02 | 0.19 / 1.84 | 0.1 ✅ |
| strace | Call_getppid | 0.01 / 0.02 | 0.11 / 2.31 | 0.1 ✅ |
| strace | Call_sendto | 0.05 / 0.10 | 0.18 / 0.66 | 0.3 ✅ |
| strace | Call_read | 0.05 / 0.13 | 0.37 / 0.61 | 0.1 ✅ |
| strace | Call_gettimeofday | 0.02 / 0.02 | 0.06 / 0.27 | 0.3 ✅ |
| strace | Call_getdents | 0.01 / 0.02 | 0.11 / 0.27 | 0.1 ✅ |
| strace | Call_nanosleep | 0.01 / 0.02 | 0.04 / 0.17 | 0.2 ✅ |
| strace | Call_recvfrom | 0.02 / 0.12 | 0.02 / 0.15 | 1.1 ⚠️ |
| strace | Call_rt_sigprocmask | 0.00 / 0.01 | 0.04 / 0.29 | 0.1 ✅ |
| strace | Call_close | 0.02 / 0.07 | 0.24 / 0.75 | 0.1 ✅ |
| strace | Call_lseek | 0.00 / 0.01 | 0.00 / 0.48 | nan |
| strace | Call_open | 0.01 / 0.02 | 0.25 / 0.78 | 0.0 ✅ |
| strace | Call_fcntl64 | 0.02 / 0.10 | 0.02 / 0.16 | 1.0 ✅ |
| strace | Call_rt_sigaction | 0.00 / 0.02 | 0.03 / 0.16 | 0.1 ✅ |
| strace | Call_fstat64 | 0.01 / 0.03 | 0.04 / 0.14 | 0.2 ✅ |
| sar | cpu-load[0].usr | 0.17 / 0.18 | 0.15 / 0.25 | 1.2 ⚠️ |
| sar | cpu-load[0].sys | 0.16 / 0.09 | 0.17 / 0.31 | 1.0 ✅ |
| sar | cpu-load[0].idle | 0.13 / 0.02 | 0.18 / 0.29 | 0.7 ✅ |
| sar | queue.ldavg-1 | 0.12 / 0.13 | 0.18 / 0.33 | 0.7 ✅ |
| sar | queue.runq-sz | 0.01 / 0.03 | 0.12 / 0.19 | 0.1 ✅ |
| sar | process-and-context-switch.proc | 0.10 / 0.08 | 0.18 / 0.37 | 0.6 ✅ |
| sar | process-and-context-switch.cswch | 0.16 / 0.10 | 0.20 / 0.37 | 0.8 ✅ |
| sar | memory.memused-percent | 0.09 / 0.05 | 0.19 / 0.22 | 0.5 ✅ |
| sar | paging.fault | 0.00 / nan | 0.00 / nan | nan |
| sar | network.net-dev[0].rxpck | 0.01 / 0.01 | 0.01 / 0.02 | 1.2 ⚠️ |
| sar | network.net-dev[0].txpck | 0.01 / 0.01 | 0.01 / 0.02 | 1.2 ⚠️ |
| sar | network.net-dev[1].rxpck | 0.83 / 0.77 | 0.08 / 0.46 | 10.2 ❌ |
| sar | network.net-dev[1].txpck | 0.09 / 0.09 | 0.18 / 0.16 | 0.5 ✅ |
| pcap | Header_Length | 0.44 / 0.59 | 0.08 / 0.26 | 5.4 ❌ |
| pcap | Protocol Type | 0.07 / 0.25 | 0.04 / 0.16 | 1.8 ⚠️ |
| pcap | Time_To_Live | 0.29 / 0.47 | 0.06 / 0.22 | 4.8 ❌ |
| pcap | Rate | 0.33 / inf | 0.24 / inf | 1.4 ⚠️ |
| pcap | syn_flag_number | 0.54 / 0.79 | 0.06 / 0.13 | 8.9 ❌ |
| pcap | rst_flag_number | 0.29 / 0.49 | 0.04 / 0.16 | 8.3 ❌ |
| pcap | ack_flag_number | 0.39 / 0.59 | 0.08 / 0.27 | 5.1 ❌ |
| pcap | TCP | 0.41 / 0.57 | 0.06 / 0.13 | 6.8 ❌ |
| pcap | UDP | 0.24 / 0.39 | 0.07 / 0.15 | 3.3 ❌ |
| pcap | DNS | 0.02 / 0.09 | 0.01 / 0.05 | 3.6 ❌ |
| pcap | Telnet | 0.29 / 0.25 | 0.12 / 0.24 | 2.4 ❌ |
| pcap | HTTP | 0.09 / 0.24 | 0.01 / 0.09 | 7.0 ❌ |
| pcap | ICMP | 0.27 / 0.49 | 0.03 / 0.11 | 8.7 ❌ |
| pcap | Tot sum | 0.43 / 0.42 | 0.08 / 0.16 | 5.5 ❌ |
| pcap | AVG | 0.43 / 0.42 | 0.08 / 0.16 | 5.5 ❌ |
| pcap | Std | 0.42 / 0.51 | 0.08 / 0.21 | 5.2 ❌ |
| pcap | IAT | 0.34 / 0.58 | 0.24 / 0.16 | 1.4 ⚠️ |
| pcap | Number | 0.00 / 0.04 | 0.00 / 0.03 | 1.8 ⚠️ |

## silent+hw8x3 qemu8.2.2 · 27/10 01:36 · mips · 10 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.10 / 0.16 | 0.48 / 0.96 | 0.2 ✅ |
| strace | Call_sendto | 0.08 / 0.13 | 0.24 / 0.55 | 0.3 ✅ |
| strace | Call_getdents64 | 0.05 / 0.13 | 0.13 / 0.33 | 0.4 ✅ |
| strace | Call_close | 0.11 / 0.27 | 0.43 / 1.27 | 0.3 ✅ |
| strace | Call_open | 0.10 / 0.26 | 0.42 / 1.19 | 0.2 ✅ |
| strace | Call_fcntl | 0.05 / 0.11 | 0.09 / 0.26 | 0.5 ✅ |
| strace | Call_nanosleep | 0.02 / 0.05 | 0.16 / 0.38 | 0.1 ✅ |
| strace | Call_getppid | 0.11 / 0.27 | 0.19 / 0.50 | 0.6 ✅ |
| strace | Call_getpid | 0.11 / 0.28 | 0.20 / 0.50 | 0.5 ✅ |
| strace | Call_fstat | 0.03 / 0.11 | 0.07 / 0.23 | 0.5 ✅ |
| strace | Call_socket | 0.03 / 0.06 | 0.05 / 0.24 | 0.6 ✅ |
| strace | Call_connect | 0.03 / 0.07 | 0.04 / 0.26 | 0.7 ✅ |
| strace | Call_time | 0.02 / 0.06 | 0.09 / 0.24 | 0.2 ✅ |
| strace | Call_rt_sigprocmask | 0.05 / 0.16 | 0.08 / 0.30 | 0.6 ✅ |
| strace | Call_rt_sigaction | 0.03 / 0.12 | 0.07 / 0.28 | 0.4 ✅ |
| sar | cpu-load[0].usr | 0.08 / 0.08 | 0.16 / 0.21 | 0.5 ✅ |
| sar | cpu-load[0].sys | 0.06 / 0.05 | 0.14 / 0.23 | 0.5 ✅ |
| sar | cpu-load[0].idle | 0.07 / 0.04 | 0.19 / 0.21 | 0.4 ✅ |
| sar | queue.ldavg-1 | 0.60 / 0.80 | 0.23 / 0.29 | 2.6 ❌ |
| sar | queue.runq-sz | 0.08 / 0.18 | 0.06 / 0.10 | 1.3 ⚠️ |
| sar | process-and-context-switch.proc | 0.53 / 0.54 | 0.20 / 0.26 | 2.7 ❌ |
| sar | process-and-context-switch.cswch | 0.55 / 0.52 | 0.23 / 0.44 | 2.3 ❌ |
| sar | memory.memused-percent | 0.51 / 0.50 | 0.19 / 0.38 | 2.7 ❌ |
| sar | paging.fault | 0.58 / 0.71 | 0.23 / 0.39 | 2.5 ❌ |
| sar | network.net-dev[0].rxpck | 0.02 / 0.25 | 0.01 / 0.09 | 1.8 ⚠️ |
| sar | network.net-dev[0].txpck | 0.02 / 0.25 | 0.01 / 0.09 | 1.8 ⚠️ |
| sar | network.net-dev[1].rxpck | 0.92 / 0.88 | 0.10 / 0.28 | 9.1 ❌ |
| sar | network.net-dev[1].txpck | 0.47 / 0.61 | 0.20 / 0.37 | 2.4 ❌ |
| pcap | Header_Length | 0.25 / 0.52 | 0.12 / 0.33 | 2.1 ❌ |
| pcap | Protocol Type | 0.02 / 0.08 | 0.02 / 0.12 | 1.1 ⚠️ |
| pcap | Time_To_Live | 0.26 / 0.48 | 0.07 / 0.13 | 3.6 ❌ |
| pcap | Rate | 0.75 / nan | 0.16 / inf | 4.8 ❌ |
| pcap | syn_flag_number | 0.32 / 0.60 | 0.13 / 0.26 | 2.5 ❌ |
| pcap | rst_flag_number | 0.35 / 0.57 | 0.07 / 0.17 | 5.0 ❌ |
| pcap | ack_flag_number | 0.35 / 0.57 | 0.08 / 0.17 | 4.6 ❌ |
| pcap | TCP | 0.21 / 0.38 | 0.10 / 0.20 | 2.0 ❌ |
| pcap | UDP | 0.03 / 0.10 | 0.07 / 0.11 | 0.4 ✅ |
| pcap | DNS | 0.15 / 0.87 | 0.02 / 0.06 | 7.4 ❌ |
| pcap | Telnet | 0.24 / 0.42 | 0.17 / 0.30 | 1.4 ⚠️ |
| pcap | HTTP | 0.11 / 0.29 | 0.06 / 0.20 | 1.9 ⚠️ |
| pcap | ICMP | 0.36 / 0.59 | 0.06 / 0.13 | 5.7 ❌ |
| pcap | Tot sum | 0.16 / 0.31 | 0.09 / 0.14 | 1.7 ⚠️ |
| pcap | AVG | 0.16 / 0.30 | 0.09 / 0.13 | 1.7 ⚠️ |
| pcap | Std | 0.24 / 0.32 | 0.11 / 0.16 | 2.1 ❌ |
| pcap | IAT | 0.74 / 1.41 | 0.16 / 0.13 | 4.7 ❌ |
| pcap | Number | 0.01 / 0.15 | 0.00 / 0.02 | 4.8 ❌ |

## hw8x2 qemu8.2.2 · 27/10 01:47 · arm · 10 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_readlink | 0.06 / 0.09 | 0.19 / 1.84 | 0.3 ✅ |
| strace | Call_getppid | 0.03 / 0.06 | 0.11 / 2.31 | 0.3 ✅ |
| strace | Call_sendto | 0.07 / 0.11 | 0.18 / 0.66 | 0.4 ✅ |
| strace | Call_read | 0.09 / 0.24 | 0.37 / 0.61 | 0.3 ✅ |
| strace | Call_gettimeofday | 0.02 / 0.02 | 0.06 / 0.27 | 0.4 ✅ |
| strace | Call_getdents | 0.02 / 0.05 | 0.11 / 0.27 | 0.2 ✅ |
| strace | Call_nanosleep | 0.02 / 0.05 | 0.04 / 0.17 | 0.5 ✅ |
| strace | Call_recvfrom | 0.02 / 0.12 | 0.02 / 0.15 | 1.1 ⚠️ |
| strace | Call_rt_sigprocmask | 0.01 / 0.03 | 0.04 / 0.29 | 0.3 ✅ |
| strace | Call_close | 0.02 / 0.05 | 0.24 / 0.75 | 0.1 ✅ |
| strace | Call_lseek | 0.01 / 0.02 | 0.00 / 0.48 | nan |
| strace | Call_open | 0.00 / 0.02 | 0.25 / 0.78 | 0.0 ✅ |
| strace | Call_fcntl64 | 0.02 / 0.09 | 0.02 / 0.16 | 0.9 ✅ |
| strace | Call_rt_sigaction | 0.01 / 0.03 | 0.03 / 0.16 | 0.2 ✅ |
| strace | Call_fstat64 | 0.00 / 0.02 | 0.04 / 0.14 | 0.1 ✅ |
| sar | cpu-load[0].usr | 0.19 / 0.18 | 0.15 / 0.25 | 1.3 ⚠️ |
| sar | cpu-load[0].sys | 0.19 / 0.09 | 0.17 / 0.31 | 1.1 ⚠️ |
| sar | cpu-load[0].idle | 0.16 / 0.02 | 0.18 / 0.29 | 0.9 ✅ |
| sar | queue.ldavg-1 | 0.12 / 0.17 | 0.18 / 0.33 | 0.7 ✅ |
| sar | queue.runq-sz | 0.01 / 0.03 | 0.12 / 0.19 | 0.1 ✅ |
| sar | process-and-context-switch.proc | 0.07 / 0.04 | 0.18 / 0.37 | 0.4 ✅ |
| sar | process-and-context-switch.cswch | 0.18 / 0.10 | 0.20 / 0.37 | 0.9 ✅ |
| sar | memory.memused-percent | 0.09 / 0.06 | 0.19 / 0.22 | 0.5 ✅ |
| sar | paging.fault | 0.00 / nan | 0.00 / nan | nan |
| sar | network.net-dev[0].rxpck | 0.01 / 0.01 | 0.01 / 0.02 | 1.1 ⚠️ |
| sar | network.net-dev[0].txpck | 0.01 / 0.01 | 0.01 / 0.02 | 1.1 ⚠️ |
| sar | network.net-dev[1].rxpck | 0.86 / 0.78 | 0.08 / 0.46 | 10.6 ❌ |
| sar | network.net-dev[1].txpck | 0.05 / 0.05 | 0.18 / 0.16 | 0.3 ✅ |
| pcap | Header_Length | 0.46 / 0.62 | 0.08 / 0.26 | 5.6 ❌ |
| pcap | Protocol Type | 0.08 / 0.27 | 0.04 / 0.16 | 2.0 ⚠️ |
| pcap | Time_To_Live | 0.30 / 0.48 | 0.06 / 0.22 | 5.0 ❌ |
| pcap | Rate | 0.43 / 0.03 | 0.24 / inf | 1.8 ⚠️ |
| pcap | syn_flag_number | 0.56 / 0.82 | 0.06 / 0.13 | 9.3 ❌ |
| pcap | rst_flag_number | 0.29 / 0.49 | 0.04 / 0.16 | 8.3 ❌ |
| pcap | ack_flag_number | 0.39 / 0.59 | 0.08 / 0.27 | 5.1 ❌ |
| pcap | TCP | 0.43 / 0.60 | 0.06 / 0.13 | 7.2 ❌ |
| pcap | UDP | 0.25 / 0.42 | 0.07 / 0.15 | 3.4 ❌ |
| pcap | DNS | 0.01 / 0.07 | 0.01 / 0.05 | 1.9 ⚠️ |
| pcap | Telnet | 0.33 / 0.28 | 0.12 / 0.24 | 2.8 ❌ |
| pcap | HTTP | 0.09 / 0.24 | 0.01 / 0.09 | 7.0 ❌ |
| pcap | ICMP | 0.27 / 0.49 | 0.03 / 0.11 | 8.7 ❌ |
| pcap | Tot sum | 0.47 / 0.43 | 0.08 / 0.16 | 6.0 ❌ |
| pcap | AVG | 0.47 / 0.43 | 0.08 / 0.16 | 6.0 ❌ |
| pcap | Std | 0.47 / 0.55 | 0.08 / 0.21 | 5.8 ❌ |
| pcap | IAT | 0.43 / 0.58 | 0.24 / 0.16 | 1.8 ⚠️ |
| pcap | Number | 0.00 / 0.03 | 0.00 / 0.03 | 1.0 ⚠️ |

## silent+hw8x1 qemu8.2.2 · 27/10 02:00 · mips · 10 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.05 / 0.11 | 0.48 / 0.96 | 0.1 ✅ |
| strace | Call_sendto | 0.06 / 0.07 | 0.24 / 0.55 | 0.2 ✅ |
| strace | Call_getdents64 | 0.01 / 0.02 | 0.13 / 0.33 | 0.1 ✅ |
| strace | Call_close | 0.05 / 0.13 | 0.43 / 1.27 | 0.1 ✅ |
| strace | Call_open | 0.05 / 0.13 | 0.42 / 1.19 | 0.1 ✅ |
| strace | Call_fcntl | 0.00 / 0.01 | 0.09 / 0.26 | 0.0 ✅ |
| strace | Call_nanosleep | 0.01 / 0.02 | 0.16 / 0.38 | 0.1 ✅ |
| strace | Call_getppid | 0.05 / 0.14 | 0.19 / 0.50 | 0.2 ✅ |
| strace | Call_getpid | 0.05 / 0.14 | 0.20 / 0.50 | 0.2 ✅ |
| strace | Call_fstat | 0.01 / 0.02 | 0.07 / 0.23 | 0.1 ✅ |
| strace | Call_socket | 0.01 / 0.01 | 0.05 / 0.24 | 0.1 ✅ |
| strace | Call_connect | 0.01 / 0.01 | 0.04 / 0.26 | 0.1 ✅ |
| strace | Call_time | 0.00 / 0.02 | 0.09 / 0.24 | 0.0 ✅ |
| strace | Call_rt_sigprocmask | 0.02 / 0.07 | 0.08 / 0.30 | 0.2 ✅ |
| strace | Call_rt_sigaction | 0.01 / 0.04 | 0.07 / 0.28 | 0.1 ✅ |
| sar | cpu-load[0].usr | 0.08 / 0.06 | 0.16 / 0.21 | 0.5 ✅ |
| sar | cpu-load[0].sys | 0.04 / 0.04 | 0.14 / 0.23 | 0.3 ✅ |
| sar | cpu-load[0].idle | 0.06 / 0.02 | 0.19 / 0.21 | 0.3 ✅ |
| sar | queue.ldavg-1 | 0.20 / 0.29 | 0.23 / 0.29 | 0.9 ✅ |
| sar | queue.runq-sz | 0.04 / 0.11 | 0.06 / 0.10 | 0.7 ✅ |
| sar | process-and-context-switch.proc | 0.44 / 0.37 | 0.20 / 0.26 | 2.3 ❌ |
| sar | process-and-context-switch.cswch | 0.40 / 0.34 | 0.23 / 0.44 | 1.7 ⚠️ |
| sar | memory.memused-percent | 0.50 / 0.35 | 0.19 / 0.38 | 2.7 ❌ |
| sar | paging.fault | 0.48 / 0.47 | 0.23 / 0.39 | 2.1 ❌ |
| sar | network.net-dev[0].rxpck | 0.02 / 0.14 | 0.01 / 0.09 | 2.1 ❌ |
| sar | network.net-dev[0].txpck | 0.02 / 0.14 | 0.01 / 0.09 | 2.1 ❌ |
| sar | network.net-dev[1].rxpck | 0.92 / 0.88 | 0.10 / 0.28 | 9.1 ❌ |
| sar | network.net-dev[1].txpck | 0.37 / 0.39 | 0.20 / 0.37 | 1.9 ⚠️ |
| pcap | Header_Length | 0.32 / 0.73 | 0.12 / 0.33 | 2.7 ❌ |
| pcap | Protocol Type | 0.02 / 0.09 | 0.02 / 0.12 | 1.1 ⚠️ |
| pcap | Time_To_Live | 0.26 / 0.49 | 0.07 / 0.13 | 3.6 ❌ |
| pcap | Rate | 0.58 / nan | 0.16 / inf | 3.7 ❌ |
| pcap | syn_flag_number | 0.41 / 0.73 | 0.13 / 0.26 | 3.2 ❌ |
| pcap | rst_flag_number | 0.35 / 0.57 | 0.07 / 0.17 | 5.0 ❌ |
| pcap | ack_flag_number | 0.35 / 0.57 | 0.08 / 0.17 | 4.6 ❌ |
| pcap | TCP | 0.34 / 0.52 | 0.10 / 0.20 | 3.2 ❌ |
| pcap | UDP | 0.12 / 0.18 | 0.07 / 0.11 | 1.7 ⚠️ |
| pcap | DNS | 0.08 / 0.51 | 0.02 / 0.06 | 3.8 ❌ |
| pcap | Telnet | 0.34 / 0.58 | 0.17 / 0.30 | 2.0 ❌ |
| pcap | HTTP | 0.11 / 0.29 | 0.06 / 0.20 | 1.9 ⚠️ |
| pcap | ICMP | 0.36 / 0.59 | 0.06 / 0.13 | 5.7 ❌ |
| pcap | Tot sum | 0.21 / 0.37 | 0.09 / 0.14 | 2.2 ❌ |
| pcap | AVG | 0.20 / 0.37 | 0.09 / 0.13 | 2.2 ❌ |
| pcap | Std | 0.36 / 0.48 | 0.11 / 0.16 | 3.2 ❌ |
| pcap | IAT | 0.57 / 0.83 | 0.16 / 0.13 | 3.6 ❌ |
| pcap | Number | 0.00 / 0.12 | 0.00 / 0.02 | 3.2 ❌ |

## silent+hw8x2 qemu6.2.0 · 27/10 10:51 · arm · 10 hash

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

## silent+hw8x3 qemu6.2.0 · 27/10 11:04 · mips · 10 hash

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

## silent+hw8x1 qemu6.2.0 · 27/10 11:16 · mips · 10 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.05 / 0.09 | 0.48 / 0.96 | 0.1 ✅ |
| strace | Call_sendto | 0.05 / 0.12 | 0.24 / 0.55 | 0.2 ✅ |
| strace | Call_getdents64 | 0.02 / 0.04 | 0.13 / 0.33 | 0.1 ✅ |
| strace | Call_close | 0.05 / 0.11 | 0.43 / 1.27 | 0.1 ✅ |
| strace | Call_open | 0.04 / 0.11 | 0.42 / 1.19 | 0.1 ✅ |
| strace | Call_fcntl | 0.01 / 0.03 | 0.09 / 0.26 | 0.1 ✅ |
| strace | Call_nanosleep | 0.02 / 0.05 | 0.16 / 0.38 | 0.1 ✅ |
| strace | Call_getppid | 0.03 / 0.11 | 0.19 / 0.50 | 0.2 ✅ |
| strace | Call_getpid | 0.03 / 0.11 | 0.20 / 0.50 | 0.2 ✅ |
| strace | Call_fstat | 0.01 / 0.03 | 0.07 / 0.23 | 0.2 ✅ |
| strace | Call_socket | 0.02 / 0.04 | 0.05 / 0.24 | 0.3 ✅ |
| strace | Call_connect | 0.02 / 0.05 | 0.04 / 0.26 | 0.4 ✅ |
| strace | Call_time | 0.00 / 0.02 | 0.09 / 0.24 | 0.0 ✅ |
| strace | Call_rt_sigprocmask | 0.02 / 0.07 | 0.08 / 0.30 | 0.2 ✅ |
| strace | Call_rt_sigaction | 0.01 / 0.04 | 0.07 / 0.28 | 0.1 ✅ |
| sar | cpu-load[0].usr | 0.04 / 0.06 | 0.16 / 0.21 | 0.2 ✅ |
| sar | cpu-load[0].sys | 0.09 / 0.06 | 0.14 / 0.23 | 0.6 ✅ |
| sar | cpu-load[0].idle | 0.07 / 0.06 | 0.19 / 0.21 | 0.4 ✅ |
| sar | queue.ldavg-1 | 0.08 / 0.16 | 0.23 / 0.29 | 0.4 ✅ |
| sar | queue.runq-sz | 0.03 / 0.12 | 0.06 / 0.10 | 0.5 ✅ |
| sar | process-and-context-switch.proc | 0.40 / 0.36 | 0.20 / 0.26 | 2.0 ❌ |
| sar | process-and-context-switch.cswch | 0.34 / 0.31 | 0.23 / 0.44 | 1.4 ⚠️ |
| sar | memory.memused-percent | 0.31 / 0.24 | 0.19 / 0.38 | 1.6 ⚠️ |
| sar | paging.fault | 0.41 / 0.45 | 0.23 / 0.39 | 1.8 ⚠️ |
| sar | network.net-dev[0].rxpck | 0.02 / 0.14 | 0.01 / 0.09 | 2.1 ❌ |
| sar | network.net-dev[0].txpck | 0.02 / 0.14 | 0.01 / 0.09 | 2.1 ❌ |
| sar | network.net-dev[1].rxpck | 0.93 / 0.88 | 0.10 / 0.28 | 9.1 ❌ |
| sar | network.net-dev[1].txpck | 0.33 / 0.38 | 0.20 / 0.37 | 1.7 ⚠️ |
| pcap | Header_Length | 0.32 / 0.65 | 0.12 / 0.33 | 2.7 ❌ |
| pcap | Protocol Type | 0.02 / 0.11 | 0.02 / 0.12 | 1.0 ⚠️ |
| pcap | Time_To_Live | 0.26 / 0.50 | 0.07 / 0.13 | 3.6 ❌ |
| pcap | Rate | 0.61 / nan | 0.16 / inf | 3.9 ❌ |
| pcap | syn_flag_number | 0.42 / 0.74 | 0.13 / 0.26 | 3.3 ❌ |
| pcap | rst_flag_number | 0.35 / 0.57 | 0.07 / 0.17 | 5.0 ❌ |
| pcap | ack_flag_number | 0.35 / 0.57 | 0.08 / 0.17 | 4.6 ❌ |
| pcap | TCP | 0.35 / 0.53 | 0.10 / 0.20 | 3.3 ❌ |
| pcap | UDP | 0.13 / 0.19 | 0.07 / 0.11 | 1.8 ⚠️ |
| pcap | DNS | 0.08 / 0.48 | 0.02 / 0.06 | 3.9 ❌ |
| pcap | Telnet | 0.34 / 0.59 | 0.17 / 0.30 | 2.0 ❌ |
| pcap | HTTP | 0.11 / 0.29 | 0.06 / 0.20 | 1.9 ⚠️ |
| pcap | ICMP | 0.36 / 0.59 | 0.06 / 0.13 | 5.7 ❌ |
| pcap | Tot sum | 0.21 / 0.39 | 0.09 / 0.14 | 2.3 ❌ |
| pcap | AVG | 0.21 / 0.39 | 0.09 / 0.13 | 2.3 ❌ |
| pcap | Std | 0.36 / 0.49 | 0.11 / 0.16 | 3.2 ❌ |
| pcap | IAT | 0.61 / 0.79 | 0.16 / 0.13 | 3.8 ❌ |
| pcap | Number | 0.00 / 0.06 | 0.00 / 0.02 | 2.4 ❌ |

## silent+hw8x2 qemu6.2.0 · 27/10 12:29 · arm · 10 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_readlink | 0.05 / 0.13 | 0.19 / 1.84 | 0.3 ✅ |
| strace | Call_getppid | 0.05 / 0.04 | 0.11 / 2.31 | 0.4 ✅ |
| strace | Call_sendto | 0.20 / 0.43 | 0.18 / 0.66 | 1.1 ⚠️ |
| strace | Call_read | 0.08 / 0.19 | 0.37 / 0.61 | 0.2 ✅ |
| strace | Call_gettimeofday | 0.03 / 0.10 | 0.06 / 0.27 | 0.5 ✅ |
| strace | Call_getdents | 0.02 / 0.03 | 0.11 / 0.27 | 0.2 ✅ |
| strace | Call_nanosleep | 0.01 / 0.06 | 0.04 / 0.17 | 0.4 ✅ |
| strace | Call_recvfrom | 0.08 / 0.65 | 0.02 / 0.15 | 4.2 ❌ |
| strace | Call_rt_sigprocmask | 0.03 / 0.12 | 0.04 / 0.29 | 0.6 ✅ |
| strace | Call_close | 0.01 / 0.10 | 0.24 / 0.75 | 0.0 ✅ |
| strace | Call_lseek | 0.00 / 0.01 | 0.00 / 0.48 | nan |
| strace | Call_open | 0.00 / 0.02 | 0.25 / 0.78 | 0.0 ✅ |
| strace | Call_fcntl64 | 0.09 / 1.08 | 0.02 / 0.16 | 4.3 ❌ |
| strace | Call_rt_sigaction | 0.03 / 0.14 | 0.03 / 0.16 | 0.9 ✅ |
| strace | Call_fstat64 | 0.01 / 0.05 | 0.04 / 0.14 | 0.3 ✅ |
| sar | cpu-load[0].usr | 0.17 / 0.23 | 0.15 / 0.25 | 1.2 ⚠️ |
| sar | cpu-load[0].sys | 0.25 / 0.17 | 0.17 / 0.31 | 1.5 ⚠️ |
| sar | cpu-load[0].idle | 0.28 / 0.17 | 0.18 / 0.29 | 1.6 ⚠️ |
| sar | queue.ldavg-1 | 0.25 / 0.61 | 0.18 / 0.33 | 1.4 ⚠️ |
| sar | queue.runq-sz | 0.05 / 0.17 | 0.12 / 0.19 | 0.4 ✅ |
| sar | process-and-context-switch.proc | 0.27 / 0.38 | 0.18 / 0.37 | 1.5 ⚠️ |
| sar | process-and-context-switch.cswch | 0.24 / 0.26 | 0.20 / 0.37 | 1.2 ⚠️ |
| sar | memory.memused-percent | 0.13 / 0.22 | 0.19 / 0.22 | 0.7 ✅ |
| sar | paging.fault | 0.00 / nan | 0.00 / nan | nan |
| sar | network.net-dev[0].rxpck | 0.05 / 0.05 | 0.01 / 0.02 | 4.9 ❌ |
| sar | network.net-dev[0].txpck | 0.05 / 0.05 | 0.01 / 0.02 | 4.9 ❌ |
| sar | network.net-dev[1].rxpck | 0.55 / 0.40 | 0.08 / 0.46 | 6.8 ❌ |
| sar | network.net-dev[1].txpck | 0.22 / 0.44 | 0.18 / 0.16 | 1.3 ⚠️ |
| pcap | Header_Length | 0.63 / 1.59 | 0.08 / 0.26 | 7.7 ❌ |
| pcap | Protocol Type | 0.06 / 0.21 | 0.04 / 0.16 | 1.5 ⚠️ |
| pcap | Time_To_Live | 0.48 / 0.33 | 0.06 / 0.22 | 7.9 ❌ |
| pcap | Rate | 0.30 / 1.44 | 0.24 / inf | 1.3 ⚠️ |
| pcap | syn_flag_number | 0.58 / 0.81 | 0.06 / 0.13 | 9.5 ❌ |
| pcap | rst_flag_number | 0.56 / 1.79 | 0.04 / 0.16 | 16.0 ❌ |
| pcap | ack_flag_number | 0.82 / 2.90 | 0.08 / 0.27 | 10.7 ❌ |
| pcap | TCP | 0.31 / 0.44 | 0.06 / 0.13 | 5.1 ❌ |
| pcap | UDP | 0.21 / 0.33 | 0.07 / 0.15 | 3.0 ❌ |
| pcap | DNS | 0.02 / 0.09 | 0.01 / 0.05 | 4.1 ❌ |
| pcap | Telnet | 0.16 / 0.19 | 0.12 / 0.24 | 1.3 ⚠️ |
| pcap | HTTP | 0.09 / 0.24 | 0.01 / 0.09 | 7.0 ❌ |
| pcap | ICMP | 0.14 / 0.35 | 0.03 / 0.11 | 4.6 ❌ |
| pcap | Tot sum | 0.30 / 0.29 | 0.08 / 0.16 | 3.8 ❌ |
| pcap | AVG | 0.30 / 0.28 | 0.08 / 0.16 | 3.8 ❌ |
| pcap | Std | 0.31 / 0.42 | 0.08 / 0.21 | 3.8 ❌ |
| pcap | IAT | 0.30 / 0.87 | 0.24 / 0.16 | 1.2 ⚠️ |
| pcap | Number | 0.00 / 0.07 | 0.00 / 0.03 | 3.3 ❌ |

## silent+hw8x3 qemu6.2.0 · 27/10 12:43 · mips · 10 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.16 / 0.27 | 0.48 / 0.96 | 0.3 ✅ |
| strace | Call_sendto | 0.27 / 0.40 | 0.24 / 0.55 | 1.1 ⚠️ |
| strace | Call_getdents64 | 0.11 / 0.25 | 0.13 / 0.33 | 0.9 ✅ |
| strace | Call_close | 0.18 / 0.44 | 0.43 / 1.27 | 0.4 ✅ |
| strace | Call_open | 0.16 / 0.37 | 0.42 / 1.19 | 0.4 ✅ |
| strace | Call_fcntl | 0.02 / 0.05 | 0.09 / 0.26 | 0.3 ✅ |
| strace | Call_nanosleep | 0.05 / 0.09 | 0.16 / 0.38 | 0.3 ✅ |
| strace | Call_getppid | 0.16 / 0.41 | 0.19 / 0.50 | 0.9 ✅ |
| strace | Call_getpid | 0.17 / 0.41 | 0.20 / 0.50 | 0.8 ✅ |
| strace | Call_fstat | 0.06 / 0.21 | 0.07 / 0.23 | 1.0 ✅ |
| strace | Call_socket | 0.09 / 0.17 | 0.05 / 0.24 | 2.0 ❌ |
| strace | Call_connect | 0.09 / 0.16 | 0.04 / 0.26 | 2.1 ❌ |
| strace | Call_time | 0.02 / 0.11 | 0.09 / 0.24 | 0.3 ✅ |
| strace | Call_rt_sigprocmask | 0.11 / 0.32 | 0.08 / 0.30 | 1.3 ⚠️ |
| strace | Call_rt_sigaction | 0.07 / 0.24 | 0.07 / 0.28 | 1.0 ⚠️ |
| sar | cpu-load[0].usr | 0.09 / 0.07 | 0.16 / 0.21 | 0.6 ✅ |
| sar | cpu-load[0].sys | 0.12 / 0.09 | 0.14 / 0.23 | 0.9 ✅ |
| sar | cpu-load[0].idle | 0.10 / 0.04 | 0.19 / 0.21 | 0.5 ✅ |
| sar | queue.ldavg-1 | 0.62 / 0.92 | 0.23 / 0.29 | 2.7 ❌ |
| sar | queue.runq-sz | 0.09 / 0.21 | 0.06 / 0.10 | 1.6 ⚠️ |
| sar | process-and-context-switch.proc | 0.56 / 0.64 | 0.20 / 0.26 | 2.8 ❌ |
| sar | process-and-context-switch.cswch | 0.55 / 0.58 | 0.23 / 0.44 | 2.4 ❌ |
| sar | memory.memused-percent | 0.48 / 0.64 | 0.19 / 0.38 | 2.6 ❌ |
| sar | paging.fault | 0.60 / 0.85 | 0.23 / 0.39 | 2.6 ❌ |
| sar | network.net-dev[0].rxpck | 0.02 / 0.14 | 0.01 / 0.09 | 2.0 ⚠️ |
| sar | network.net-dev[0].txpck | 0.02 / 0.14 | 0.01 / 0.09 | 2.0 ⚠️ |
| sar | network.net-dev[1].rxpck | 0.66 / 0.81 | 0.10 / 0.28 | 6.5 ❌ |
| sar | network.net-dev[1].txpck | 0.58 / 0.82 | 0.20 / 0.37 | 3.0 ❌ |
| pcap | Header_Length | 0.25 / 0.29 | 0.12 / 0.33 | 2.1 ❌ |
| pcap | Protocol Type | 0.02 / 0.14 | 0.02 / 0.12 | 1.1 ⚠️ |
| pcap | Time_To_Live | 0.37 / 0.34 | 0.07 / 0.13 | 5.1 ❌ |
| pcap | Rate | 0.78 / nan | 0.16 / inf | 4.9 ❌ |
| pcap | syn_flag_number | 0.39 / 0.54 | 0.13 / 0.26 | 3.1 ❌ |
| pcap | rst_flag_number | 0.55 / 1.08 | 0.07 / 0.17 | 7.8 ❌ |
| pcap | ack_flag_number | 0.59 / 1.23 | 0.08 / 0.17 | 7.7 ❌ |
| pcap | TCP | 0.19 / 0.38 | 0.10 / 0.20 | 1.9 ⚠️ |
| pcap | UDP | 0.04 / 0.14 | 0.07 / 0.11 | 0.5 ✅ |
| pcap | DNS | 0.17 / 0.87 | 0.02 / 0.06 | 8.1 ❌ |
| pcap | Telnet | 0.24 / 0.44 | 0.17 / 0.30 | 1.4 ⚠️ |
| pcap | HTTP | 0.11 / 0.29 | 0.06 / 0.20 | 1.9 ⚠️ |
| pcap | ICMP | 0.35 / 0.59 | 0.06 / 0.13 | 5.6 ❌ |
| pcap | Tot sum | 0.18 / 0.30 | 0.09 / 0.14 | 1.9 ⚠️ |
| pcap | AVG | 0.17 / 0.29 | 0.09 / 0.13 | 1.9 ⚠️ |
| pcap | Std | 0.20 / 0.26 | 0.11 / 0.16 | 1.7 ⚠️ |
| pcap | IAT | 0.78 / 1.86 | 0.16 / 0.13 | 4.9 ❌ |
| pcap | Number | 0.01 / 0.16 | 0.00 / 0.02 | 6.7 ❌ |

## silent+hw8x1 qemu6.2.0 · 27/10 12:55 · mips · 10 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.15 / 0.27 | 0.48 / 0.96 | 0.3 ✅ |
| strace | Call_sendto | 0.26 / 0.37 | 0.24 / 0.55 | 1.1 ⚠️ |
| strace | Call_getdents64 | 0.11 / 0.25 | 0.13 / 0.33 | 0.8 ✅ |
| strace | Call_close | 0.21 / 0.50 | 0.43 / 1.27 | 0.5 ✅ |
| strace | Call_open | 0.18 / 0.43 | 0.42 / 1.19 | 0.4 ✅ |
| strace | Call_fcntl | 0.03 / 0.07 | 0.09 / 0.26 | 0.3 ✅ |
| strace | Call_nanosleep | 0.05 / 0.10 | 0.16 / 0.38 | 0.3 ✅ |
| strace | Call_getppid | 0.19 / 0.46 | 0.19 / 0.50 | 1.0 ✅ |
| strace | Call_getpid | 0.19 / 0.46 | 0.20 / 0.50 | 0.9 ✅ |
| strace | Call_fstat | 0.07 / 0.21 | 0.07 / 0.23 | 1.1 ⚠️ |
| strace | Call_socket | 0.04 / 0.10 | 0.05 / 0.24 | 0.9 ✅ |
| strace | Call_connect | 0.04 / 0.10 | 0.04 / 0.26 | 0.9 ✅ |
| strace | Call_time | 0.02 / 0.10 | 0.09 / 0.24 | 0.3 ✅ |
| strace | Call_rt_sigprocmask | 0.10 / 0.32 | 0.08 / 0.30 | 1.2 ⚠️ |
| strace | Call_rt_sigaction | 0.07 / 0.24 | 0.07 / 0.28 | 1.0 ✅ |
| sar | cpu-load[0].usr | 0.07 / 0.05 | 0.16 / 0.21 | 0.5 ✅ |
| sar | cpu-load[0].sys | 0.07 / 0.06 | 0.14 / 0.23 | 0.5 ✅ |
| sar | cpu-load[0].idle | 0.07 / 0.03 | 0.19 / 0.21 | 0.4 ✅ |
| sar | queue.ldavg-1 | 0.58 / 0.87 | 0.23 / 0.29 | 2.5 ❌ |
| sar | queue.runq-sz | 0.08 / 0.18 | 0.06 / 0.10 | 1.4 ⚠️ |
| sar | process-and-context-switch.proc | 0.57 / 0.66 | 0.20 / 0.26 | 2.9 ❌ |
| sar | process-and-context-switch.cswch | 0.57 / 0.61 | 0.23 / 0.44 | 2.4 ❌ |
| sar | memory.memused-percent | 0.57 / 0.62 | 0.19 / 0.38 | 3.0 ❌ |
| sar | paging.fault | 0.61 / 0.88 | 0.23 / 0.39 | 2.6 ❌ |
| sar | network.net-dev[0].rxpck | 0.01 / 0.08 | 0.01 / 0.09 | 1.2 ⚠️ |
| sar | network.net-dev[0].txpck | 0.01 / 0.08 | 0.01 / 0.09 | 1.2 ⚠️ |
| sar | network.net-dev[1].rxpck | 0.64 / 0.80 | 0.10 / 0.28 | 6.4 ❌ |
| sar | network.net-dev[1].txpck | 0.60 / 0.83 | 0.20 / 0.37 | 3.0 ❌ |
| pcap | Header_Length | 0.23 / 0.21 | 0.12 / 0.33 | 1.9 ⚠️ |
| pcap | Protocol Type | 0.02 / 0.10 | 0.02 / 0.12 | 1.0 ⚠️ |
| pcap | Time_To_Live | 0.33 / 0.31 | 0.07 / 0.13 | 4.6 ❌ |
| pcap | Rate | 0.76 / nan | 0.16 / inf | 4.8 ❌ |
| pcap | syn_flag_number | 0.41 / 0.58 | 0.13 / 0.26 | 3.3 ❌ |
| pcap | rst_flag_number | 0.56 / 1.14 | 0.07 / 0.17 | 8.0 ❌ |
| pcap | ack_flag_number | 0.60 / 1.26 | 0.08 / 0.17 | 7.9 ❌ |
| pcap | TCP | 0.17 / 0.35 | 0.10 / 0.20 | 1.7 ⚠️ |
| pcap | UDP | 0.03 / 0.13 | 0.07 / 0.11 | 0.5 ✅ |
| pcap | DNS | 0.18 / 0.86 | 0.02 / 0.06 | 8.5 ❌ |
| pcap | Telnet | 0.23 / 0.43 | 0.17 / 0.30 | 1.4 ⚠️ |
| pcap | HTTP | 0.11 / 0.29 | 0.06 / 0.20 | 1.9 ⚠️ |
| pcap | ICMP | 0.35 / 0.59 | 0.06 / 0.13 | 5.6 ❌ |
| pcap | Tot sum | 0.20 / 0.32 | 0.09 / 0.14 | 2.1 ❌ |
| pcap | AVG | 0.20 / 0.31 | 0.09 / 0.13 | 2.1 ❌ |
| pcap | Std | 0.19 / 0.26 | 0.11 / 0.16 | 1.7 ⚠️ |
| pcap | IAT | 0.76 / 1.84 | 0.16 / 0.13 | 4.8 ❌ |
| pcap | Number | 0.01 / 0.21 | 0.00 / 0.02 | 7.1 ❌ |

## silent+hw8x2 qemu6.2.0 · 27/10 13:57 · arm · 10 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_readlink | 0.10 / 0.20 | 0.19 / 1.84 | 0.5 ✅ |
| strace | Call_getppid | 0.03 / 0.05 | 0.11 / 2.31 | 0.3 ✅ |
| strace | Call_sendto | 0.19 / 0.35 | 0.18 / 0.66 | 1.0 ⚠️ |
| strace | Call_read | 0.09 / 0.22 | 0.37 / 0.61 | 0.3 ✅ |
| strace | Call_gettimeofday | 0.04 / 0.15 | 0.06 / 0.27 | 0.7 ✅ |
| strace | Call_getdents | 0.04 / 0.06 | 0.11 / 0.27 | 0.3 ✅ |
| strace | Call_nanosleep | 0.01 / 0.02 | 0.04 / 0.17 | 0.1 ✅ |
| strace | Call_recvfrom | 0.07 / 0.55 | 0.02 / 0.15 | 3.3 ❌ |
| strace | Call_rt_sigprocmask | 0.03 / 0.11 | 0.04 / 0.29 | 0.7 ✅ |
| strace | Call_close | 0.02 / 0.14 | 0.24 / 0.75 | 0.1 ✅ |
| strace | Call_lseek | 0.01 / 0.02 | 0.00 / 0.48 | nan |
| strace | Call_open | 0.01 / 0.04 | 0.25 / 0.78 | 0.0 ✅ |
| strace | Call_fcntl64 | 0.07 / 0.86 | 0.02 / 0.16 | 3.5 ❌ |
| strace | Call_rt_sigaction | 0.02 / 0.10 | 0.03 / 0.16 | 0.7 ✅ |
| strace | Call_fstat64 | 0.00 / 0.02 | 0.04 / 0.14 | 0.1 ✅ |
| sar | cpu-load[0].usr | 0.13 / 0.15 | 0.15 / 0.25 | 0.9 ✅ |
| sar | cpu-load[0].sys | 0.21 / 0.12 | 0.17 / 0.31 | 1.3 ⚠️ |
| sar | cpu-load[0].idle | 0.25 / 0.13 | 0.18 / 0.29 | 1.4 ⚠️ |
| sar | queue.ldavg-1 | 0.24 / 0.39 | 0.18 / 0.33 | 1.3 ⚠️ |
| sar | queue.runq-sz | 0.03 / 0.11 | 0.12 / 0.19 | 0.3 ✅ |
| sar | process-and-context-switch.proc | 0.27 / 0.33 | 0.18 / 0.37 | 1.5 ⚠️ |
| sar | process-and-context-switch.cswch | 0.26 / 0.25 | 0.20 / 0.37 | 1.3 ⚠️ |
| sar | memory.memused-percent | 0.12 / 0.21 | 0.19 / 0.22 | 0.6 ✅ |
| sar | paging.fault | 0.00 / nan | 0.00 / nan | nan |
| sar | network.net-dev[0].rxpck | 0.04 / 0.05 | 0.01 / 0.02 | 3.5 ❌ |
| sar | network.net-dev[0].txpck | 0.04 / 0.05 | 0.01 / 0.02 | 3.5 ❌ |
| sar | network.net-dev[1].rxpck | 0.56 / 0.58 | 0.08 / 0.46 | 6.9 ❌ |
| sar | network.net-dev[1].txpck | 0.22 / 0.42 | 0.18 / 0.16 | 1.2 ⚠️ |
| pcap | Header_Length | 0.47 / 1.51 | 0.08 / 0.26 | 5.7 ❌ |
| pcap | Protocol Type | 0.06 / 0.21 | 0.04 / 0.16 | 1.5 ⚠️ |
| pcap | Time_To_Live | 0.29 / 0.30 | 0.06 / 0.22 | 4.8 ❌ |
| pcap | Rate | 0.51 / 1.55 | 0.24 / inf | 2.1 ❌ |
| pcap | syn_flag_number | 0.29 / 0.44 | 0.06 / 0.13 | 4.7 ❌ |
| pcap | rst_flag_number | 0.29 / 0.56 | 0.04 / 0.16 | 8.3 ❌ |
| pcap | ack_flag_number | 0.49 / 2.00 | 0.08 / 0.27 | 6.4 ❌ |
| pcap | TCP | 0.28 / 0.39 | 0.06 / 0.13 | 4.6 ❌ |
| pcap | UDP | 0.21 / 0.30 | 0.07 / 0.15 | 2.9 ❌ |
| pcap | DNS | 0.02 / 0.07 | 0.01 / 0.05 | 3.2 ❌ |
| pcap | Telnet | 0.16 / 0.19 | 0.12 / 0.24 | 1.3 ⚠️ |
| pcap | HTTP | 0.09 / 0.24 | 0.01 / 0.09 | 7.0 ❌ |
| pcap | ICMP | 0.08 / 0.25 | 0.03 / 0.11 | 2.7 ❌ |
| pcap | Tot sum | 0.22 / 0.28 | 0.08 / 0.16 | 2.8 ❌ |
| pcap | AVG | 0.22 / 0.27 | 0.08 / 0.16 | 2.8 ❌ |
| pcap | Std | 0.25 / 0.36 | 0.08 / 0.21 | 3.1 ❌ |
| pcap | IAT | 0.52 / 0.97 | 0.24 / 0.16 | 2.2 ❌ |
| pcap | Number | 0.01 / 0.08 | 0.00 / 0.03 | 4.0 ❌ |

## silent+hw8x3 qemu6.2.0 · 27/10 14:12 · mips · 10 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.17 / 0.25 | 0.48 / 0.96 | 0.4 ✅ |
| strace | Call_sendto | 0.12 / 0.21 | 0.24 / 0.55 | 0.5 ✅ |
| strace | Call_getdents64 | 0.11 / 0.27 | 0.13 / 0.33 | 0.9 ✅ |
| strace | Call_close | 0.17 / 0.42 | 0.43 / 1.27 | 0.4 ✅ |
| strace | Call_open | 0.16 / 0.37 | 0.42 / 1.19 | 0.4 ✅ |
| strace | Call_fcntl | 0.05 / 0.07 | 0.09 / 0.26 | 0.6 ✅ |
| strace | Call_nanosleep | 0.05 / 0.12 | 0.16 / 0.38 | 0.3 ✅ |
| strace | Call_getppid | 0.17 / 0.45 | 0.19 / 0.50 | 0.9 ✅ |
| strace | Call_getpid | 0.18 / 0.45 | 0.20 / 0.50 | 0.9 ✅ |
| strace | Call_fstat | 0.08 / 0.23 | 0.07 / 0.23 | 1.1 ⚠️ |
| strace | Call_socket | 0.03 / 0.05 | 0.05 / 0.24 | 0.7 ✅ |
| strace | Call_connect | 0.03 / 0.06 | 0.04 / 0.26 | 0.7 ✅ |
| strace | Call_time | 0.04 / 0.12 | 0.09 / 0.24 | 0.4 ✅ |
| strace | Call_rt_sigprocmask | 0.09 / 0.30 | 0.08 / 0.30 | 1.1 ⚠️ |
| strace | Call_rt_sigaction | 0.06 / 0.23 | 0.07 / 0.28 | 0.9 ✅ |
| sar | cpu-load[0].usr | 0.11 / 0.10 | 0.16 / 0.21 | 0.7 ✅ |
| sar | cpu-load[0].sys | 0.16 / 0.12 | 0.14 / 0.23 | 1.1 ⚠️ |
| sar | cpu-load[0].idle | 0.07 / 0.03 | 0.19 / 0.21 | 0.4 ✅ |
| sar | queue.ldavg-1 | 0.56 / 0.76 | 0.23 / 0.29 | 2.5 ❌ |
| sar | queue.runq-sz | 0.11 / 0.24 | 0.06 / 0.10 | 1.9 ⚠️ |
| sar | process-and-context-switch.proc | 0.59 / 0.67 | 0.20 / 0.26 | 3.0 ❌ |
| sar | process-and-context-switch.cswch | 0.60 / 0.61 | 0.23 / 0.44 | 2.6 ❌ |
| sar | memory.memused-percent | 0.52 / 0.64 | 0.19 / 0.38 | 2.8 ❌ |
| sar | paging.fault | 0.63 / 0.89 | 0.23 / 0.39 | 2.7 ❌ |
| sar | network.net-dev[0].rxpck | 0.02 / 0.11 | 0.01 / 0.09 | 1.6 ⚠️ |
| sar | network.net-dev[0].txpck | 0.02 / 0.11 | 0.01 / 0.09 | 1.6 ⚠️ |
| sar | network.net-dev[1].rxpck | 0.93 / 0.88 | 0.10 / 0.28 | 9.2 ❌ |
| sar | network.net-dev[1].txpck | 0.52 / 0.74 | 0.20 / 0.37 | 2.6 ❌ |
| pcap | Header_Length | 0.25 / 0.56 | 0.12 / 0.33 | 2.2 ❌ |
| pcap | Protocol Type | 0.02 / 0.14 | 0.02 / 0.12 | 1.1 ⚠️ |
| pcap | Time_To_Live | 0.20 / 0.40 | 0.07 / 0.13 | 2.8 ❌ |
| pcap | Rate | 0.79 / nan | 0.16 / inf | 5.0 ❌ |
| pcap | syn_flag_number | 0.23 / 0.43 | 0.13 / 0.26 | 1.8 ⚠️ |
| pcap | rst_flag_number | 0.18 / 0.40 | 0.07 / 0.17 | 2.5 ❌ |
| pcap | ack_flag_number | 0.17 / 0.38 | 0.08 / 0.17 | 2.2 ❌ |
| pcap | TCP | 0.15 / 0.32 | 0.10 / 0.20 | 1.5 ⚠️ |
| pcap | UDP | 0.08 / 0.17 | 0.07 / 0.11 | 1.2 ⚠️ |
| pcap | DNS | 0.19 / 0.93 | 0.02 / 0.06 | 9.2 ❌ |
| pcap | Telnet | 0.20 / 0.35 | 0.17 / 0.30 | 1.2 ⚠️ |
| pcap | HTTP | 0.11 / 0.29 | 0.06 / 0.20 | 1.9 ⚠️ |
| pcap | ICMP | 0.35 / 0.58 | 0.06 / 0.13 | 5.5 ❌ |
| pcap | Tot sum | 0.15 / 0.26 | 0.09 / 0.14 | 1.6 ⚠️ |
| pcap | AVG | 0.14 / 0.25 | 0.09 / 0.13 | 1.5 ⚠️ |
| pcap | Std | 0.15 / 0.20 | 0.11 / 0.16 | 1.3 ⚠️ |
| pcap | IAT | 0.80 / 2.02 | 0.16 / 0.13 | 5.0 ❌ |
| pcap | Number | 0.01 / 0.19 | 0.00 / 0.02 | 7.3 ❌ |

## silent+hw8x1 qemu6.2.0 · 27/10 14:23 · mips · 10 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.16 / 0.24 | 0.48 / 0.96 | 0.3 ✅ |
| strace | Call_sendto | 0.11 / 0.17 | 0.24 / 0.55 | 0.5 ✅ |
| strace | Call_getdents64 | 0.11 / 0.25 | 0.13 / 0.33 | 0.9 ✅ |
| strace | Call_close | 0.15 / 0.37 | 0.43 / 1.27 | 0.3 ✅ |
| strace | Call_open | 0.14 / 0.33 | 0.42 / 1.19 | 0.3 ✅ |
| strace | Call_fcntl | 0.04 / 0.06 | 0.09 / 0.26 | 0.4 ✅ |
| strace | Call_nanosleep | 0.05 / 0.12 | 0.16 / 0.38 | 0.3 ✅ |
| strace | Call_getppid | 0.15 / 0.37 | 0.19 / 0.50 | 0.8 ✅ |
| strace | Call_getpid | 0.15 / 0.37 | 0.20 / 0.50 | 0.7 ✅ |
| strace | Call_fstat | 0.07 / 0.21 | 0.07 / 0.23 | 1.0 ⚠️ |
| strace | Call_socket | 0.04 / 0.07 | 0.05 / 0.24 | 0.9 ✅ |
| strace | Call_connect | 0.04 / 0.07 | 0.04 / 0.26 | 0.9 ✅ |
| strace | Call_time | 0.03 / 0.10 | 0.09 / 0.24 | 0.3 ✅ |
| strace | Call_rt_sigprocmask | 0.08 / 0.26 | 0.08 / 0.30 | 0.9 ✅ |
| strace | Call_rt_sigaction | 0.05 / 0.19 | 0.07 / 0.28 | 0.8 ✅ |
| sar | cpu-load[0].usr | 0.06 / 0.09 | 0.16 / 0.21 | 0.4 ✅ |
| sar | cpu-load[0].sys | 0.06 / 0.08 | 0.14 / 0.23 | 0.4 ✅ |
| sar | cpu-load[0].idle | 0.05 / 0.06 | 0.19 / 0.21 | 0.3 ✅ |
| sar | queue.ldavg-1 | 0.50 / 0.69 | 0.23 / 0.29 | 2.2 ❌ |
| sar | queue.runq-sz | 0.06 / 0.17 | 0.06 / 0.10 | 1.0 ⚠️ |
| sar | process-and-context-switch.proc | 0.56 / 0.62 | 0.20 / 0.26 | 2.8 ❌ |
| sar | process-and-context-switch.cswch | 0.57 / 0.57 | 0.23 / 0.44 | 2.5 ❌ |
| sar | memory.memused-percent | 0.48 / 0.59 | 0.19 / 0.38 | 2.6 ❌ |
| sar | paging.fault | 0.60 / 0.81 | 0.23 / 0.39 | 2.5 ❌ |
| sar | network.net-dev[0].rxpck | 0.02 / 0.12 | 0.01 / 0.09 | 1.7 ⚠️ |
| sar | network.net-dev[0].txpck | 0.02 / 0.12 | 0.01 / 0.09 | 1.7 ⚠️ |
| sar | network.net-dev[1].rxpck | 0.93 / 0.88 | 0.10 / 0.28 | 9.2 ❌ |
| sar | network.net-dev[1].txpck | 0.49 / 0.68 | 0.20 / 0.37 | 2.5 ❌ |
| pcap | Header_Length | 0.26 / 0.63 | 0.12 / 0.33 | 2.2 ❌ |
| pcap | Protocol Type | 0.02 / 0.10 | 0.02 / 0.12 | 1.1 ⚠️ |
| pcap | Time_To_Live | 0.20 / 0.39 | 0.07 / 0.13 | 2.8 ❌ |
| pcap | Rate | 0.73 / nan | 0.16 / inf | 4.7 ❌ |
| pcap | syn_flag_number | 0.26 / 0.47 | 0.13 / 0.26 | 2.0 ❌ |
| pcap | rst_flag_number | 0.18 / 0.39 | 0.07 / 0.17 | 2.5 ❌ |
| pcap | ack_flag_number | 0.17 / 0.38 | 0.08 / 0.17 | 2.3 ❌ |
| pcap | TCP | 0.20 / 0.38 | 0.10 / 0.20 | 1.9 ⚠️ |
| pcap | UDP | 0.03 / 0.11 | 0.07 / 0.11 | 0.4 ✅ |
| pcap | DNS | 0.16 / 0.78 | 0.02 / 0.06 | 7.7 ❌ |
| pcap | Telnet | 0.24 / 0.41 | 0.17 / 0.30 | 1.4 ⚠️ |
| pcap | HTTP | 0.11 / 0.29 | 0.06 / 0.20 | 1.9 ⚠️ |
| pcap | ICMP | 0.34 / 0.58 | 0.06 / 0.13 | 5.4 ❌ |
| pcap | Tot sum | 0.15 / 0.28 | 0.09 / 0.14 | 1.6 ⚠️ |
| pcap | AVG | 0.15 / 0.27 | 0.09 / 0.13 | 1.6 ⚠️ |
| pcap | Std | 0.21 / 0.28 | 0.11 / 0.16 | 1.8 ⚠️ |
| pcap | IAT | 0.72 / 1.71 | 0.16 / 0.13 | 4.5 ❌ |
| pcap | Number | 0.01 / 0.16 | 0.00 / 0.02 | 6.1 ❌ |

## silent+hw8x2 qemu6.2.0 · 27/10 15:29 · arm · 10 hash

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

## silent+hw8x3 qemu6.2.0 · 27/10 15:43 · mips · 10 hash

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

## Tóm tắt

Đếm đặc trưng theo lệch / nền: ✅ ≤ 1, ⚠️ 1–2, ❌ > 2 (bỏ đặc trưng không tính được nền). KS-D TB không phụ thuộc nền.

| Nhóm | Chip | strace ✅/⚠️/❌ | sar ✅/⚠️/❌ | pcap ✅/⚠️/❌ | KS-D TB strace / sar / pcap | ❌ |
|---|---|---|---|---|---|---|
| silent+hw8x2 qemu8.2.2 · 27/10 01:22 | arm | 13/1/0 | 8/3/1 | 0/4/14 | 0.017 / 0.145 / 0.295 | net-dev[1].rxpck, Header_Length, Time_To_Live, syn, rst, ack, TCP, UDP, DNS, Telnet, HTTP, ICMP, Tot sum, AVG, Std |
| silent+hw8x3 qemu8.2.2 · 27/10 01:36 | mips | 15/0/0 | 3/3/7 | 1/5/12 | 0.062 / 0.345 / 0.262 | queue.ldavg-1, process-and-context-switch.proc, process-and-context-switch.cswch, memory.memused-percent, paging.fault, net-dev[1].rxpck, net-dev[1].txpck, Header_Length, Time_To_Live, Rate, syn, rst, ack, TCP, DNS, ICMP, Std, IAT, Number |
| hw8x2 qemu8.2.2 · 27/10 01:47 | arm | 13/1/0 | 7/4/1 | 0/5/13 | 0.027 / 0.149 / 0.318 | net-dev[1].rxpck, Header_Length, Time_To_Live, syn, rst, ack, TCP, UDP, Telnet, HTTP, ICMP, Tot sum, AVG, Std |
| silent+hw8x1 qemu8.2.2 · 27/10 02:00 | mips | 15/0/0 | 5/2/6 | 0/3/15 | 0.025 / 0.276 / 0.277 | process-and-context-switch.proc, memory.memused-percent, paging.fault, net-dev[0].rxpck, net-dev[0].txpck, net-dev[1].rxpck, Header_Length, Time_To_Live, Rate, syn, rst, ack, TCP, DNS, Telnet, ICMP, Tot sum, AVG, Std, IAT, Number |
| silent+hw8x2 qemu6.2.0 · 27/10 10:51 | arm | 12/2/0 | 9/2/1 | 0/1/17 | 0.024 / 0.144 / 0.315 | net-dev[1].rxpck, Header_Length, Time_To_Live, Rate, syn, rst, ack, TCP, UDP, DNS, Telnet, HTTP, ICMP, Tot sum, AVG, Std, IAT, Number |
| silent+hw8x3 qemu6.2.0 · 27/10 11:04 | mips | 15/0/0 | 4/2/7 | 1/5/12 | 0.046 / 0.299 / 0.264 | process-and-context-switch.proc, process-and-context-switch.cswch, paging.fault, net-dev[0].rxpck, net-dev[0].txpck, net-dev[1].rxpck, net-dev[1].txpck, Header_Length, Time_To_Live, Rate, syn, rst, ack, TCP, DNS, ICMP, Std, IAT, Number |
| silent+hw8x1 qemu6.2.0 · 27/10 11:16 | mips | 15/0/0 | 5/4/4 | 0/3/15 | 0.026 / 0.236 / 0.284 | process-and-context-switch.proc, net-dev[0].rxpck, net-dev[0].txpck, net-dev[1].rxpck, Header_Length, Time_To_Live, Rate, syn, rst, ack, TCP, DNS, Telnet, ICMP, Tot sum, AVG, Std, IAT, Number |
| silent+hw8x2 qemu6.2.0 · 27/10 12:29 | arm | 11/1/2 | 2/7/3 | 0/4/14 | 0.047 / 0.194 / 0.310 | Call_recvfrom, Call_fcntl64, net-dev[0].rxpck, net-dev[0].txpck, net-dev[1].rxpck, Header_Length, Time_To_Live, syn, rst, ack, TCP, UDP, DNS, HTTP, ICMP, Tot sum, AVG, Std, Number |
| silent+hw8x3 qemu6.2.0 · 27/10 12:43 | mips | 10/3/2 | 3/3/7 | 1/7/10 | 0.116 / 0.346 / 0.300 | Call_socket, Call_connect, queue.ldavg-1, process-and-context-switch.proc, process-and-context-switch.cswch, memory.memused-percent, paging.fault, net-dev[1].rxpck, net-dev[1].txpck, Header_Length, Time_To_Live, Rate, syn, rst, ack, DNS, ICMP, IAT, Number |
| silent+hw8x1 qemu6.2.0 · 27/10 12:55 | mips | 12/3/0 | 3/3/7 | 1/6/11 | 0.113 / 0.342 / 0.297 | queue.ldavg-1, process-and-context-switch.proc, process-and-context-switch.cswch, memory.memused-percent, paging.fault, net-dev[1].rxpck, net-dev[1].txpck, Time_To_Live, Rate, syn, rst, ack, DNS, ICMP, Tot sum, AVG, IAT, Number |
| silent+hw8x2 qemu6.2.0 · 27/10 13:57 | arm | 11/1/2 | 3/6/3 | 0/2/16 | 0.048 / 0.182 / 0.247 | Call_recvfrom, Call_fcntl64, net-dev[0].rxpck, net-dev[0].txpck, net-dev[1].rxpck, Header_Length, Time_To_Live, Rate, syn, rst, ack, TCP, UDP, DNS, HTTP, ICMP, Tot sum, AVG, Std, IAT, Number |
| silent+hw8x3 qemu6.2.0 · 27/10 14:12 | mips | 13/2/0 | 2/4/7 | 0/9/9 | 0.101 / 0.373 / 0.232 | queue.ldavg-1, process-and-context-switch.proc, process-and-context-switch.cswch, memory.memused-percent, paging.fault, net-dev[1].rxpck, net-dev[1].txpck, Header_Length, Time_To_Live, Rate, rst, ack, DNS, ICMP, IAT, Number |
| silent+hw8x1 qemu6.2.0 · 27/10 14:23 | mips | 14/1/0 | 3/3/7 | 1/7/10 | 0.091 / 0.337 / 0.230 | queue.ldavg-1, process-and-context-switch.proc, process-and-context-switch.cswch, memory.memused-percent, paging.fault, net-dev[1].rxpck, net-dev[1].txpck, Header_Length, Time_To_Live, Rate, syn, rst, ack, DNS, ICMP, IAT, Number |
| silent+hw8x2 qemu6.2.0 · 27/10 15:29 | arm | 12/0/2 | 9/2/1 | 2/3/13 | 0.031 / 0.114 / 0.189 | Call_recvfrom, Call_fcntl64, net-dev[1].rxpck, Header_Length, Time_To_Live, syn, rst, ack, TCP, UDP, DNS, HTTP, ICMP, Tot sum, AVG, Std |
| silent+hw8x3 qemu6.2.0 · 27/10 15:43 | mips | 15/0/0 | 5/4/4 | 0/2/16 | 0.018 / 0.244 / 0.248 | memory.memused-percent, net-dev[0].rxpck, net-dev[0].txpck, net-dev[1].rxpck, Header_Length, Time_To_Live, Rate, syn, rst, ack, TCP, UDP, DNS, Telnet, ICMP, Tot sum, AVG, Std, IAT, Number |
