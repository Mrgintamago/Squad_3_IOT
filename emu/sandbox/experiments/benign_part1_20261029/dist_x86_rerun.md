# Phân phối từng đặc trưng: sandbox vs dataset cùng hash (KS-D, W/σ) và nhiễu nền dataset

Mỗi ô: `KS-D / W/σ`. **Nền** = trung vị dataset-vs-dataset (hash khác, cùng tỉ lệ họ). Lệch ≤ nền ≈ khớp.

## silent+resp-ba7666+q62+hw8x1 qemu6.2.0 · 28/10 02:42 · x86 · 10 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.07 / 0.14 | 0.24 / 0.41 | 0.3 ✅ |
| strace | Call_close | 0.06 / 0.12 | 0.16 / 0.28 | 0.4 ✅ |
| strace | Call_open | 0.06 / 0.12 | 0.14 / 0.26 | 0.4 ✅ |
| strace | Call_getpid | 0.02 / 0.04 | 0.07 / 0.23 | 0.2 ✅ |
| strace | Call_getppid | 0.02 / 0.04 | 0.07 / 0.25 | 0.2 ✅ |
| strace | Call_sendto | 0.01 / 0.04 | 0.07 / 0.20 | 0.1 ✅ |
| strace | Call_time | 0.00 / 0.01 | 0.09 / 0.27 | 0.0 ✅ |
| strace | Call_getdents64 | 0.01 / 0.03 | 0.09 / 0.25 | 0.1 ✅ |
| strace | Call_fcntl | 0.00 / 0.02 | 0.04 / 0.09 | 0.0 ✅ |
| strace | Call_nanosleep | 0.00 / 0.01 | 0.08 / 0.18 | 0.0 ✅ |
| strace | Call_fstat | 0.00 / 0.01 | 0.05 / 0.21 | 0.1 ✅ |
| strace | Call_readlink | 0.00 / 0.01 | 0.27 / 0.45 | 0.0 ✅ |
| strace | Call_rt_sigprocmask | 0.00 / 0.00 | 0.05 / 0.17 | 0.0 ✅ |
| strace | Call_rt_sigaction | 0.00 / 0.00 | 0.04 / 0.16 | 0.0 ✅ |
| strace | Call_socket | 0.00 / 0.03 | 0.03 / 0.12 | 0.1 ✅ |
| sar | cpu-load[0].usr | 0.15 / 0.15 | 0.16 / 0.25 | 0.9 ✅ |
| sar | cpu-load[0].sys | 0.21 / 0.22 | 0.18 / 0.26 | 1.2 ⚠️ |
| sar | cpu-load[0].idle | 0.07 / 0.08 | 0.18 / 0.26 | 0.4 ✅ |
| sar | queue.ldavg-1 | 0.35 / 0.70 | 0.25 / 0.45 | 1.4 ⚠️ |
| sar | queue.runq-sz | 0.02 / 0.06 | 0.10 / 0.18 | 0.2 ✅ |
| sar | process-and-context-switch.proc | 0.46 / 0.36 | 0.14 / 0.26 | 3.3 ❌ |
| sar | process-and-context-switch.cswch | 0.24 / 0.24 | 0.20 / 0.24 | 1.2 ⚠️ |
| sar | memory.memused-percent | 0.14 / 0.15 | 0.19 / 0.45 | 0.7 ✅ |
| sar | paging.fault | 0.49 / 0.54 | 0.23 / 0.24 | 2.1 ❌ |
| sar | network.net-dev[0].rxpck | 0.24 / 0.56 | 0.01 / 0.01 | 31.6 ❌ |
| sar | network.net-dev[0].txpck | 0.24 / 0.56 | 0.01 / 0.01 | 31.6 ❌ |
| sar | network.net-dev[1].rxpck | 0.56 / 0.54 | 0.06 / 0.15 | 9.6 ❌ |
| sar | network.net-dev[1].txpck | 0.26 / 0.29 | 0.12 / 0.25 | 2.1 ❌ |
| pcap | Header_Length | 0.26 / 0.50 | 0.12 / 0.25 | 2.1 ❌ |
| pcap | Protocol Type | 0.02 / 0.06 | 0.05 / 0.17 | 0.4 ✅ |
| pcap | Time_To_Live | 0.31 / 0.32 | 0.09 / 0.16 | 3.3 ❌ |
| pcap | Rate | 0.39 / 5.61 | 0.13 / 0.17 | 3.0 ❌ |
| pcap | syn_flag_number | 0.19 / 0.25 | 0.12 / 0.20 | 1.5 ⚠️ |
| pcap | rst_flag_number | 0.19 / 0.33 | 0.06 / 0.09 | 3.3 ❌ |
| pcap | ack_flag_number | 0.24 / 0.40 | 0.06 / 0.09 | 3.9 ❌ |
| pcap | TCP | 0.07 / 0.12 | 0.11 / 0.21 | 0.6 ✅ |
| pcap | UDP | 0.06 / 0.09 | 0.11 / 0.24 | 0.6 ✅ |
| pcap | DNS | 0.39 / 10.27 | 0.01 / 0.04 | 60.9 ❌ |
| pcap | Telnet | 0.25 / 0.51 | 0.19 / 0.33 | 1.3 ⚠️ |
| pcap | HTTP | 0.18 / 0.55 | 0.13 / 0.59 | 1.4 ⚠️ |
| pcap | ICMP | 0.08 / 0.21 | 0.08 / 0.19 | 1.0 ⚠️ |
| pcap | Tot sum | 0.35 / 0.53 | 0.14 / 0.23 | 2.6 ❌ |
| pcap | AVG | 0.35 / 0.52 | 0.14 / 0.23 | 2.6 ❌ |
| pcap | Std | 0.45 / 0.53 | 0.14 / 0.14 | 3.3 ❌ |
| pcap | IAT | 0.41 / 1.28 | 0.13 / 0.25 | 3.1 ❌ |
| pcap | Number | 0.01 / 0.10 | 0.00 / 0.03 | 4.1 ❌ |

