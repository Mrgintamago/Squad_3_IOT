# Phân phối từng đặc trưng: sandbox vs dataset cùng hash (KS-D, W/σ) và nhiễu nền dataset

Mỗi ô: `KS-D / W/σ`. **Nền** = trung vị dataset-vs-dataset (hash khác, cùng tỉ lệ họ). Lệch ≤ nền ≈ khớp.

## silent+resp-4635c3+hx-e83ac9+q62+hw8x2 qemu6.2.0 · 28/10 20:09 · arm · 31 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_readlink | 0.07 / 0.09 | 0.29 / 0.47 | 0.2 ✅ |
| strace | Call_getppid | 0.05 / 0.09 | 0.12 / 0.34 | 0.4 ✅ |
| strace | Call_sendto | 0.09 / 0.19 | 0.12 / 0.22 | 0.8 ✅ |
| strace | Call_read | 0.04 / 0.05 | 0.25 / 0.37 | 0.2 ✅ |
| strace | Call_gettimeofday | 0.02 / 0.07 | 0.06 / 0.24 | 0.4 ✅ |
| strace | Call_close | 0.03 / 0.06 | 0.33 / 1.13 | 0.1 ✅ |
| strace | Call_open | 0.03 / 0.06 | 0.34 / 1.13 | 0.1 ✅ |
| strace | Call_getdents | 0.03 / 0.04 | 0.17 / 0.55 | 0.2 ✅ |
| strace | Call_times | 0.02 / 0.03 | 0.00 / 0.04 | 7.0 ❌ |
| strace | Call_nanosleep | 0.02 / 0.06 | 0.11 / 0.38 | 0.2 ✅ |
| strace | Call_lseek | 0.02 / 0.05 | 0.04 / 0.26 | 0.6 ✅ |
| strace | Call_recvfrom | 0.03 / 0.24 | 0.01 / 0.05 | 3.6 ❌ |
| strace | Call_rt_sigprocmask | 0.01 / 0.04 | 0.02 / 0.09 | 0.7 ✅ |
| strace | Call_fcntl64 | 0.03 / 0.32 | 0.04 / 0.24 | 0.8 ✅ |
| strace | Call_rt_sigaction | 0.01 / 0.07 | 0.01 / 0.06 | 1.2 ⚠️ |
| sar | cpu-load[0].usr | 0.10 / 0.11 | 0.06 / 0.06 | 1.6 ⚠️ |
| sar | cpu-load[0].sys | 0.09 / 0.05 | 0.08 / 0.09 | 1.2 ⚠️ |
| sar | cpu-load[0].idle | 0.06 / 0.02 | 0.08 / 0.08 | 0.7 ✅ |
| sar | queue.ldavg-1 | 0.08 / 0.18 | 0.09 / 0.15 | 0.9 ✅ |
| sar | queue.runq-sz | 0.02 / 0.06 | 0.03 / 0.05 | 0.7 ✅ |
| sar | process-and-context-switch.proc | 0.18 / 0.21 | 0.08 / 0.12 | 2.3 ❌ |
| sar | process-and-context-switch.cswch | 0.16 / 0.16 | 0.11 / 0.24 | 1.5 ⚠️ |
| sar | memory.memused-percent | 0.08 / 0.15 | 0.12 / 0.16 | 0.7 ✅ |
| sar | paging.fault | 0.00 / nan | 0.00 / nan | nan |
| sar | network.net-dev[0].rxpck | 0.02 / 0.03 | 0.00 / 0.01 | 5.0 ❌ |
| sar | network.net-dev[0].txpck | 0.02 / 0.03 | 0.00 / 0.01 | 5.0 ❌ |
| sar | network.net-dev[1].rxpck | 0.46 / 0.81 | 0.04 / 0.12 | 10.6 ❌ |
| sar | network.net-dev[1].txpck | 0.13 / 0.35 | 0.08 / 0.13 | 1.7 ⚠️ |
| pcap | Header_Length | 0.35 / 0.82 | 0.08 / 0.24 | 4.3 ❌ |
| pcap | Protocol Type | 0.11 / 0.34 | 0.03 / 0.10 | 4.0 ❌ |
| pcap | Time_To_Live | 0.31 / 0.31 | 0.05 / 0.10 | 6.3 ❌ |
| pcap | Rate | 0.32 / nan | 0.11 / nan | 2.9 ❌ |
| pcap | syn_flag_number | 0.25 / 0.43 | 0.04 / 0.07 | 5.6 ❌ |
| pcap | rst_flag_number | 0.41 / 1.99 | 0.05 / 0.17 | 7.9 ❌ |
| pcap | ack_flag_number | 0.46 / 1.92 | 0.06 / 0.15 | 7.6 ❌ |
| pcap | TCP | 0.34 / 0.56 | 0.04 / 0.11 | 7.6 ❌ |
| pcap | UDP | 0.27 / 0.48 | 0.05 / 0.09 | 5.7 ❌ |
| pcap | DNS | 0.03 / 0.09 | 0.01 / 0.08 | 2.5 ❌ |
| pcap | Telnet | 0.18 / 0.28 | 0.16 / 0.34 | 1.1 ⚠️ |
| pcap | HTTP | 0.08 / 0.11 | 0.08 / 0.25 | 1.0 ✅ |
| pcap | ICMP | 0.10 / 0.25 | 0.05 / 0.13 | 2.2 ❌ |
| pcap | Tot sum | 0.31 / 0.47 | 0.07 / 0.11 | 4.3 ❌ |
| pcap | AVG | 0.31 / 0.47 | 0.07 / 0.11 | 4.2 ❌ |
| pcap | Std | 0.34 / 0.51 | 0.06 / 0.11 | 5.4 ❌ |
| pcap | IAT | 0.32 / 0.46 | 0.12 / 0.12 | 2.8 ❌ |
| pcap | Number | 0.00 / 0.01 | 0.00 / 0.01 | 0.9 ✅ |

