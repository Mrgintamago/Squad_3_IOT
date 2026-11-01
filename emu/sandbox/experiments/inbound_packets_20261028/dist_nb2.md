# Phân phối từng đặc trưng: sandbox vs dataset cùng hash (KS-D, W/σ) và nhiễu nền dataset

Mỗi ô: `KS-D / W/σ`. **Nền** = trung vị dataset-vs-dataset (hash khác, cùng tỉ lệ họ). Lệch ≤ nền ≈ khớp.

## silent+resp-4635c3+nb-e83ac9+q62+hw8x2 qemu6.2.0 · 29/10 01:51 · arm · 31 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_readlink | 0.03 / 0.06 | 0.29 / 0.47 | 0.1 ✅ |
| strace | Call_getppid | 0.05 / 0.08 | 0.12 / 0.34 | 0.4 ✅ |
| strace | Call_sendto | 0.09 / 0.17 | 0.12 / 0.22 | 0.7 ✅ |
| strace | Call_read | 0.03 / 0.06 | 0.25 / 0.37 | 0.1 ✅ |
| strace | Call_gettimeofday | 0.01 / 0.02 | 0.06 / 0.24 | 0.2 ✅ |
| strace | Call_close | 0.02 / 0.03 | 0.33 / 1.13 | 0.1 ✅ |
| strace | Call_open | 0.01 / 0.02 | 0.34 / 1.13 | 0.0 ✅ |
| strace | Call_getdents | 0.02 / 0.03 | 0.17 / 0.55 | 0.1 ✅ |
| strace | Call_times | 0.01 / 0.02 | 0.00 / 0.04 | 2.1 ❌ |
| strace | Call_nanosleep | 0.01 / 0.04 | 0.11 / 0.38 | 0.1 ✅ |
| strace | Call_lseek | 0.01 / 0.03 | 0.04 / 0.26 | 0.2 ✅ |
| strace | Call_recvfrom | 0.04 / 0.33 | 0.01 / 0.05 | 5.2 ❌ |
| strace | Call_rt_sigprocmask | 0.01 / 0.03 | 0.02 / 0.09 | 0.5 ✅ |
| strace | Call_fcntl64 | 0.04 / 0.42 | 0.04 / 0.24 | 1.1 ⚠️ |
| strace | Call_rt_sigaction | 0.01 / 0.06 | 0.01 / 0.06 | 1.1 ⚠️ |
| sar | cpu-load[0].usr | 0.10 / 0.11 | 0.06 / 0.06 | 1.7 ⚠️ |
| sar | cpu-load[0].sys | 0.10 / 0.05 | 0.08 / 0.09 | 1.3 ⚠️ |
| sar | cpu-load[0].idle | 0.11 / 0.01 | 0.08 / 0.08 | 1.3 ⚠️ |
| sar | queue.ldavg-1 | 0.03 / 0.04 | 0.09 / 0.15 | 0.4 ✅ |
| sar | queue.runq-sz | 0.02 / 0.06 | 0.03 / 0.05 | 0.7 ✅ |
| sar | process-and-context-switch.proc | 0.13 / 0.11 | 0.08 / 0.12 | 1.7 ⚠️ |
| sar | process-and-context-switch.cswch | 0.17 / 0.11 | 0.11 / 0.24 | 1.6 ⚠️ |
| sar | memory.memused-percent | 0.07 / 0.06 | 0.12 / 0.16 | 0.5 ✅ |
| sar | paging.fault | 0.00 / nan | 0.00 / nan | nan |
| sar | network.net-dev[0].rxpck | 0.03 / 0.02 | 0.00 / 0.01 | 5.2 ❌ |
| sar | network.net-dev[0].txpck | 0.03 / 0.02 | 0.00 / 0.01 | 5.2 ❌ |
| sar | network.net-dev[1].rxpck | 0.57 / 0.48 | 0.04 / 0.12 | 13.1 ❌ |
| sar | network.net-dev[1].txpck | 0.10 / 0.18 | 0.08 / 0.13 | 1.3 ⚠️ |
| pcap | Header_Length | 0.35 / 1.03 | 0.08 / 0.24 | 4.3 ❌ |
| pcap | Protocol Type | 0.11 / 0.34 | 0.03 / 0.10 | 4.0 ❌ |
| pcap | Time_To_Live | 0.25 / 0.30 | 0.05 / 0.10 | 5.0 ❌ |
| pcap | Rate | 0.21 / nan | 0.11 / nan | 1.9 ⚠️ |
| pcap | syn_flag_number | 0.07 / 0.17 | 0.04 / 0.07 | 1.5 ⚠️ |
| pcap | rst_flag_number | 0.15 / 0.30 | 0.05 / 0.17 | 2.8 ❌ |
| pcap | ack_flag_number | 0.16 / 0.86 | 0.06 / 0.15 | 2.7 ❌ |
| pcap | TCP | 0.33 / 0.56 | 0.04 / 0.11 | 7.5 ❌ |
| pcap | UDP | 0.28 / 0.49 | 0.05 / 0.09 | 5.7 ❌ |
| pcap | DNS | 0.03 / 0.10 | 0.01 / 0.08 | 2.8 ❌ |
| pcap | Telnet | 0.10 / 0.12 | 0.16 / 0.34 | 0.6 ✅ |
| pcap | HTTP | 0.07 / 0.23 | 0.08 / 0.25 | 0.9 ✅ |
| pcap | ICMP | 0.08 / 0.22 | 0.05 / 0.13 | 1.7 ⚠️ |
| pcap | Tot sum | 0.27 / 0.46 | 0.07 / 0.11 | 3.8 ❌ |
| pcap | AVG | 0.27 / 0.46 | 0.07 / 0.11 | 3.7 ❌ |
| pcap | Std | 0.29 / 0.49 | 0.06 / 0.11 | 4.6 ❌ |
| pcap | IAT | 0.21 / 0.40 | 0.12 / 0.12 | 1.8 ⚠️ |
| pcap | Number | 0.00 / 0.01 | 0.00 / 0.01 | 0.5 ✅ |

