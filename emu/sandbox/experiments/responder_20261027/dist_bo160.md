# Phân phối từng đặc trưng: sandbox vs dataset cùng hash (KS-D, W/σ) và nhiễu nền dataset

Mỗi ô: `KS-D / W/σ`. **Nền** = trung vị dataset-vs-dataset (hash khác, cùng tỉ lệ họ). Lệch ≤ nền ≈ khớp.

## silent+resp-4635c3+q62+hw8x2 qemu6.2.0 · 28/10 00:32 · arm · 40 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_readlink | 0.21 / 0.30 | 0.23 / 0.40 | 0.9 ✅ |
| strace | Call_sendto | 0.18 / 0.32 | 0.10 / 0.22 | 1.8 ⚠️ |
| strace | Call_getppid | 0.14 / 0.21 | 0.14 / 0.42 | 1.0 ⚠️ |
| strace | Call_read | 0.27 / 0.36 | 0.23 / 0.47 | 1.2 ⚠️ |
| strace | Call_gettimeofday | 0.05 / 0.10 | 0.05 / 0.20 | 1.0 ⚠️ |
| strace | Call_close | 0.32 / 1.13 | 0.23 / 0.48 | 1.4 ⚠️ |
| strace | Call_getdents | 0.06 / 0.15 | 0.11 / 0.31 | 0.6 ✅ |
| strace | Call_open | 0.32 / 1.10 | 0.20 / 0.40 | 1.6 ⚠️ |
| strace | Call_times | 0.05 / 0.13 | 0.00 / 0.03 | 43.4 ❌ |
| strace | Call_nanosleep | 0.05 / 0.12 | 0.09 / 0.29 | 0.6 ✅ |
| strace | Call_lseek | 0.06 / 0.15 | 0.06 / 0.24 | 1.0 ⚠️ |
| strace | Call_rt_sigprocmask | 0.02 / 0.06 | 0.02 / 0.12 | 1.2 ⚠️ |
| strace | Call_recvfrom | 0.01 / 0.13 | 0.01 / 0.05 | 1.8 ⚠️ |
| strace | Call_fcntl64 | 0.02 / 0.15 | 0.02 / 0.17 | 0.7 ✅ |
| strace | Call_rt_sigaction | 0.01 / 0.05 | 0.02 / 0.14 | 0.6 ✅ |
| sar | cpu-load[0].usr | 0.08 / 0.11 | 0.07 / 0.11 | 1.2 ⚠️ |
| sar | cpu-load[0].sys | 0.07 / 0.05 | 0.08 / 0.11 | 0.9 ✅ |
| sar | cpu-load[0].idle | 0.07 / 0.02 | 0.08 / 0.11 | 0.9 ✅ |
| sar | queue.ldavg-1 | 0.07 / 0.10 | 0.07 / 0.12 | 0.9 ✅ |
| sar | queue.runq-sz | 0.02 / 0.06 | 0.05 / 0.10 | 0.4 ✅ |
| sar | process-and-context-switch.proc | 0.12 / 0.14 | 0.08 / 0.12 | 1.5 ⚠️ |
| sar | process-and-context-switch.cswch | 0.17 / 0.13 | 0.11 / 0.25 | 1.6 ⚠️ |
| sar | memory.memused-percent | 0.07 / 0.05 | 0.09 / 0.14 | 0.9 ✅ |
| sar | paging.fault | 0.00 / nan | 0.00 / nan | nan |
| sar | network.net-dev[0].rxpck | 0.03 / 0.02 | 0.00 / 0.01 | 6.2 ❌ |
| sar | network.net-dev[0].txpck | 0.03 / 0.02 | 0.00 / 0.01 | 6.2 ❌ |
| sar | network.net-dev[1].rxpck | 0.63 / 0.57 | 0.04 / 0.12 | 15.6 ❌ |
| sar | network.net-dev[1].txpck | 0.09 / 0.20 | 0.07 / 0.17 | 1.2 ⚠️ |
| pcap | Header_Length | 0.30 / 0.99 | 0.12 / 0.26 | 2.6 ❌ |
| pcap | Protocol Type | 0.12 / 0.32 | 0.06 / 0.16 | 2.1 ❌ |
| pcap | Time_To_Live | 0.19 / 0.29 | 0.05 / 0.10 | 4.1 ❌ |
| pcap | Rate | 0.19 / nan | 0.12 / nan | 1.5 ⚠️ |
| pcap | syn_flag_number | 0.07 / 0.12 | 0.09 / 0.16 | 0.8 ✅ |
| pcap | rst_flag_number | 0.19 / 0.38 | 0.04 / 0.09 | 4.8 ❌ |
| pcap | ack_flag_number | 0.29 / 1.23 | 0.04 / 0.14 | 6.9 ❌ |
| pcap | TCP | 0.31 / 0.49 | 0.08 / 0.18 | 4.0 ❌ |
| pcap | UDP | 0.27 / 0.44 | 0.08 / 0.18 | 3.4 ❌ |
| pcap | DNS | 0.02 / 0.09 | 0.01 / 0.04 | 2.6 ❌ |
| pcap | Telnet | 0.13 / 0.14 | 0.13 / 0.23 | 0.9 ✅ |
| pcap | HTTP | 0.09 / 0.31 | 0.07 / 0.19 | 1.2 ⚠️ |
| pcap | ICMP | 0.04 / 0.12 | 0.03 / 0.09 | 1.2 ⚠️ |
| pcap | Tot sum | 0.27 / 0.42 | 0.09 / 0.17 | 3.1 ❌ |
| pcap | AVG | 0.27 / 0.42 | 0.09 / 0.17 | 3.1 ❌ |
| pcap | Std | 0.27 / 0.47 | 0.05 / 0.07 | 5.3 ❌ |
| pcap | IAT | 0.19 / 0.74 | 0.12 / 0.16 | 1.5 ⚠️ |
| pcap | Number | 0.00 / 0.00 | 0.00 / 0.02 | 0.2 ✅ |

