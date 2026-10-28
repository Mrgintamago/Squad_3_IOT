# Phân phối từng đặc trưng: sandbox vs dataset cùng hash (KS-D, W/σ) và nhiễu nền dataset

Mỗi ô: `KS-D / W/σ`. **Nền** = trung vị dataset-vs-dataset (hash khác, cùng tỉ lệ họ). Lệch ≤ nền ≈ khớp.

## silent+resp-4635c3+q62+hw8x2 qemu6.2.0 · 28/10 00:32 · arm · 31 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_readlink | 0.23 / 0.33 | 0.29 / 0.47 | 0.8 ✅ |
| strace | Call_getppid | 0.16 / 0.24 | 0.12 / 0.34 | 1.4 ⚠️ |
| strace | Call_sendto | 0.18 / 0.32 | 0.12 / 0.22 | 1.5 ⚠️ |
| strace | Call_read | 0.29 / 0.38 | 0.25 / 0.37 | 1.1 ⚠️ |
| strace | Call_gettimeofday | 0.05 / 0.11 | 0.06 / 0.24 | 0.8 ✅ |
| strace | Call_close | 0.34 / 1.13 | 0.33 / 1.13 | 1.0 ⚠️ |
| strace | Call_open | 0.33 / 1.10 | 0.34 / 1.13 | 1.0 ✅ |
| strace | Call_getdents | 0.07 / 0.16 | 0.17 / 0.55 | 0.4 ✅ |
| strace | Call_times | 0.06 / 0.15 | 0.00 / 0.04 | 19.2 ❌ |
| strace | Call_nanosleep | 0.06 / 0.13 | 0.11 / 0.38 | 0.5 ✅ |
| strace | Call_lseek | 0.07 / 0.16 | 0.04 / 0.26 | 1.8 ⚠️ |
| strace | Call_recvfrom | 0.01 / 0.13 | 0.01 / 0.05 | 1.8 ⚠️ |
| strace | Call_rt_sigprocmask | 0.02 / 0.06 | 0.02 / 0.09 | 1.2 ⚠️ |
| strace | Call_fcntl64 | 0.02 / 0.15 | 0.04 / 0.24 | 0.4 ✅ |
| strace | Call_rt_sigaction | 0.01 / 0.04 | 0.01 / 0.06 | 1.2 ⚠️ |
| sar | cpu-load[0].usr | 0.10 / 0.11 | 0.06 / 0.06 | 1.6 ⚠️ |
| sar | cpu-load[0].sys | 0.09 / 0.05 | 0.08 / 0.09 | 1.2 ⚠️ |
| sar | cpu-load[0].idle | 0.08 / 0.01 | 0.08 / 0.08 | 1.0 ✅ |
| sar | queue.ldavg-1 | 0.07 / 0.10 | 0.09 / 0.15 | 0.8 ✅ |
| sar | queue.runq-sz | 0.02 / 0.06 | 0.03 / 0.05 | 0.6 ✅ |
| sar | process-and-context-switch.proc | 0.13 / 0.17 | 0.08 / 0.12 | 1.7 ⚠️ |
| sar | process-and-context-switch.cswch | 0.16 / 0.14 | 0.11 / 0.24 | 1.5 ⚠️ |
| sar | memory.memused-percent | 0.05 / 0.05 | 0.12 / 0.16 | 0.4 ✅ |
| sar | paging.fault | 0.00 / nan | 0.00 / nan | nan |
| sar | network.net-dev[0].rxpck | 0.03 / 0.02 | 0.00 / 0.01 | 5.5 ❌ |
| sar | network.net-dev[0].txpck | 0.03 / 0.02 | 0.00 / 0.01 | 5.5 ❌ |
| sar | network.net-dev[1].rxpck | 0.60 / 0.53 | 0.04 / 0.12 | 13.9 ❌ |
| sar | network.net-dev[1].txpck | 0.11 / 0.23 | 0.08 / 0.13 | 1.4 ⚠️ |
| pcap | Header_Length | 0.30 / 1.00 | 0.08 / 0.24 | 3.6 ❌ |
| pcap | Protocol Type | 0.10 / 0.29 | 0.03 / 0.10 | 3.4 ❌ |
| pcap | Time_To_Live | 0.19 / 0.29 | 0.05 / 0.10 | 3.8 ❌ |
| pcap | Rate | 0.18 / nan | 0.11 / nan | 1.6 ⚠️ |
| pcap | syn_flag_number | 0.06 / 0.09 | 0.04 / 0.07 | 1.4 ⚠️ |
| pcap | rst_flag_number | 0.19 / 0.38 | 0.05 / 0.17 | 3.6 ❌ |
| pcap | ack_flag_number | 0.28 / 1.21 | 0.06 / 0.15 | 4.7 ❌ |
| pcap | TCP | 0.30 / 0.47 | 0.04 / 0.11 | 6.8 ❌ |
| pcap | UDP | 0.25 / 0.42 | 0.05 / 0.09 | 5.2 ❌ |
| pcap | DNS | 0.02 / 0.09 | 0.01 / 0.08 | 2.3 ❌ |
| pcap | Telnet | 0.11 / 0.15 | 0.16 / 0.34 | 0.7 ✅ |
| pcap | HTTP | 0.10 / 0.32 | 0.08 / 0.25 | 1.2 ⚠️ |
| pcap | ICMP | 0.04 / 0.14 | 0.05 / 0.13 | 0.9 ✅ |
| pcap | Tot sum | 0.26 / 0.40 | 0.07 / 0.11 | 3.5 ❌ |
| pcap | AVG | 0.26 / 0.40 | 0.07 / 0.11 | 3.5 ❌ |
| pcap | Std | 0.28 / 0.48 | 0.06 / 0.11 | 4.5 ❌ |
| pcap | IAT | 0.19 / 0.64 | 0.12 / 0.12 | 1.6 ⚠️ |
| pcap | Number | 0.00 / 0.01 | 0.00 / 0.01 | 0.4 ✅ |