## silent+resp-443482+nb-9eb7bc+q62+hw8x3 qemu6.2.0 · 29/10 03:01 · mips · 37 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.09 / 0.15 | 0.27 / 0.47 | 0.3 ✅ |
| strace | Call_sendto | 0.03 / 0.05 | 0.10 / 0.22 | 0.3 ✅ |
| strace | Call_readlink | 0.01 / 0.01 | 0.17 / 0.32 | 0.1 ✅ |
| strace | Call_close | 0.06 / 0.10 | 0.24 / 0.43 | 0.3 ✅ |
| strace | Call_open | 0.06 / 0.09 | 0.23 / 0.43 | 0.2 ✅ |
| strace | Call_ioctl | 0.04 / 0.08 | 0.20 / 0.60 | 0.2 ✅ |
| strace | Call_time | 0.02 / 0.04 | 0.04 / 0.12 | 0.4 ✅ |
| strace | Call_getpid | 0.08 / 0.17 | 0.10 / 0.37 | 0.8 ✅ |
| strace | Call_getppid | 0.08 / 0.17 | 0.10 / 0.31 | 0.8 ✅ |
| strace | Call_getdents64 | 0.02 / 0.05 | 0.09 / 0.17 | 0.2 ✅ |
| strace | Call_fcntl | 0.01 / 0.03 | 0.03 / 0.13 | 0.4 ✅ |
| strace | Call_nanosleep | 0.02 / 0.05 | 0.07 / 0.19 | 0.3 ✅ |
| strace | Call_fstat | 0.01 / 0.03 | 0.02 / 0.09 | 0.4 ✅ |
| strace | Call_rt_sigprocmask | 0.04 / 0.15 | 0.02 / 0.09 | 1.9 ⚠️ |
| strace | Call_socket | 0.01 / 0.05 | 0.02 / 0.11 | 0.6 ✅ |
| sar | cpu-load[0].usr | 0.07 / 0.10 | 0.06 / 0.13 | 1.2 ⚠️ |
| sar | cpu-load[0].sys | 0.04 / 0.05 | 0.07 / 0.13 | 0.5 ✅ |
| sar | cpu-load[0].idle | 0.03 / 0.04 | 0.08 / 0.12 | 0.4 ✅ |
| sar | queue.ldavg-1 | 0.25 / 0.37 | 0.08 / 0.12 | 3.1 ❌ |
| sar | queue.runq-sz | 0.07 / 0.12 | 0.03 / 0.05 | 2.2 ❌ |
| sar | process-and-context-switch.proc | 0.45 / 0.42 | 0.08 / 0.10 | 5.6 ❌ |
| sar | process-and-context-switch.cswch | 0.41 / 0.26 | 0.08 / 0.19 | 5.2 ❌ |
| sar | memory.memused-percent | 0.23 / 0.35 | 0.13 / 0.15 | 1.8 ⚠️ |
| sar | paging.fault | 0.49 / 0.55 | 0.09 / 0.14 | 5.3 ❌ |
| sar | network.net-dev[0].rxpck | 0.01 / 0.18 | 0.01 / 0.06 | 1.4 ⚠️ |
| sar | network.net-dev[0].txpck | 0.01 / 0.18 | 0.01 / 0.06 | 1.4 ⚠️ |
| sar | network.net-dev[1].rxpck | 0.34 / 0.67 | 0.06 / 0.16 | 6.1 ❌ |
| sar | network.net-dev[1].txpck | 0.42 / 0.51 | 0.08 / 0.18 | 5.3 ❌ |
| pcap | Header_Length | 0.34 / 0.45 | 0.08 / 0.24 | 4.1 ❌ |
| pcap | Protocol Type | 0.05 / 0.21 | 0.01 / 0.06 | 3.4 ❌ |
| pcap | Time_To_Live | 0.48 / 0.42 | 0.03 / 0.07 | 14.3 ❌ |
| pcap | Rate | 0.33 / nan | 0.09 / nan | 3.7 ❌ |
| pcap | syn_flag_number | 0.31 / 0.63 | 0.07 / 0.09 | 4.5 ❌ |
| pcap | rst_flag_number | 0.16 / 0.38 | 0.05 / 0.10 | 3.4 ❌ |
| pcap | ack_flag_number | 0.15 / 0.36 | 0.05 / 0.10 | 3.3 ❌ |
| pcap | TCP | 0.31 / 0.53 | 0.07 / 0.08 | 4.5 ❌ |
| pcap | UDP | 0.22 / 0.33 | 0.06 / 0.10 | 4.0 ❌ |
| pcap | DNS | 0.04 / 0.23 | 0.02 / 0.05 | 2.3 ❌ |
| pcap | Telnet | 0.18 / 0.28 | 0.09 / 0.15 | 2.0 ⚠️ |
| pcap | HTTP | 0.08 / 0.24 | 0.04 / 0.12 | 2.1 ❌ |
| pcap | ICMP | 0.18 / 0.41 | 0.04 / 0.07 | 4.6 ❌ |
| pcap | Tot sum | 0.31 / 0.50 | 0.08 / 0.09 | 4.0 ❌ |
| pcap | AVG | 0.31 / 0.50 | 0.08 / 0.09 | 4.0 ❌ |
| pcap | Std | 0.35 / 0.62 | 0.08 / 0.11 | 4.5 ❌ |
| pcap | IAT | 0.33 / 0.29 | 0.09 / 0.08 | 3.6 ❌ |
| pcap | Number | 0.00 / 0.02 | 0.00 / 0.01 | 2.4 ❌ |