## silent+resp-443482+q62+hw8x3 qemu6.2.0 · 28/10 01:24 · mips · 40 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.09 / 0.18 | 0.18 / 0.34 | 0.5 ✅ |
| strace | Call_sendto | 0.03 / 0.05 | 0.10 / 0.21 | 0.3 ✅ |
| strace | Call_readlink | 0.02 / 0.06 | 0.15 / 0.32 | 0.2 ✅ |
| strace | Call_close | 0.07 / 0.10 | 0.27 / 0.39 | 0.3 ✅ |
| strace | Call_open | 0.06 / 0.09 | 0.27 / 0.39 | 0.2 ✅ |
| strace | Call_ioctl | 0.01 / 0.01 | 0.14 / 0.48 | 0.1 ✅ |
| strace | Call_time | 0.02 / 0.07 | 0.03 / 0.09 | 0.7 ✅ |
| strace | Call_getpid | 0.06 / 0.12 | 0.09 / 0.32 | 0.6 ✅ |
| strace | Call_getppid | 0.06 / 0.12 | 0.08 / 0.26 | 0.7 ✅ |
| strace | Call_getdents64 | 0.03 / 0.05 | 0.09 / 0.20 | 0.4 ✅ |
| strace | Call_fcntl | 0.01 / 0.03 | 0.03 / 0.13 | 0.4 ✅ |
| strace | Call_nanosleep | 0.02 / 0.05 | 0.07 / 0.22 | 0.3 ✅ |
| strace | Call_fstat | 0.01 / 0.03 | 0.03 / 0.10 | 0.2 ✅ |
| strace | Call_rt_sigprocmask | 0.03 / 0.14 | 0.03 / 0.11 | 1.1 ⚠️ |
| strace | Call_socket | 0.01 / 0.04 | 0.03 / 0.14 | 0.4 ✅ |
| sar | cpu-load[0].usr | 0.08 / 0.11 | 0.06 / 0.09 | 1.5 ⚠️ |
| sar | cpu-load[0].sys | 0.03 / 0.05 | 0.06 / 0.09 | 0.6 ✅ |
| sar | cpu-load[0].idle | 0.04 / 0.05 | 0.06 / 0.09 | 0.6 ✅ |
| sar | queue.ldavg-1 | 0.25 / 0.35 | 0.07 / 0.13 | 3.6 ❌ |
| sar | queue.runq-sz | 0.05 / 0.13 | 0.02 / 0.04 | 2.1 ❌ |
| sar | process-and-context-switch.proc | 0.44 / 0.41 | 0.08 / 0.11 | 5.9 ❌ |
| sar | process-and-context-switch.cswch | 0.38 / 0.25 | 0.08 / 0.24 | 4.8 ❌ |
| sar | memory.memused-percent | 0.18 / 0.28 | 0.09 / 0.14 | 1.9 ⚠️ |
| sar | paging.fault | 0.48 / 0.54 | 0.08 / 0.11 | 5.9 ❌ |
| sar | network.net-dev[0].rxpck | 0.01 / 0.12 | 0.01 / 0.05 | 2.4 ❌ |
| sar | network.net-dev[0].txpck | 0.01 / 0.12 | 0.01 / 0.05 | 2.4 ❌ |
| sar | network.net-dev[1].rxpck | 0.78 / 0.79 | 0.05 / 0.12 | 16.0 ❌ |
| sar | network.net-dev[1].txpck | 0.41 / 0.49 | 0.06 / 0.14 | 7.1 ❌ |
| pcap | Header_Length | 0.18 / 0.43 | 0.07 / 0.16 | 2.6 ❌ |
| pcap | Protocol Type | 0.01 / 0.06 | 0.01 / 0.05 | 1.2 ⚠️ |
| pcap | Time_To_Live | 0.14 / 0.30 | 0.04 / 0.07 | 3.4 ❌ |
| pcap | Rate | 0.67 / nan | 0.10 / nan | 6.6 ❌ |
| pcap | syn_flag_number | 0.19 / 0.32 | 0.08 / 0.11 | 2.3 ❌ |
| pcap | rst_flag_number | 0.12 / 0.25 | 0.05 / 0.13 | 2.2 ❌ |
| pcap | ack_flag_number | 0.10 / 0.21 | 0.05 / 0.12 | 2.0 ❌ |
| pcap | TCP | 0.16 / 0.25 | 0.07 / 0.09 | 2.4 ❌ |
| pcap | UDP | 0.13 / 0.14 | 0.05 / 0.07 | 2.7 ❌ |
| pcap | DNS | 0.11 / 0.59 | 0.01 / 0.04 | 7.5 ❌ |
| pcap | Telnet | 0.15 / 0.20 | 0.09 / 0.19 | 1.8 ⚠️ |
| pcap | HTTP | 0.07 / 0.23 | 0.04 / 0.10 | 2.0 ⚠️ |
| pcap | ICMP | 0.12 / 0.24 | 0.04 / 0.09 | 2.6 ❌ |
| pcap | Tot sum | 0.21 / 0.38 | 0.06 / 0.07 | 3.3 ❌ |
| pcap | AVG | 0.21 / 0.38 | 0.06 / 0.07 | 3.3 ❌ |
| pcap | Std | 0.26 / 0.44 | 0.06 / 0.09 | 4.2 ❌ |
| pcap | IAT | 0.67 / 0.90 | 0.10 / 0.07 | 6.6 ❌ |
| pcap | Number | 0.00 / 0.08 | 0.00 / 0.01 | 10.0 ❌ |