## silent+resp-ba7666+q62+hw8x3 qemu6.2.0 · 29/10 11:56 · x86 · 10 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.04 / 0.10 | 0.24 / 0.41 | 0.2 ✅ |
| strace | Call_close | 0.06 / 0.14 | 0.16 / 0.28 | 0.4 ✅ |
| strace | Call_open | 0.06 / 0.14 | 0.14 / 0.26 | 0.4 ✅ |
| strace | Call_getpid | 0.01 / 0.01 | 0.07 / 0.23 | 0.1 ✅ |
| strace | Call_getppid | 0.01 / 0.01 | 0.07 / 0.25 | 0.1 ✅ |
| strace | Call_sendto | 0.01 / 0.02 | 0.07 / 0.20 | 0.1 ✅ |
| strace | Call_time | 0.02 / 0.13 | 0.09 / 0.27 | 0.2 ✅ |
| strace | Call_getdents64 | 0.01 / 0.01 | 0.09 / 0.25 | 0.1 ✅ |
| strace | Call_fcntl | 0.01 / 0.05 | 0.04 / 0.09 | 0.2 ✅ |
| strace | Call_nanosleep | 0.01 / 0.04 | 0.08 / 0.18 | 0.1 ✅ |
| strace | Call_fstat | 0.00 / 0.01 | 0.05 / 0.21 | 0.0 ✅ |
| strace | Call_readlink | 0.00 / 0.03 | 0.27 / 0.45 | 0.0 ✅ |
| strace | Call_rt_sigprocmask | 0.01 / 0.09 | 0.05 / 0.17 | 0.2 ✅ |
| strace | Call_rt_sigaction | 0.01 / 0.09 | 0.04 / 0.16 | 0.2 ✅ |
| strace | Call_socket | 0.01 / 0.09 | 0.03 / 0.12 | 0.2 ✅ |
| sar | cpu-load[0].usr | 0.18 / 0.18 | 0.16 / 0.25 | 1.1 ⚠️ |
| sar | cpu-load[0].sys | 0.28 / 0.31 | 0.18 / 0.26 | 1.6 ⚠️ |
| sar | cpu-load[0].idle | 0.10 / 0.13 | 0.18 / 0.26 | 0.5 ✅ |
| sar | queue.ldavg-1 | 0.44 / 1.05 | 0.25 / 0.45 | 1.8 ⚠️ |
| sar | queue.runq-sz | 0.07 / 0.31 | 0.10 / 0.18 | 0.7 ✅ |
| sar | process-and-context-switch.proc | 0.43 / 0.63 | 0.14 / 0.26 | 3.0 ❌ |
| sar | process-and-context-switch.cswch | 0.38 / 0.40 | 0.20 / 0.24 | 1.9 ⚠️ |
| sar | memory.memused-percent | 0.19 / 0.27 | 0.19 / 0.45 | 1.0 ✅ |
| sar | paging.fault | 0.47 / 0.80 | 0.23 / 0.24 | 2.1 ❌ |
| sar | network.net-dev[0].rxpck | 0.24 / 0.56 | 0.01 / 0.01 | 31.9 ❌ |
| sar | network.net-dev[0].txpck | 0.24 / 0.56 | 0.01 / 0.01 | 31.9 ❌ |
| sar | network.net-dev[1].rxpck | 0.62 / 0.55 | 0.06 / 0.15 | 10.5 ❌ |
| sar | network.net-dev[1].txpck | 0.35 / 0.49 | 0.12 / 0.25 | 2.8 ❌ |
| pcap | Header_Length | 0.24 / 0.42 | 0.12 / 0.25 | 1.9 ⚠️ |
| pcap | Protocol Type | 0.07 / 0.22 | 0.05 / 0.17 | 1.3 ⚠️ |
| pcap | Time_To_Live | 0.25 / 0.32 | 0.09 / 0.16 | 2.6 ❌ |
| pcap | Rate | 0.55 / inf | 0.13 / 0.17 | 4.2 ❌ |
| pcap | syn_flag_number | 0.26 / 0.41 | 0.12 / 0.20 | 2.1 ❌ |
| pcap | rst_flag_number | 0.19 / 0.36 | 0.06 / 0.09 | 3.4 ❌ |
| pcap | ack_flag_number | 0.22 / 0.42 | 0.06 / 0.09 | 3.7 ❌ |
| pcap | TCP | 0.08 / 0.19 | 0.11 / 0.21 | 0.7 ✅ |
| pcap | UDP | 0.10 / 0.25 | 0.11 / 0.24 | 0.9 ✅ |
| pcap | DNS | 0.49 / 13.23 | 0.01 / 0.04 | 75.3 ❌ |
| pcap | Telnet | 0.29 / 0.62 | 0.19 / 0.33 | 1.5 ⚠️ |
| pcap | HTTP | 0.15 / 0.45 | 0.13 / 0.59 | 1.2 ⚠️ |
| pcap | ICMP | 0.08 / 0.18 | 0.08 / 0.19 | 1.0 ⚠️ |
| pcap | Tot sum | 0.30 / 0.45 | 0.14 / 0.23 | 2.2 ❌ |
| pcap | AVG | 0.30 / 0.44 | 0.14 / 0.23 | 2.2 ❌ |
| pcap | Std | 0.36 / 0.35 | 0.14 / 0.14 | 2.7 ❌ |
| pcap | IAT | 0.57 / 1.97 | 0.13 / 0.25 | 4.3 ❌ |
| pcap | Number | 0.01 / 0.18 | 0.00 / 0.03 | 5.5 ❌ |

