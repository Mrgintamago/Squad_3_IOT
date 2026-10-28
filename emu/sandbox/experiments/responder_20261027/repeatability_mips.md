# Nhiễu lặp lại · mips · 10 hash chung · K2 (10 lượt), L1 (10 lượt), L2 (10 lượt)

| Bảng | Đặc trưng | lặp lại (trung vị cặp) | vs dataset (TB từng lần) | vs dataset (gộp) | lệch / lặp lại |
|---|---|---|---|---|---|
| strace | Call_read | 0.054 | 0.083 | 0.076 | 1.5 ⚠️ |
| strace | Call_sendto | 0.047 | 0.073 | 0.070 | 1.6 ⚠️ |
| strace | Call_getdents64 | 0.037 | 0.049 | 0.043 | 1.3 ⚠️ |
| strace | Call_close | 0.036 | 0.045 | 0.041 | 1.2 ⚠️ |
| strace | Call_open | 0.034 | 0.044 | 0.041 | 1.3 ⚠️ |
| strace | Call_fcntl | 0.019 | 0.023 | 0.020 | 1.2 ⚠️ |
| strace | Call_nanosleep | 0.023 | 0.020 | 0.017 | 0.9 ✅ |
| strace | Call_getppid | 0.038 | 0.050 | 0.047 | 1.3 ⚠️ |
| strace | Call_getpid | 0.038 | 0.050 | 0.047 | 1.3 ⚠️ |
| strace | Call_fstat | 0.024 | 0.034 | 0.031 | 1.4 ⚠️ |
| strace | Call_socket | 0.028 | 0.027 | 0.024 | 0.9 ✅ |
| strace | Call_connect | 0.027 | 0.028 | 0.025 | 1.0 ⚠️ |
| strace | Call_time | 0.010 | 0.008 | 0.007 | 0.8 ✅ |
| strace | Call_rt_sigprocmask | 0.025 | 0.029 | 0.027 | 1.2 ⚠️ |
| strace | Call_rt_sigaction | 0.016 | 0.018 | 0.017 | 1.1 ⚠️ |
| sar | cpu-load[0].usr | 0.049 | 0.049 | 0.041 | 1.0 ✅ |
| sar | cpu-load[0].sys | 0.051 | 0.068 | 0.069 | 1.3 ⚠️ |
| sar | cpu-load[0].idle | 0.061 | 0.055 | 0.051 | 0.9 ✅ |
| sar | queue.ldavg-1 | 0.143 | 0.139 | 0.133 | 1.0 ✅ |
| sar | queue.runq-sz | 0.026 | 0.031 | 0.026 | 1.2 ⚠️ |
| sar | process-and-context-switch.proc | 0.304 | 0.404 | 0.374 | 1.3 ⚠️ |
| sar | process-and-context-switch.cswch | 0.234 | 0.390 | 0.367 | 1.7 ⚠️ |
| sar | memory.memused-percent | 0.290 | 0.436 | 0.431 | 1.5 ⚠️ |
| sar | paging.fault | 0.329 | 0.427 | 0.400 | 1.3 ⚠️ |
| sar | network.net-dev[0].rxpck | 0.000 | 0.021 | 0.021 | nan |
| sar | network.net-dev[0].txpck | 0.000 | 0.021 | 0.021 | nan |
| sar | network.net-dev[1].rxpck | 0.053 | 0.874 | 0.874 | 16.6 ❌ |
| sar | network.net-dev[1].txpck | 0.241 | 0.365 | 0.326 | 1.5 ⚠️ |
| pcap | Header_Length | 0.049 | 0.307 | 0.307 | 6.2 ❌ |
| pcap | Protocol Type | 0.011 | 0.023 | 0.023 | 2.1 ❌ |
| pcap | Time_To_Live | 0.015 | 0.182 | 0.183 | 11.8 ❌ |
| pcap | Rate | 0.186 | 0.562 | 0.560 | 3.0 ❌ |
| pcap | syn_flag_number | 0.039 | 0.311 | 0.311 | 8.0 ❌ |
| pcap | rst_flag_number | 0.004 | 0.177 | 0.177 | 50.2 ❌ |
| pcap | ack_flag_number | 0.010 | 0.164 | 0.164 | 16.2 ❌ |
| pcap | TCP | 0.060 | 0.318 | 0.321 | 5.3 ❌ |
| pcap | UDP | 0.053 | 0.114 | 0.118 | 2.1 ❌ |
| pcap | DNS | 0.028 | 0.085 | 0.083 | 3.0 ❌ |
| pcap | Telnet | 0.063 | 0.321 | 0.325 | 5.1 ❌ |
| pcap | HTTP | 0.000 | 0.113 | 0.113 | nan |
| pcap | ICMP | 0.007 | 0.342 | 0.342 | 47.7 ❌ |
| pcap | Tot sum | 0.079 | 0.203 | 0.200 | 2.6 ❌ |
| pcap | AVG | 0.080 | 0.202 | 0.200 | 2.5 ❌ |
| pcap | Std | 0.081 | 0.340 | 0.344 | 4.2 ❌ |
| pcap | IAT | 0.190 | 0.551 | 0.550 | 2.9 ❌ |
| pcap | Number | 0.002 | 0.004 | 0.003 | 1.9 ⚠️ |

## Tóm tắt

| Bảng | KS-D lặp lại TB | KS-D vs dataset TB (từng lần) | vs dataset (gộp) | ✅ / ⚠️ / ❌ |
|---|---|---|---|---|
| strace | 0.030 | 0.039 | 0.036 | 3 / 12 / 0 |
| sar | 0.137 | 0.252 | 0.241 | 3 / 7 / 1 |
| pcap | 0.053 | 0.240 | 0.240 | 0 / 1 / 16 |