## silent+resp-443482+q62+hw8x3 qemu6.2.0 · 28/10 01:24 · mips · 37 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.09 / 0.20 | 0.27 / 0.47 | 0.3 ✅ |
| strace | Call_sendto | 0.03 / 0.05 | 0.10 / 0.22 | 0.3 ✅ |
| strace | Call_readlink | 0.03 / 0.06 | 0.17 / 0.32 | 0.2 ✅ |
| strace | Call_close | 0.07 / 0.10 | 0.24 / 0.43 | 0.3 ✅ |
| strace | Call_open | 0.07 / 0.10 | 0.23 / 0.43 | 0.3 ✅ |
| strace | Call_ioctl | 0.01 / 0.01 | 0.20 / 0.60 | 0.1 ✅ |
| strace | Call_time | 0.02 / 0.07 | 0.04 / 0.12 | 0.6 ✅ |
| strace | Call_getpid | 0.06 / 0.12 | 0.10 / 0.37 | 0.6 ✅ |
| strace | Call_getppid | 0.06 / 0.12 | 0.10 / 0.31 | 0.6 ✅ |
| strace | Call_getdents64 | 0.03 / 0.05 | 0.09 / 0.17 | 0.3 ✅ |
| strace | Call_fcntl | 0.01 / 0.03 | 0.03 / 0.13 | 0.5 ✅ |
| strace | Call_nanosleep | 0.02 / 0.05 | 0.07 / 0.19 | 0.3 ✅ |
| strace | Call_fstat | 0.01 / 0.03 | 0.02 / 0.09 | 0.3 ✅ |
| strace | Call_rt_sigprocmask | 0.03 / 0.15 | 0.02 / 0.09 | 1.8 ⚠️ |
| strace | Call_socket | 0.01 / 0.04 | 0.02 / 0.11 | 0.5 ✅ |
| sar | cpu-load[0].usr | 0.08 / 0.11 | 0.06 / 0.13 | 1.5 ⚠️ |
| sar | cpu-load[0].sys | 0.04 / 0.05 | 0.07 / 0.13 | 0.5 ✅ |
| sar | cpu-load[0].idle | 0.04 / 0.05 | 0.08 / 0.12 | 0.5 ✅ |
| sar | queue.ldavg-1 | 0.24 / 0.34 | 0.08 / 0.12 | 3.1 ❌ |
| sar | queue.runq-sz | 0.05 / 0.13 | 0.03 / 0.05 | 1.8 ⚠️ |
| sar | process-and-context-switch.proc | 0.44 / 0.41 | 0.08 / 0.10 | 5.5 ❌ |
| sar | process-and-context-switch.cswch | 0.40 / 0.25 | 0.08 / 0.19 | 5.0 ❌ |
| sar | memory.memused-percent | 0.18 / 0.30 | 0.13 / 0.15 | 1.4 ⚠️ |
| sar | paging.fault | 0.48 / 0.54 | 0.09 / 0.14 | 5.2 ❌ |
| sar | network.net-dev[0].rxpck | 0.02 / 0.12 | 0.01 / 0.06 | 2.4 ❌ |
| sar | network.net-dev[0].txpck | 0.02 / 0.12 | 0.01 / 0.06 | 2.4 ❌ |
| sar | network.net-dev[1].rxpck | 0.78 / 0.80 | 0.06 / 0.16 | 14.0 ❌ |
| sar | network.net-dev[1].txpck | 0.41 / 0.49 | 0.08 / 0.18 | 5.1 ❌ |
| pcap | Header_Length | 0.17 / 0.44 | 0.08 / 0.24 | 2.1 ❌ |
| pcap | Protocol Type | 0.01 / 0.05 | 0.01 / 0.06 | 1.1 ⚠️ |
| pcap | Time_To_Live | 0.14 / 0.30 | 0.03 / 0.07 | 4.1 ❌ |
| pcap | Rate | 0.67 / nan | 0.09 / nan | 7.5 ❌ |
| pcap | syn_flag_number | 0.19 / 0.32 | 0.07 / 0.09 | 2.7 ❌ |
| pcap | rst_flag_number | 0.12 / 0.27 | 0.05 / 0.10 | 2.7 ❌ |
| pcap | ack_flag_number | 0.11 / 0.23 | 0.05 / 0.10 | 2.4 ❌ |
| pcap | TCP | 0.15 / 0.24 | 0.07 / 0.08 | 2.2 ❌ |
| pcap | UDP | 0.12 / 0.13 | 0.06 / 0.10 | 2.1 ❌ |
| pcap | DNS | 0.11 / 0.61 | 0.02 / 0.05 | 6.0 ❌ |
| pcap | Telnet | 0.13 / 0.19 | 0.09 / 0.15 | 1.5 ⚠️ |
| pcap | HTTP | 0.08 / 0.24 | 0.04 / 0.12 | 2.1 ❌ |
| pcap | ICMP | 0.12 / 0.25 | 0.04 / 0.07 | 3.0 ❌ |
| pcap | Tot sum | 0.20 / 0.37 | 0.08 / 0.09 | 2.6 ❌ |
| pcap | AVG | 0.20 / 0.36 | 0.08 / 0.09 | 2.6 ❌ |
| pcap | Std | 0.25 / 0.42 | 0.08 / 0.11 | 3.2 ❌ |
| pcap | IAT | 0.67 / 0.93 | 0.09 / 0.08 | 7.4 ❌ |
| pcap | Number | 0.00 / 0.09 | 0.00 / 0.01 | 8.1 ❌ |