## silent+resp-ba7666+nb-51d0e4+q62+hw8x3 qemu6.2.0 · 29/10 12:29 · x86 · 10 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.04 / 0.08 | 0.24 / 0.41 | 0.2 ✅ |
| strace | Call_close | 0.05 / 0.11 | 0.16 / 0.28 | 0.3 ✅ |
| strace | Call_open | 0.05 / 0.11 | 0.14 / 0.26 | 0.3 ✅ |
| strace | Call_getpid | 0.01 / 0.01 | 0.07 / 0.23 | 0.1 ✅ |
| strace | Call_getppid | 0.01 / 0.01 | 0.07 / 0.25 | 0.1 ✅ |
| strace | Call_sendto | 0.01 / 0.03 | 0.07 / 0.20 | 0.1 ✅ |
| strace | Call_time | 0.02 / 0.11 | 0.09 / 0.27 | 0.2 ✅ |
| strace | Call_getdents64 | 0.00 / 0.01 | 0.09 / 0.25 | 0.1 ✅ |
| strace | Call_fcntl | 0.01 / 0.04 | 0.04 / 0.09 | 0.1 ✅ |
| strace | Call_nanosleep | 0.01 / 0.03 | 0.08 / 0.18 | 0.1 ✅ |
| strace | Call_fstat | 0.00 / 0.01 | 0.05 / 0.21 | 0.0 ✅ |
| strace | Call_readlink | 0.00 / 0.04 | 0.27 / 0.45 | 0.0 ✅ |
| strace | Call_rt_sigprocmask | 0.01 / 0.07 | 0.05 / 0.17 | 0.2 ✅ |
| strace | Call_rt_sigaction | 0.01 / 0.07 | 0.04 / 0.16 | 0.2 ✅ |
| strace | Call_socket | 0.01 / 0.08 | 0.03 / 0.12 | 0.2 ✅ |
| sar | cpu-load[0].usr | 0.17 / 0.17 | 0.16 / 0.25 | 1.0 ⚠️ |
| sar | cpu-load[0].sys | 0.26 / 0.29 | 0.18 / 0.26 | 1.4 ⚠️ |
| sar | cpu-load[0].idle | 0.10 / 0.14 | 0.18 / 0.26 | 0.5 ✅ |
| sar | queue.ldavg-1 | 0.43 / 0.96 | 0.25 / 0.45 | 1.7 ⚠️ |
| sar | queue.runq-sz | 0.06 / 0.26 | 0.10 / 0.18 | 0.6 ✅ |
| sar | process-and-context-switch.proc | 0.43 / 0.62 | 0.14 / 0.26 | 3.1 ❌ |
| sar | process-and-context-switch.cswch | 0.36 / 0.38 | 0.20 / 0.24 | 1.9 ⚠️ |
| sar | memory.memused-percent | 0.21 / 0.26 | 0.19 / 0.45 | 1.1 ⚠️ |
| sar | paging.fault | 0.47 / 0.75 | 0.23 / 0.24 | 2.0 ❌ |
| sar | network.net-dev[0].rxpck | 0.21 / 0.50 | 0.01 / 0.01 | 28.6 ❌ |
| sar | network.net-dev[0].txpck | 0.21 / 0.50 | 0.01 / 0.01 | 28.6 ❌ |
| sar | network.net-dev[1].rxpck | 0.09 / 1.67 | 0.06 / 0.15 | 1.5 ⚠️ |
| sar | network.net-dev[1].txpck | 0.34 / 0.44 | 0.12 / 0.25 | 2.7 ❌ |
| pcap | Header_Length | 0.63 / 1.41 | 0.12 / 0.25 | 5.1 ❌ |
| pcap | Protocol Type | 0.12 / 0.38 | 0.05 / 0.17 | 2.3 ❌ |
| pcap | Time_To_Live | 0.59 / 0.47 | 0.09 / 0.16 | 6.2 ❌ |
| pcap | Rate | 0.62 / inf | 0.13 / 0.17 | 4.7 ❌ |
| pcap | syn_flag_number | 0.20 / 0.40 | 0.12 / 0.20 | 1.7 ⚠️ |
| pcap | rst_flag_number | 0.12 / 0.26 | 0.06 / 0.09 | 2.1 ❌ |
| pcap | ack_flag_number | 0.07 / 0.23 | 0.06 / 0.09 | 1.1 ⚠️ |
| pcap | TCP | 0.61 / 0.90 | 0.11 / 0.21 | 5.6 ❌ |
| pcap | UDP | 0.46 / 0.66 | 0.11 / 0.24 | 4.3 ❌ |
| pcap | DNS | 0.14 / 2.53 | 0.01 / 0.04 | 21.3 ❌ |
| pcap | Telnet | 0.24 / 0.34 | 0.19 / 0.33 | 1.2 ⚠️ |
| pcap | HTTP | 0.21 / 0.78 | 0.13 / 0.59 | 1.6 ⚠️ |
| pcap | ICMP | 0.23 / 0.45 | 0.08 / 0.19 | 2.9 ❌ |
| pcap | Tot sum | 0.55 / 0.79 | 0.14 / 0.23 | 4.1 ❌ |
| pcap | AVG | 0.55 / 0.79 | 0.14 / 0.23 | 4.1 ❌ |
| pcap | Std | 0.57 / 1.13 | 0.14 / 0.14 | 4.2 ❌ |
| pcap | IAT | 0.63 / 0.52 | 0.13 / 0.25 | 4.7 ❌ |
| pcap | Number | 0.00 / 0.04 | 0.00 / 0.03 | 1.4 ⚠️ |