## silent+resp-6049c2+q62+hw8x3 qemu6.2.0 · 28/10 02:03 · mipsel · 40 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.07 / 0.20 | 0.19 / 0.37 | 0.4 ✅ |
| strace | Call_getpid | 0.04 / 0.08 | 0.17 / 0.39 | 0.2 ✅ |
| strace | Call_close | 0.03 / 0.05 | 0.27 / 0.44 | 0.1 ✅ |
| strace | Call_open | 0.03 / 0.04 | 0.26 / 0.46 | 0.1 ✅ |
| strace | Call_sendto | 0.02 / 0.04 | 0.13 / 0.26 | 0.1 ✅ |
| strace | Call_readlink | 0.01 / 0.02 | 0.17 / 0.74 | 0.1 ✅ |
| strace | Call_ioctl | 0.02 / 0.06 | 0.11 / 0.31 | 0.2 ✅ |
| strace | Call_getdents64 | 0.04 / 0.06 | 0.08 / 0.25 | 0.4 ✅ |
| strace | Call_time | 0.01 / 0.07 | 0.04 / 0.09 | 0.2 ✅ |
| strace | Call_fcntl | 0.02 / 0.10 | 0.03 / 0.12 | 0.8 ✅ |
| strace | Call_nanosleep | 0.02 / 0.06 | 0.08 / 0.25 | 0.2 ✅ |
| strace | Call_getppid | 0.01 / 0.05 | 0.17 / 0.38 | 0.0 ✅ |
| strace | Call_fstat | 0.01 / 0.03 | 0.02 / 0.10 | 0.3 ✅ |
| strace | Call_rt_sigprocmask | 0.02 / 0.11 | 0.03 / 0.09 | 0.8 ✅ |
| strace | Call_rt_sigaction | 0.01 / 0.09 | 0.02 / 0.07 | 0.9 ✅ |
| sar | cpu-load[0].usr | 0.08 / 0.09 | 0.08 / 0.15 | 1.0 ⚠️ |
| sar | cpu-load[0].sys | 0.03 / 0.04 | 0.08 / 0.16 | 0.4 ✅ |
| sar | cpu-load[0].idle | 0.05 / 0.04 | 0.09 / 0.16 | 0.5 ✅ |
| sar | queue.ldavg-1 | 0.33 / 0.38 | 0.09 / 0.16 | 3.8 ❌ |
| sar | queue.runq-sz | 0.06 / 0.13 | 0.04 / 0.06 | 1.5 ⚠️ |
| sar | process-and-context-switch.proc | 0.47 / 0.46 | 0.08 / 0.11 | 6.0 ❌ |
| sar | process-and-context-switch.cswch | 0.44 / 0.26 | 0.09 / 0.16 | 4.9 ❌ |
| sar | memory.memused-percent | 0.27 / 0.34 | 0.15 / 0.21 | 1.8 ⚠️ |
| sar | paging.fault | 0.51 / 0.62 | 0.10 / 0.13 | 5.0 ❌ |
| sar | network.net-dev[0].rxpck | 0.01 / 0.08 | 0.00 / 0.05 | 1.5 ⚠️ |
| sar | network.net-dev[0].txpck | 0.01 / 0.08 | 0.00 / 0.05 | 1.5 ⚠️ |
| sar | network.net-dev[1].rxpck | 0.77 / 0.77 | 0.04 / 0.11 | 17.1 ❌ |
| sar | network.net-dev[1].txpck | 0.44 / 0.54 | 0.07 / 0.10 | 6.6 ❌ |
| pcap | Header_Length | 0.27 / 0.56 | 0.06 / 0.23 | 4.7 ❌ |
| pcap | Protocol Type | 0.02 / 0.09 | 0.02 / 0.08 | 1.0 ✅ |
| pcap | Time_To_Live | 0.16 / 0.33 | 0.03 / 0.06 | 5.8 ❌ |
| pcap | Rate | 0.45 / nan | 0.05 / nan | 8.2 ❌ |
| pcap | syn_flag_number | 0.25 / 0.45 | 0.06 / 0.09 | 4.1 ❌ |
| pcap | rst_flag_number | 0.15 / 0.32 | 0.04 / 0.09 | 3.9 ❌ |
| pcap | ack_flag_number | 0.12 / 0.24 | 0.04 / 0.08 | 3.4 ❌ |
| pcap | TCP | 0.23 / 0.39 | 0.05 / 0.09 | 4.8 ❌ |
| pcap | UDP | 0.17 / 0.20 | 0.04 / 0.10 | 4.8 ❌ |
| pcap | DNS | 0.08 / 0.42 | 0.02 / 0.06 | 3.9 ❌ |
| pcap | Telnet | 0.20 / 0.31 | 0.08 / 0.15 | 2.4 ❌ |
| pcap | HTTP | 0.06 / 0.17 | 0.05 / 0.13 | 1.3 ⚠️ |
| pcap | ICMP | 0.14 / 0.33 | 0.03 / 0.09 | 4.5 ❌ |
| pcap | Tot sum | 0.26 / 0.44 | 0.05 / 0.10 | 5.6 ❌ |
| pcap | AVG | 0.26 / 0.44 | 0.05 / 0.09 | 5.6 ❌ |
| pcap | Std | 0.28 / 0.50 | 0.05 / 0.07 | 5.2 ❌ |
| pcap | IAT | 0.45 / 0.59 | 0.05 / 0.12 | 8.5 ❌ |
| pcap | Number | 0.00 / 0.05 | 0.00 / 0.01 | 4.8 ❌ |