## silent+resp-443482+hx-9eb7bc+q62+hw8x3 qemu6.2.0 · 28/10 21:02 · mips · 37 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.11 / 0.21 | 0.27 / 0.47 | 0.4 ✅ |
| strace | Call_sendto | 0.07 / 0.16 | 0.10 / 0.22 | 0.8 ✅ |
| strace | Call_readlink | 0.05 / 0.13 | 0.17 / 0.32 | 0.3 ✅ |
| strace | Call_close | 0.08 / 0.16 | 0.24 / 0.43 | 0.3 ✅ |
| strace | Call_open | 0.08 / 0.15 | 0.23 / 0.43 | 0.3 ✅ |
| strace | Call_ioctl | 0.04 / 0.09 | 0.20 / 0.60 | 0.2 ✅ |
| strace | Call_time | 0.02 / 0.08 | 0.04 / 0.12 | 0.4 ✅ |
| strace | Call_getpid | 0.04 / 0.07 | 0.10 / 0.37 | 0.4 ✅ |
| strace | Call_getppid | 0.04 / 0.07 | 0.10 / 0.31 | 0.4 ✅ |
| strace | Call_getdents64 | 0.04 / 0.08 | 0.09 / 0.17 | 0.4 ✅ |
| strace | Call_fcntl | 0.01 / 0.02 | 0.03 / 0.13 | 0.2 ✅ |
| strace | Call_nanosleep | 0.02 / 0.05 | 0.07 / 0.19 | 0.2 ✅ |
| strace | Call_fstat | 0.01 / 0.03 | 0.02 / 0.09 | 0.5 ✅ |
| strace | Call_rt_sigprocmask | 0.04 / 0.20 | 0.02 / 0.09 | 2.2 ❌ |
| strace | Call_socket | 0.01 / 0.03 | 0.02 / 0.11 | 0.4 ✅ |
| sar | cpu-load[0].usr | 0.12 / 0.14 | 0.06 / 0.13 | 2.1 ❌ |
| sar | cpu-load[0].sys | 0.11 / 0.17 | 0.07 / 0.13 | 1.5 ⚠️ |
| sar | cpu-load[0].idle | 0.11 / 0.14 | 0.08 / 0.12 | 1.4 ⚠️ |
| sar | queue.ldavg-1 | 0.45 / 0.71 | 0.08 / 0.12 | 5.7 ❌ |
| sar | queue.runq-sz | 0.10 / 0.20 | 0.03 / 0.05 | 3.5 ❌ |
| sar | process-and-context-switch.proc | 0.42 / 0.57 | 0.08 / 0.10 | 5.2 ❌ |
| sar | process-and-context-switch.cswch | 0.47 / 0.33 | 0.08 / 0.19 | 5.9 ❌ |
| sar | memory.memused-percent | 0.22 / 0.38 | 0.13 / 0.15 | 1.7 ⚠️ |
| sar | paging.fault | 0.47 / 0.77 | 0.09 / 0.14 | 5.2 ❌ |
| sar | network.net-dev[0].rxpck | 0.02 / 0.12 | 0.01 / 0.06 | 2.4 ❌ |
| sar | network.net-dev[0].txpck | 0.02 / 0.12 | 0.01 / 0.06 | 2.4 ❌ |
| sar | network.net-dev[1].rxpck | 0.48 / 0.73 | 0.06 / 0.16 | 8.7 ❌ |
| sar | network.net-dev[1].txpck | 0.37 / 0.72 | 0.08 / 0.18 | 4.6 ❌ |
| pcap | Header_Length | 0.41 / 0.39 | 0.08 / 0.24 | 5.0 ❌ |
| pcap | Protocol Type | 0.05 / 0.22 | 0.01 / 0.06 | 3.6 ❌ |
| pcap | Time_To_Live | 0.57 / 0.45 | 0.03 / 0.07 | 17.0 ❌ |
| pcap | Rate | 0.38 / nan | 0.09 / nan | 4.3 ❌ |
| pcap | syn_flag_number | 0.37 / 0.60 | 0.07 / 0.09 | 5.3 ❌ |
| pcap | rst_flag_number | 0.57 / 1.90 | 0.05 / 0.10 | 12.6 ❌ |
| pcap | ack_flag_number | 0.58 / 1.94 | 0.05 / 0.10 | 12.5 ❌ |
| pcap | TCP | 0.41 / 0.60 | 0.07 / 0.08 | 6.0 ❌ |
| pcap | UDP | 0.28 / 0.40 | 0.06 / 0.10 | 5.1 ❌ |
| pcap | DNS | 0.03 / 0.10 | 0.02 / 0.05 | 1.7 ⚠️ |
| pcap | Telnet | 0.22 / 0.26 | 0.09 / 0.15 | 2.4 ❌ |
| pcap | HTTP | 0.08 / 0.24 | 0.04 / 0.12 | 2.1 ❌ |
| pcap | ICMP | 0.20 / 0.43 | 0.04 / 0.07 | 5.1 ❌ |
| pcap | Tot sum | 0.35 / 0.55 | 0.08 / 0.09 | 4.6 ❌ |
| pcap | AVG | 0.35 / 0.54 | 0.08 / 0.09 | 4.6 ❌ |
| pcap | Std | 0.36 / 0.68 | 0.08 / 0.11 | 4.7 ❌ |
| pcap | IAT | 0.39 / 0.23 | 0.09 / 0.08 | 4.3 ❌ |
| pcap | Number | 0.00 / 0.01 | 0.00 / 0.01 | 1.1 ⚠️ |