## silent+resp-ba7666+q62+hw8x1 qemu6.2.0 · 29/10 14:26 · x86 · 10 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.07 / 0.14 | 0.24 / 0.41 | 0.3 ✅ |
| strace | Call_close | 0.06 / 0.10 | 0.16 / 0.28 | 0.4 ✅ |
| strace | Call_open | 0.06 / 0.10 | 0.14 / 0.26 | 0.4 ✅ |
| strace | Call_getpid | 0.08 / 0.22 | 0.07 / 0.23 | 1.2 ⚠️ |
| strace | Call_getppid | 0.08 / 0.21 | 0.07 / 0.25 | 1.1 ⚠️ |
| strace | Call_sendto | 0.01 / 0.02 | 0.07 / 0.20 | 0.1 ✅ |
| strace | Call_time | 0.01 / 0.09 | 0.09 / 0.27 | 0.2 ✅ |
| strace | Call_getdents64 | 0.01 / 0.03 | 0.09 / 0.25 | 0.1 ✅ |
| strace | Call_fcntl | 0.00 / 0.04 | 0.04 / 0.09 | 0.1 ✅ |
| strace | Call_nanosleep | 0.00 / 0.03 | 0.08 / 0.18 | 0.1 ✅ |
| strace | Call_fstat | 0.00 / 0.02 | 0.05 / 0.21 | 0.1 ✅ |
| strace | Call_readlink | 0.00 / 0.02 | 0.27 / 0.45 | 0.0 ✅ |
| strace | Call_rt_sigprocmask | 0.01 / 0.05 | 0.05 / 0.17 | 0.1 ✅ |
| strace | Call_rt_sigaction | 0.01 / 0.05 | 0.04 / 0.16 | 0.1 ✅ |
| strace | Call_socket | 0.01 / 0.07 | 0.03 / 0.12 | 0.2 ✅ |
| sar | cpu-load[0].usr | 0.18 / 0.16 | 0.16 / 0.25 | 1.1 ⚠️ |
| sar | cpu-load[0].sys | 0.26 / 0.27 | 0.18 / 0.26 | 1.5 ⚠️ |
| sar | cpu-load[0].idle | 0.10 / 0.12 | 0.18 / 0.26 | 0.6 ✅ |
| sar | queue.ldavg-1 | 0.40 / 1.02 | 0.25 / 0.45 | 1.6 ⚠️ |
| sar | queue.runq-sz | 0.06 / 0.29 | 0.10 / 0.18 | 0.6 ✅ |
| sar | process-and-context-switch.proc | 0.43 / 0.58 | 0.14 / 0.26 | 3.0 ❌ |
| sar | process-and-context-switch.cswch | 0.34 / 0.33 | 0.20 / 0.24 | 1.8 ⚠️ |
| sar | memory.memused-percent | 0.19 / 0.21 | 0.19 / 0.45 | 1.0 ✅ |
| sar | paging.fault | 0.47 / 0.69 | 0.23 / 0.24 | 2.1 ❌ |
| sar | network.net-dev[0].rxpck | 0.22 / 0.50 | 0.01 / 0.01 | 28.9 ❌ |
| sar | network.net-dev[0].txpck | 0.22 / 0.50 | 0.01 / 0.01 | 28.9 ❌ |
| sar | network.net-dev[1].rxpck | 0.59 / 0.55 | 0.06 / 0.15 | 10.2 ❌ |
| sar | network.net-dev[1].txpck | 0.30 / 0.42 | 0.12 / 0.25 | 2.4 ❌ |
| pcap | Header_Length | 0.28 / 0.51 | 0.12 / 0.25 | 2.2 ❌ |
| pcap | Protocol Type | 0.05 / 0.17 | 0.05 / 0.17 | 1.0 ✅ |
| pcap | Time_To_Live | 0.28 / 0.31 | 0.09 / 0.16 | 3.0 ❌ |
| pcap | Rate | 0.47 / inf | 0.13 / 0.17 | 3.5 ❌ |
| pcap | syn_flag_number | 0.22 / 0.28 | 0.12 / 0.20 | 1.8 ⚠️ |
| pcap | rst_flag_number | 0.24 / 0.40 | 0.06 / 0.09 | 4.2 ❌ |
| pcap | ack_flag_number | 0.28 / 0.45 | 0.06 / 0.09 | 4.6 ❌ |
| pcap | TCP | 0.06 / 0.16 | 0.11 / 0.21 | 0.6 ✅ |
| pcap | UDP | 0.07 / 0.17 | 0.11 / 0.24 | 0.7 ✅ |
| pcap | DNS | 0.38 / 11.36 | 0.01 / 0.04 | 59.3 ❌ |
| pcap | Telnet | 0.32 / 0.69 | 0.19 / 0.33 | 1.7 ⚠️ |
| pcap | HTTP | 0.22 / 0.64 | 0.13 / 0.59 | 1.7 ⚠️ |
| pcap | ICMP | 0.07 / 0.18 | 0.08 / 0.19 | 0.9 ✅ |
| pcap | Tot sum | 0.30 / 0.46 | 0.14 / 0.23 | 2.2 ❌ |
| pcap | AVG | 0.30 / 0.45 | 0.14 / 0.23 | 2.2 ❌ |
| pcap | Std | 0.39 / 0.40 | 0.14 / 0.14 | 2.9 ❌ |
| pcap | IAT | 0.47 / 1.81 | 0.13 / 0.25 | 3.5 ❌ |
| pcap | Number | 0.01 / 0.09 | 0.00 / 0.03 | 5.1 ❌ |