## silent+resp-ba7666+q62+hw8x1 qemu6.2.0 · 28/10 02:42 · x86 · 40 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.03 / 0.07 | 0.21 / 0.38 | 0.2 ✅ |
| strace | Call_close | 0.04 / 0.09 | 0.20 / 0.27 | 0.2 ✅ |
| strace | Call_open | 0.04 / 0.09 | 0.21 / 0.26 | 0.2 ✅ |
| strace | Call_time | 0.02 / 0.05 | 0.04 / 0.18 | 0.4 ✅ |
| strace | Call_getpid | 0.00 / 0.01 | 0.11 / 0.33 | 0.0 ✅ |
| strace | Call_sendto | 0.02 / 0.05 | 0.04 / 0.12 | 0.4 ✅ |
| strace | Call_getppid | 0.00 / 0.01 | 0.09 / 0.38 | 0.0 ✅ |
| strace | Call_getdents64 | 0.00 / 0.01 | 0.09 / 0.22 | 0.0 ✅ |
| strace | Call_fcntl | 0.01 / 0.03 | 0.04 / 0.12 | 0.2 ✅ |
| strace | Call_rt_sigprocmask | 0.01 / 0.05 | 0.03 / 0.13 | 0.3 ✅ |
| strace | Call_nanosleep | 0.01 / 0.04 | 0.05 / 0.16 | 0.2 ✅ |
| strace | Call_fstat | 0.00 / 0.00 | 0.03 / 0.12 | 0.0 ✅ |
| strace | Call_rt_sigaction | 0.01 / 0.05 | 0.02 / 0.11 | 0.4 ✅ |
| strace | Call_readlink | 0.00 / 0.02 | 0.21 / 0.44 | 0.0 ✅ |
| strace | Call_socket | 0.01 / 0.04 | 0.01 / 0.07 | 0.5 ✅ |
| sar | cpu-load[0].usr | 0.09 / 0.09 | 0.08 / 0.08 | 1.1 ⚠️ |
| sar | cpu-load[0].sys | 0.14 / 0.13 | 0.09 / 0.14 | 1.5 ⚠️ |
| sar | cpu-load[0].idle | 0.13 / 0.07 | 0.07 / 0.09 | 1.8 ⚠️ |
| sar | queue.ldavg-1 | 0.17 / 0.32 | 0.07 / 0.13 | 2.4 ❌ |
| sar | queue.runq-sz | 0.02 / 0.04 | 0.04 / 0.10 | 0.5 ✅ |
| sar | process-and-context-switch.proc | 0.36 / 0.27 | 0.07 / 0.09 | 5.1 ❌ |
| sar | process-and-context-switch.cswch | 0.18 / 0.12 | 0.10 / 0.26 | 1.8 ⚠️ |
| sar | memory.memused-percent | 0.12 / 0.12 | 0.08 / 0.22 | 1.5 ⚠️ |
| sar | paging.fault | 0.38 / 0.29 | 0.11 / 0.11 | 3.5 ❌ |
| sar | network.net-dev[0].rxpck | 0.13 / 0.31 | 0.00 / 0.00 | 41.5 ❌ |
| sar | network.net-dev[0].txpck | 0.13 / 0.31 | 0.00 / 0.00 | 41.5 ❌ |
| sar | network.net-dev[1].rxpck | 0.62 / 0.51 | 0.03 / 0.11 | 17.8 ❌ |
| sar | network.net-dev[1].txpck | 0.18 / 0.21 | 0.06 / 0.17 | 2.8 ❌ |
| pcap | Header_Length | 0.24 / 0.62 | 0.11 / 0.25 | 2.1 ❌ |
| pcap | Protocol Type | 0.05 / 0.16 | 0.03 / 0.10 | 1.7 ⚠️ |
| pcap | Time_To_Live | 0.21 / 0.29 | 0.06 / 0.12 | 3.3 ❌ |
| pcap | Rate | 0.38 / nan | 0.15 / nan | 2.5 ❌ |
| pcap | syn_flag_number | 0.14 / 0.24 | 0.16 / 0.23 | 0.9 ✅ |
| pcap | rst_flag_number | 0.09 / 0.21 | 0.08 / 0.17 | 1.1 ⚠️ |
| pcap | ack_flag_number | 0.15 / 0.27 | 0.08 / 0.16 | 1.9 ⚠️ |
| pcap | TCP | 0.17 / 0.26 | 0.14 / 0.18 | 1.2 ⚠️ |
| pcap | UDP | 0.15 / 0.21 | 0.08 / 0.12 | 1.8 ⚠️ |
| pcap | DNS | 0.25 / 2.72 | 0.01 / 0.04 | 32.4 ❌ |
| pcap | Telnet | 0.12 / 0.12 | 0.14 / 0.27 | 0.9 ✅ |
| pcap | HTTP | 0.07 / 0.21 | 0.05 / 0.14 | 1.3 ⚠️ |
| pcap | ICMP | 0.08 / 0.23 | 0.07 / 0.13 | 1.2 ⚠️ |
| pcap | Tot sum | 0.36 / 0.53 | 0.14 / 0.13 | 2.6 ❌ |
| pcap | AVG | 0.36 / 0.52 | 0.14 / 0.13 | 2.5 ❌ |
| pcap | Std | 0.41 / 0.54 | 0.14 / 0.18 | 2.9 ❌ |
| pcap | IAT | 0.39 / 1.37 | 0.15 / 0.12 | 2.5 ❌ |
| pcap | Number | 0.01 / 0.11 | 0.00 / 0.01 | 8.6 ❌ |