## silent+resp-6049c2+hx-81e7e8+q62+hw8x3 qemu6.2.0 · 28/10 21:44 · mipsel · 31 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.09 / 0.18 | 0.28 / 0.36 | 0.3 ✅ |
| strace | Call_close | 0.13 / 0.14 | 0.26 / 0.33 | 0.5 ✅ |
| strace | Call_getpid | 0.09 / 0.22 | 0.10 / 0.28 | 0.9 ✅ |
| strace | Call_open | 0.13 / 0.13 | 0.26 / 0.33 | 0.5 ✅ |
| strace | Call_sendto | 0.03 / 0.08 | 0.12 / 0.30 | 0.2 ✅ |
| strace | Call_readlink | 0.05 / 0.17 | 0.17 / 0.33 | 0.3 ✅ |
| strace | Call_ioctl | 0.12 / 0.30 | 0.17 / 0.51 | 0.7 ✅ |
| strace | Call_getdents64 | 0.03 / 0.05 | 0.08 / 0.21 | 0.4 ✅ |
| strace | Call_time | 0.00 / 0.03 | 0.03 / 0.15 | 0.1 ✅ |
| strace | Call_getppid | 0.01 / 0.05 | 0.10 / 0.25 | 0.1 ✅ |
| strace | Call_fcntl | 0.02 / 0.08 | 0.03 / 0.16 | 0.5 ✅ |
| strace | Call_nanosleep | 0.01 / 0.05 | 0.06 / 0.18 | 0.2 ✅ |
| strace | Call_fstat | 0.00 / 0.02 | 0.02 / 0.09 | 0.2 ✅ |
| strace | Call_rt_sigprocmask | 0.01 / 0.07 | 0.02 / 0.09 | 0.5 ✅ |
| strace | Call_rt_sigaction | 0.01 / 0.06 | 0.01 / 0.07 | 0.6 ✅ |
| sar | cpu-load[0].usr | 0.08 / 0.13 | 0.09 / 0.16 | 0.8 ✅ |
| sar | cpu-load[0].sys | 0.08 / 0.11 | 0.09 / 0.12 | 0.9 ✅ |
| sar | cpu-load[0].idle | 0.08 / 0.12 | 0.13 / 0.15 | 0.6 ✅ |
| sar | queue.ldavg-1 | 0.41 / 0.50 | 0.11 / 0.25 | 3.7 ❌ |
| sar | queue.runq-sz | 0.06 / 0.12 | 0.04 / 0.07 | 1.4 ⚠️ |
| sar | process-and-context-switch.proc | 0.39 / 0.48 | 0.12 / 0.18 | 3.2 ❌ |
| sar | process-and-context-switch.cswch | 0.37 / 0.26 | 0.14 / 0.20 | 2.6 ❌ |
| sar | memory.memused-percent | 0.19 / 0.31 | 0.14 / 0.23 | 1.3 ⚠️ |
| sar | paging.fault | 0.43 / 0.67 | 0.15 / 0.24 | 2.8 ❌ |
| sar | network.net-dev[0].rxpck | 0.00 / 0.06 | 0.01 / 0.07 | 0.7 ✅ |
| sar | network.net-dev[0].txpck | 0.00 / 0.06 | 0.01 / 0.07 | 0.7 ✅ |
| sar | network.net-dev[1].rxpck | 0.47 / 0.56 | 0.07 / 0.16 | 6.7 ❌ |
| sar | network.net-dev[1].txpck | 0.25 / 0.70 | 0.12 / 0.25 | 2.0 ❌ |
| pcap | Header_Length | 0.42 / 0.65 | 0.06 / 0.18 | 7.3 ❌ |
| pcap | Protocol Type | 0.05 / 0.23 | 0.02 / 0.07 | 2.7 ❌ |
| pcap | Time_To_Live | 0.51 / 0.43 | 0.05 / 0.07 | 11.0 ❌ |
| pcap | Rate | 0.36 / nan | 0.09 / nan | 3.9 ❌ |
| pcap | syn_flag_number | 0.21 / 0.39 | 0.05 / 0.09 | 3.9 ❌ |
| pcap | rst_flag_number | 0.44 / 1.20 | 0.05 / 0.09 | 9.7 ❌ |
| pcap | ack_flag_number | 0.44 / 1.27 | 0.05 / 0.09 | 9.7 ❌ |
| pcap | TCP | 0.42 / 0.63 | 0.04 / 0.08 | 9.4 ❌ |
| pcap | UDP | 0.28 / 0.41 | 0.03 / 0.06 | 9.4 ❌ |
| pcap | DNS | 0.02 / 0.07 | 0.01 / 0.03 | 2.1 ❌ |
| pcap | Telnet | 0.26 / 0.53 | 0.06 / 0.13 | 4.0 ❌ |
| pcap | HTTP | 0.06 / 0.16 | 0.04 / 0.16 | 1.5 ⚠️ |
| pcap | ICMP | 0.21 / 0.42 | 0.04 / 0.10 | 6.0 ❌ |
| pcap | Tot sum | 0.40 / 0.55 | 0.07 / 0.08 | 6.0 ❌ |
| pcap | AVG | 0.40 / 0.55 | 0.07 / 0.08 | 6.0 ❌ |
| pcap | Std | 0.41 / 0.67 | 0.06 / 0.05 | 7.4 ❌ |
| pcap | IAT | 0.36 / 0.16 | 0.09 / 0.08 | 3.9 ❌ |
| pcap | Number | 0.00 / 0.01 | 0.00 / 0.01 | 1.1 ⚠️ |