## silent+resp-6049c2+q62+hw8x3 qemu6.2.0 · 28/10 02:03 · mipsel · 31 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.06 / 0.15 | 0.28 / 0.36 | 0.2 ✅ |
| strace | Call_close | 0.04 / 0.06 | 0.26 / 0.33 | 0.1 ✅ |
| strace | Call_getpid | 0.03 / 0.06 | 0.10 / 0.28 | 0.3 ✅ |
| strace | Call_open | 0.04 / 0.05 | 0.26 / 0.33 | 0.1 ✅ |
| strace | Call_sendto | 0.02 / 0.05 | 0.12 / 0.30 | 0.2 ✅ |
| strace | Call_readlink | 0.01 / 0.03 | 0.17 / 0.33 | 0.1 ✅ |
| strace | Call_ioctl | 0.03 / 0.08 | 0.17 / 0.51 | 0.2 ✅ |
| strace | Call_getdents64 | 0.02 / 0.04 | 0.08 / 0.21 | 0.2 ✅ |
| strace | Call_time | 0.01 / 0.08 | 0.03 / 0.15 | 0.3 ✅ |
| strace | Call_getppid | 0.01 / 0.05 | 0.10 / 0.25 | 0.1 ✅ |
| strace | Call_fcntl | 0.02 / 0.10 | 0.03 / 0.16 | 0.7 ✅ |
| strace | Call_nanosleep | 0.01 / 0.05 | 0.06 / 0.18 | 0.2 ✅ |
| strace | Call_fstat | 0.00 / 0.01 | 0.02 / 0.09 | 0.1 ✅ |
| strace | Call_rt_sigprocmask | 0.02 / 0.11 | 0.02 / 0.09 | 1.0 ✅ |
| strace | Call_rt_sigaction | 0.01 / 0.09 | 0.01 / 0.07 | 1.0 ⚠️ |
| sar | cpu-load[0].usr | 0.06 / 0.07 | 0.09 / 0.16 | 0.7 ✅ |
| sar | cpu-load[0].sys | 0.02 / 0.03 | 0.09 / 0.12 | 0.3 ✅ |
| sar | cpu-load[0].idle | 0.03 / 0.02 | 0.13 / 0.15 | 0.2 ✅ |
| sar | queue.ldavg-1 | 0.32 / 0.37 | 0.11 / 0.25 | 2.9 ❌ |
| sar | queue.runq-sz | 0.05 / 0.11 | 0.04 / 0.07 | 1.3 ⚠️ |
| sar | process-and-context-switch.proc | 0.44 / 0.43 | 0.12 / 0.18 | 3.6 ❌ |
| sar | process-and-context-switch.cswch | 0.41 / 0.24 | 0.14 / 0.20 | 3.0 ❌ |
| sar | memory.memused-percent | 0.27 / 0.31 | 0.14 / 0.23 | 1.9 ⚠️ |
| sar | paging.fault | 0.48 / 0.58 | 0.15 / 0.24 | 3.1 ❌ |
| sar | network.net-dev[0].rxpck | 0.00 / 0.06 | 0.01 / 0.07 | 0.7 ✅ |
| sar | network.net-dev[0].txpck | 0.00 / 0.06 | 0.01 / 0.07 | 0.7 ✅ |
| sar | network.net-dev[1].rxpck | 0.76 / 0.72 | 0.07 / 0.16 | 10.8 ❌ |
| sar | network.net-dev[1].txpck | 0.41 / 0.50 | 0.12 / 0.25 | 3.3 ❌ |
| pcap | Header_Length | 0.29 / 0.56 | 0.06 / 0.18 | 5.0 ❌ |
| pcap | Protocol Type | 0.02 / 0.11 | 0.02 / 0.07 | 1.2 ⚠️ |
| pcap | Time_To_Live | 0.15 / 0.33 | 0.05 / 0.07 | 3.3 ❌ |
| pcap | Rate | 0.37 / nan | 0.09 / nan | 4.1 ❌ |
| pcap | syn_flag_number | 0.25 / 0.46 | 0.05 / 0.09 | 4.7 ❌ |
| pcap | rst_flag_number | 0.15 / 0.32 | 0.05 / 0.09 | 3.4 ❌ |
| pcap | ack_flag_number | 0.12 / 0.24 | 0.05 / 0.09 | 2.7 ❌ |
| pcap | TCP | 0.25 / 0.41 | 0.04 / 0.08 | 5.5 ❌ |
| pcap | UDP | 0.18 / 0.22 | 0.03 / 0.06 | 6.2 ❌ |
| pcap | DNS | 0.07 / 0.40 | 0.01 / 0.03 | 6.3 ❌ |
| pcap | Telnet | 0.22 / 0.35 | 0.06 / 0.13 | 3.4 ❌ |
| pcap | HTTP | 0.06 / 0.15 | 0.04 / 0.16 | 1.5 ⚠️ |
| pcap | ICMP | 0.15 / 0.34 | 0.04 / 0.10 | 4.1 ❌ |
| pcap | Tot sum | 0.28 / 0.45 | 0.07 / 0.08 | 4.2 ❌ |
| pcap | AVG | 0.28 / 0.45 | 0.07 / 0.08 | 4.2 ❌ |
| pcap | Std | 0.29 / 0.52 | 0.06 / 0.05 | 5.3 ❌ |
| pcap | IAT | 0.38 / 0.50 | 0.09 / 0.08 | 4.1 ❌ |
| pcap | Number | 0.00 / 0.04 | 0.00 / 0.01 | 4.7 ❌ |