## silent+resp-6049c2+nb-81e7e8+q62+hw8x3 qemu6.2.0 · 29/10 03:54 · mipsel · 31 hash

| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |
|---|---|---|---|---|
| strace | Call_read | 0.07 / 0.21 | 0.28 / 0.36 | 0.2 ✅ |
| strace | Call_close | 0.03 / 0.04 | 0.26 / 0.33 | 0.1 ✅ |
| strace | Call_getpid | 0.06 / 0.15 | 0.10 / 0.28 | 0.7 ✅ |
| strace | Call_open | 0.02 / 0.04 | 0.26 / 0.33 | 0.1 ✅ |
| strace | Call_sendto | 0.03 / 0.07 | 0.12 / 0.30 | 0.3 ✅ |
| strace | Call_readlink | 0.01 / 0.03 | 0.17 / 0.33 | 0.0 ✅ |
| strace | Call_ioctl | 0.03 / 0.07 | 0.17 / 0.51 | 0.2 ✅ |
| strace | Call_getdents64 | 0.05 / 0.08 | 0.08 / 0.21 | 0.5 ✅ |
| strace | Call_time | 0.01 / 0.05 | 0.03 / 0.15 | 0.2 ✅ |
| strace | Call_getppid | 0.01 / 0.04 | 0.10 / 0.25 | 0.1 ✅ |
| strace | Call_fcntl | 0.03 / 0.11 | 0.03 / 0.16 | 0.9 ✅ |
| strace | Call_nanosleep | 0.02 / 0.07 | 0.06 / 0.18 | 0.3 ✅ |
| strace | Call_fstat | 0.01 / 0.05 | 0.02 / 0.09 | 0.6 ✅ |
| strace | Call_rt_sigprocmask | 0.02 / 0.09 | 0.02 / 0.09 | 0.7 ✅ |
| strace | Call_rt_sigaction | 0.01 / 0.07 | 0.01 / 0.07 | 0.8 ✅ |
| sar | cpu-load[0].usr | 0.10 / 0.14 | 0.09 / 0.16 | 1.1 ⚠️ |
| sar | cpu-load[0].sys | 0.04 / 0.07 | 0.09 / 0.12 | 0.4 ✅ |
| sar | cpu-load[0].idle | 0.05 / 0.07 | 0.13 / 0.15 | 0.4 ✅ |
| sar | queue.ldavg-1 | 0.32 / 0.30 | 0.11 / 0.25 | 2.9 ❌ |
| sar | queue.runq-sz | 0.06 / 0.12 | 0.04 / 0.07 | 1.5 ⚠️ |
| sar | process-and-context-switch.proc | 0.44 / 0.42 | 0.12 / 0.18 | 3.6 ❌ |
| sar | process-and-context-switch.cswch | 0.38 / 0.23 | 0.14 / 0.20 | 2.7 ❌ |
| sar | memory.memused-percent | 0.20 / 0.27 | 0.14 / 0.23 | 1.4 ⚠️ |
| sar | paging.fault | 0.48 / 0.57 | 0.15 / 0.24 | 3.2 ❌ |
| sar | network.net-dev[0].rxpck | 0.00 / 0.06 | 0.01 / 0.07 | 0.6 ✅ |
| sar | network.net-dev[0].txpck | 0.00 / 0.06 | 0.01 / 0.07 | 0.6 ✅ |
| sar | network.net-dev[1].rxpck | 0.44 / 0.54 | 0.07 / 0.16 | 6.3 ❌ |
| sar | network.net-dev[1].txpck | 0.41 / 0.52 | 0.12 / 0.25 | 3.4 ❌ |
| pcap | Header_Length | 0.35 / 0.63 | 0.06 / 0.18 | 6.2 ❌ |
| pcap | Protocol Type | 0.04 / 0.21 | 0.02 / 0.07 | 2.4 ❌ |
| pcap | Time_To_Live | 0.43 / 0.41 | 0.05 / 0.07 | 9.4 ❌ |
| pcap | Rate | 0.24 / nan | 0.09 / nan | 2.6 ❌ |
| pcap | syn_flag_number | 0.31 / 0.61 | 0.05 / 0.09 | 5.7 ❌ |
| pcap | rst_flag_number | 0.17 / 0.38 | 0.05 / 0.09 | 3.7 ❌ |
| pcap | ack_flag_number | 0.14 / 0.34 | 0.05 / 0.09 | 3.2 ❌ |
| pcap | TCP | 0.32 / 0.54 | 0.04 / 0.08 | 7.2 ❌ |
| pcap | UDP | 0.21 / 0.32 | 0.03 / 0.06 | 7.2 ❌ |
| pcap | DNS | 0.04 / 0.24 | 0.01 / 0.03 | 4.1 ❌ |
| pcap | Telnet | 0.23 / 0.42 | 0.06 / 0.13 | 3.5 ❌ |
| pcap | HTTP | 0.06 / 0.13 | 0.04 / 0.16 | 1.4 ⚠️ |
| pcap | ICMP | 0.19 / 0.40 | 0.04 / 0.10 | 5.3 ❌ |
| pcap | Tot sum | 0.33 / 0.51 | 0.07 / 0.08 | 4.9 ❌ |
| pcap | AVG | 0.33 / 0.51 | 0.07 / 0.08 | 4.9 ❌ |
| pcap | Std | 0.34 / 0.59 | 0.06 / 0.05 | 6.1 ❌ |
| pcap | IAT | 0.25 / 0.25 | 0.09 / 0.08 | 2.7 ❌ |
| pcap | Number | 0.00 / 0.03 | 0.00 / 0.01 | 2.1 ❌ |