## Tóm tắt

Đếm đặc trưng theo lệch / nền: ✅ ≤ 1, ⚠️ 1–2, ❌ > 2 (bỏ đặc trưng không tính được nền). KS-D TB không phụ thuộc nền.

| Nhóm | Chip | strace ✅/⚠️/❌ | sar ✅/⚠️/❌ | pcap ✅/⚠️/❌ | KS-D TB strace / sar / pcap | ❌ |
|---|---|---|---|---|---|---|
| silent+resp-4635c3+q62+hw8x2 qemu6.2.0 · 28/10 00:32 | arm | 5/9/1 | 5/4/3 | 3/4/11 | 0.119 / 0.112 / 0.178 | Call_times, net-dev[0].rxpck, net-dev[0].txpck, net-dev[1].rxpck, Header_Length, Protocol Type, Time_To_Live, rst, ack, TCP, UDP, DNS, Tot sum, AVG, Std |
| silent+resp-443482+q62+hw8x3 qemu6.2.0 · 28/10 01:24 | mips | 14/1/0 | 2/2/9 | 0/3/15 | 0.035 / 0.243 / 0.194 | queue.ldavg-1, queue.runq-sz, process-and-context-switch.proc, process-and-context-switch.cswch, paging.fault, net-dev[0].rxpck, net-dev[0].txpck, net-dev[1].rxpck, net-dev[1].txpck, Header_Length, Time_To_Live, Rate, syn, rst, ack, TCP, UDP, DNS, ICMP, Tot sum, AVG, Std, IAT, Number |
| silent+resp-6049c2+q62+hw8x3 qemu6.2.0 · 28/10 02:03 | mipsel | 15/0/0 | 2/5/6 | 1/1/16 | 0.024 / 0.265 / 0.198 | queue.ldavg-1, process-and-context-switch.proc, process-and-context-switch.cswch, paging.fault, net-dev[1].rxpck, net-dev[1].txpck, Header_Length, Time_To_Live, Rate, syn, rst, ack, TCP, UDP, DNS, Telnet, ICMP, Tot sum, AVG, Std, IAT, Number |
| silent+resp-ba7666+q62+hw8x1 qemu6.2.0 · 28/10 02:42 | x86 | 15/0/0 | 1/5/7 | 2/7/9 | 0.013 / 0.205 / 0.202 | queue.ldavg-1, process-and-context-switch.proc, paging.fault, net-dev[0].rxpck, net-dev[0].txpck, net-dev[1].rxpck, net-dev[1].txpck, Header_Length, Time_To_Live, Rate, DNS, Tot sum, AVG, Std, IAT, Number |