## silent+resp-ba7666+q62+hw8x1 qemu6.2.0 · 28/10 02:42 · x86 · 33 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.05 / 0.09 | 0.30 / 0.49 | 0.2 ✅ |
| strace | Call_close | 0.05 / 0.10 | 0.39 / 0.62 | 0.1 ✅ |
| strace | Call_open | 0.05 / 0.10 | 0.39 / 0.64 | 0.1 ✅ |
| strace | Call_time | 0.01 / 0.05 | 0.06 / 0.22 | 0.2 ✅ |
| strace | Call_sendto | 0.01 / 0.05 | 0.07 / 0.23 | 0.2 ✅ |
| strace | Call_getpid | 0.01 / 0.03 | 0.12 / 0.28 | 0.1 ✅ |
| strace | Call_getppid | 0.01 / 0.03 | 0.12 / 0.40 | 0.1 ✅ |
| strace | Call_getdents64 | 0.00 / 0.01 | 0.08 / 0.26 | 0.0 ✅ |
| strace | Call_fcntl | 0.00 / 0.03 | 0.04 / 0.12 | 0.1 ✅ |
| strace | Call_nanosleep | 0.01 / 0.03 | 0.07 / 0.27 | 0.1 ✅ |
| strace | Call_rt_sigprocmask | 0.01 / 0.05 | 0.03 / 0.10 | 0.3 ✅ |
| strace | Call_fstat | 0.00 / 0.00 | 0.02 / 0.07 | 0.0 ✅ |
| strace | Call_readlink | 0.00 / 0.02 | 0.24 / 0.36 | 0.0 ✅ |
| strace | Call_rt_sigaction | 0.01 / 0.04 | 0.02 / 0.10 | 0.4 ✅ |
| strace | Call_socket | 0.00 / 0.04 | 0.01 / 0.09 | 0.3 ✅ |
| sar | cpu-load[0].usr | 0.10 / 0.08 | 0.12 / 0.14 | 0.9 ✅ |
| sar | cpu-load[0].sys | 0.14 / 0.12 | 0.07 / 0.11 | 2.1 ❌ |
| sar | cpu-load[0].idle | 0.13 / 0.05 | 0.10 / 0.12 | 1.3 ⚠️ |
| sar | queue.ldavg-1 | 0.17 / 0.33 | 0.13 / 0.21 | 1.3 ⚠️ |
| sar | queue.runq-sz | 0.01 / 0.03 | 0.06 / 0.11 | 0.2 ✅ |
| sar | process-and-context-switch.proc | 0.39 / 0.29 | 0.09 / 0.16 | 4.4 ❌ |
| sar | process-and-context-switch.cswch | 0.20 / 0.13 | 0.12 / 0.23 | 1.6 ⚠️ |
| sar | memory.memused-percent | 0.13 / 0.12 | 0.12 / 0.26 | 1.1 ⚠️ |
| sar | paging.fault | 0.41 / 0.32 | 0.13 / 0.15 | 3.1 ❌ |
| sar | network.net-dev[0].rxpck | 0.15 / 0.34 | 0.01 / 0.01 | 17.6 ❌ |
| sar | network.net-dev[0].txpck | 0.15 / 0.34 | 0.01 / 0.01 | 17.6 ❌ |
| sar | network.net-dev[1].rxpck | 0.62 / 0.50 | 0.06 / 0.12 | 10.1 ❌ |
| sar | network.net-dev[1].txpck | 0.20 / 0.23 | 0.11 / 0.24 | 1.9 ⚠️ |
| pcap | Header_Length | 0.23 / 0.58 | 0.10 / 0.33 | 2.2 ❌ |
| pcap | Protocol Type | 0.04 / 0.15 | 0.06 / 0.21 | 0.8 ✅ |
| pcap | Time_To_Live | 0.19 / 0.30 | 0.06 / 0.12 | 3.3 ❌ |
| pcap | Rate | 0.41 / nan | 0.16 / nan | 2.6 ❌ |
| pcap | syn_flag_number | 0.16 / 0.26 | 0.12 / 0.29 | 1.4 ⚠️ |
| pcap | rst_flag_number | 0.10 / 0.20 | 0.07 / 0.15 | 1.3 ⚠️ |
| pcap | ack_flag_number | 0.12 / 0.22 | 0.07 / 0.15 | 1.7 ⚠️ |
| pcap | TCP | 0.16 / 0.22 | 0.13 / 0.26 | 1.2 ⚠️ |
| pcap | UDP | 0.13 / 0.17 | 0.09 / 0.21 | 1.5 ⚠️ |
| pcap | DNS | 0.26 / 3.14 | 0.01 / 0.04 | 43.5 ❌ |
| pcap | Telnet | 0.11 / 0.11 | 0.14 / 0.21 | 0.8 ✅ |
| pcap | HTTP | 0.04 / 0.13 | 0.06 / 0.12 | 0.7 ✅ |
| pcap | ICMP | 0.09 / 0.25 | 0.07 / 0.15 | 1.3 ⚠️ |
| pcap | Tot sum | 0.35 / 0.51 | 0.12 / 0.21 | 2.9 ❌ |
| pcap | AVG | 0.35 / 0.49 | 0.12 / 0.21 | 2.8 ❌ |
| pcap | Std | 0.40 / 0.51 | 0.11 / 0.17 | 3.7 ❌ |
| pcap | IAT | 0.42 / 1.40 | 0.16 / 0.24 | 2.6 ❌ |
| pcap | Number | 0.01 / 0.14 | 0.00 / 0.01 | 8.7 ❌ |