## Tóm tắt

Đếm đặc trưng theo lệch / nền: ✅ ≤ 1, ⚠️ 1–2, ❌ > 2 (bỏ đặc trưng không tính được nền). KS-D TB không phụ thuộc nền.

| Nhóm | Chip | strace ✅/⚠️/❌ | sar ✅/⚠️/❌ | pcap ✅/⚠️/❌ | KS-D TB strace / sar / pcap | ❌ |
|---|---|---|---|---|---|---|
| silent+resp-ba7666+q62+hw8x1 qemu6.2.0 · 28/10 02:42 | x86 | 15/0/0 | 4/3/6 | 3/4/11 | 0.017 / 0.263 / 0.235 | process-and-context-switch.proc, paging.fault, net-dev[0].rxpck, net-dev[0].txpck, net-dev[1].rxpck, net-dev[1].txpck, Header_Length, Time_To_Live, Rate, rst, ack, DNS, Tot sum, AVG, Std, IAT, Number |
| silent+resp-ba7666+q62+hw8x3 qemu6.2.0 · 29/10 11:56 | x86 | 15/0/0 | 3/4/6 | 2/5/11 | 0.017 / 0.306 / 0.250 | process-and-context-switch.proc, paging.fault, net-dev[0].rxpck, net-dev[0].txpck, net-dev[1].rxpck, net-dev[1].txpck, Time_To_Live, Rate, syn, rst, ack, DNS, Tot sum, AVG, Std, IAT, Number |
| silent+resp-ba7666+nb-51d0e4+q62+hw8x3 qemu6.2.0 · 29/10 12:29 | x86 | 15/0/0 | 2/6/5 | 0/5/13 | 0.014 / 0.257 / 0.364 | process-and-context-switch.proc, paging.fault, net-dev[0].rxpck, net-dev[0].txpck, net-dev[1].txpck, Header_Length, Protocol Type, Time_To_Live, Rate, rst, TCP, UDP, DNS, ICMP, Tot sum, AVG, Std, IAT |
| silent+resp-ba7666+q62+hw8x1 qemu6.2.0 · 29/10 14:26 | x86 | 13/2/0 | 3/4/6 | 4/3/11 | 0.028 / 0.289 / 0.246 | process-and-context-switch.proc, paging.fault, net-dev[0].rxpck, net-dev[0].txpck, net-dev[1].rxpck, net-dev[1].txpck, Header_Length, Time_To_Live, Rate, rst, ack, DNS, Tot sum, AVG, Std, IAT, Number |