## Tóm tắt

Đếm đặc trưng theo lệch / nền: ✅ ≤ 1, ⚠️ 1–2, ❌ > 2 (bỏ đặc trưng không tính được nền). KS-D TB không phụ thuộc nền.

| Nhóm | Chip | strace ✅/⚠️/❌ | sar ✅/⚠️/❌ | pcap ✅/⚠️/❌ | KS-D TB strace / sar / pcap | ❌ |
|---|---|---|---|---|---|---|
| silent+resp-4635c3+hx-e83ac9+q62+hw8x2 qemu6.2.0 · 28/10 20:09 | arm | 12/1/2 | 4/4/4 | 2/1/15 | 0.034 / 0.108 / 0.249 | Call_times, Call_recvfrom, process-and-context-switch.proc, net-dev[0].rxpck, net-dev[0].txpck, net-dev[1].rxpck, Header_Length, Protocol Type, Time_To_Live, Rate, syn, rst, ack, TCP, UDP, DNS, ICMP, Tot sum, AVG, Std, IAT |
| silent+resp-443482+hx-9eb7bc+q62+hw8x3 qemu6.2.0 · 28/10 21:02 | mips | 14/0/1 | 0/3/10 | 0/2/16 | 0.043 / 0.257 / 0.312 | Call_rt_sigprocmask, cpu-load[0].usr, queue.ldavg-1, queue.runq-sz, process-and-context-switch.proc, process-and-context-switch.cswch, paging.fault, net-dev[0].rxpck, net-dev[0].txpck, net-dev[1].rxpck, net-dev[1].txpck, Header_Length, Protocol Type, Time_To_Live, Rate, syn, rst, ack, TCP, UDP, Telnet, HTTP, ICMP, Tot sum, AVG, Std, IAT |
| silent+resp-6049c2+hx-81e7e8+q62+hw8x3 qemu6.2.0 · 28/10 21:44 | mipsel | 15/0/0 | 5/2/6 | 0/2/16 | 0.048 / 0.214 / 0.293 | queue.ldavg-1, process-and-context-switch.proc, process-and-context-switch.cswch, paging.fault, net-dev[1].rxpck, net-dev[1].txpck, Header_Length, Protocol Type, Time_To_Live, Rate, syn, rst, ack, TCP, UDP, DNS, Telnet, ICMP, Tot sum, AVG, Std, IAT |