## Tóm tắt

Đếm đặc trưng theo lệch / nền: ✅ ≤ 1, ⚠️ 1–2, ❌ > 2 (bỏ đặc trưng không tính được nền). KS-D TB không phụ thuộc nền.

| Nhóm | Chip | strace ✅/⚠️/❌ | sar ✅/⚠️/❌ | pcap ✅/⚠️/❌ | KS-D TB strace / sar / pcap | ❌ |
|---|---|---|---|---|---|---|
| silent+resp-4635c3+q62+hw8x2 qemu6.2.0 · 28/10 00:32 | arm | 6/8/1 | 4/5/3 | 3/4/11 | 0.126 / 0.113 / 0.173 | Call_times, net-dev[0].rxpck, net-dev[0].txpck, net-dev[1].rxpck, Header_Length, Protocol Type, Time_To_Live, rst, ack, TCP, UDP, DNS, Tot sum, AVG, Std |
| silent+resp-443482+q62+hw8x3 qemu6.2.0 · 28/10 01:24 | mips | 14/1/0 | 2/3/8 | 0/2/16 | 0.038 / 0.243 / 0.191 | queue.ldavg-1, process-and-context-switch.proc, process-and-context-switch.cswch, paging.fault, net-dev[0].rxpck, net-dev[0].txpck, net-dev[1].rxpck, net-dev[1].txpck, Header_Length, Time_To_Live, Rate, syn, rst, ack, TCP, UDP, DNS, HTTP, ICMP, Tot sum, AVG, Std, IAT, Number |
| silent+resp-6049c2+q62+hw8x3 qemu6.2.0 · 28/10 02:03 | mipsel | 14/1/0 | 5/2/6 | 0/2/16 | 0.022 / 0.251 / 0.196 | queue.ldavg-1, process-and-context-switch.proc, process-and-context-switch.cswch, paging.fault, net-dev[1].rxpck, net-dev[1].txpck, Header_Length, Time_To_Live, Rate, syn, rst, ack, TCP, UDP, DNS, Telnet, ICMP, Tot sum, AVG, Std, IAT, Number |
| silent+resp-ba7666+q62+hw8x1 qemu6.2.0 · 28/10 02:42 | x86 | 15/0/0 | 2/5/6 | 3/6/9 | 0.015 / 0.216 / 0.199 | cpu-load[0].sys, process-and-context-switch.proc, paging.fault, net-dev[0].rxpck, net-dev[0].txpck, net-dev[1].rxpck, Header_Length, Time_To_Live, Rate, DNS, Tot sum, AVG, Std, IAT, Number |