## Tóm tắt

Đếm đặc trưng theo lệch / nền: ✅ ≤ 1, ⚠️ 1–2, ❌ > 2 (bỏ đặc trưng không tính được nền). KS-D TB không phụ thuộc nền.

| Nhóm | Chip | strace ✅/⚠️/❌ | sar ✅/⚠️/❌ | pcap ✅/⚠️/❌ | KS-D TB strace / sar / pcap | ❌ |
|---|---|---|---|---|---|---|
| silent+resp-4635c3+nb-e83ac9+q62+hw8x2 qemu6.2.0 · 29/10 01:51 | arm | 11/2/2 | 3/6/3 | 3/4/11 | 0.026 / 0.112 / 0.180 | Call_times, Call_recvfrom, net-dev[0].rxpck, net-dev[0].txpck, net-dev[1].rxpck, Header_Length, Protocol Type, Time_To_Live, rst, ack, TCP, UDP, DNS, Tot sum, AVG, Std |
| silent+resp-443482+nb-9eb7bc+q62+hw8x3 qemu6.2.0 · 29/10 03:01 | mips | 14/1/0 | 2/4/7 | 0/1/17 | 0.039 / 0.215 / 0.228 | queue.ldavg-1, queue.runq-sz, process-and-context-switch.proc, process-and-context-switch.cswch, paging.fault, net-dev[1].rxpck, net-dev[1].txpck, Header_Length, Protocol Type, Time_To_Live, Rate, syn, rst, ack, TCP, UDP, DNS, HTTP, ICMP, Tot sum, AVG, Std, IAT, Number |
| silent+resp-6049c2+nb-81e7e8+q62+hw8x3 qemu6.2.0 · 29/10 03:54 | mipsel | 15/0/0 | 4/3/6 | 0/1/17 | 0.027 / 0.224 / 0.221 | queue.ldavg-1, process-and-context-switch.proc, process-and-context-switch.cswch, paging.fault, net-dev[1].rxpck, net-dev[1].txpck, Header_Length, Protocol Type, Time_To_Live, Rate, syn, rst, ack, TCP, UDP, DNS, Telnet, ICMP, Tot sum, AVG, Std, IAT, Number |
