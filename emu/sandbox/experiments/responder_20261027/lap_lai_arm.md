# Nhiễu lặp lại · arm · 10 hash chung · K3 (10 lượt), L1 (10 lượt), L2 (10 lượt)

| Bảng | Đặc trưng | lặp lại (trung vị cặp) | vs dataset (TB từng lần) | vs dataset (gộp) | lệch / lặp lại |
|---|---|---|---|---|---|
| strace | Call_readlink | 0.027 | 0.056 | 0.056 | 2.1 ❌ |
| strace | Call_getppid | 0.033 | 0.081 | 0.077 | 2.5 ❌ |
| strace | Call_sendto | 0.037 | 0.068 | 0.065 | 1.8 ⚠️ |
| strace | Call_read | 0.013 | 0.039 | 0.039 | 2.9 ❌ |
| strace | Call_gettimeofday | 0.012 | 0.025 | 0.025 | 2.1 ❌ |
| strace | Call_getdents | 0.010 | 0.013 | 0.013 | 1.4 ⚠️ |
| strace | Call_nanosleep | 0.001 | 0.003 | 0.003 | 3.5 ❌ |
| strace | Call_recvfrom | 0.006 | 0.042 | 0.042 | 7.5 ❌ |
| strace | Call_rt_sigprocmask | 0.004 | 0.003 | 0.003 | 0.8 ✅ |
| strace | Call_close | 0.004 | 0.017 | 0.017 | 4.0 ❌ |
| strace | Call_lseek | 0.003 | 0.014 | 0.014 | 4.1 ❌ |
| strace | Call_open | 0.005 | 0.023 | 0.023 | 4.2 ❌ |
| strace | Call_fcntl64 | 0.006 | 0.047 | 0.046 | 7.4 ❌ |
| strace | Call_rt_sigaction | 0.002 | 0.002 | 0.002 | 1.0 ⚠️ |
| strace | Call_fstat64 | 0.004 | 0.023 | 0.023 | 6.0 ❌ |
| sar | cpu-load[0].usr | 0.053 | 0.107 | 0.102 | 2.0 ❌ |
| sar | cpu-load[0].sys | 0.045 | 0.107 | 0.105 | 2.4 ❌ |
| sar | cpu-load[0].idle | 0.079 | 0.121 | 0.110 | 1.5 ⚠️ |
| sar | queue.ldavg-1 | 0.137 | 0.104 | 0.090 | 0.8 ✅ |
| sar | queue.runq-sz | 0.006 | 0.018 | 0.018 | 3.0 ❌ |
| sar | process-and-context-switch.proc | 0.110 | 0.107 | 0.080 | 1.0 ✅ |
| sar | process-and-context-switch.cswch | 0.120 | 0.183 | 0.167 | 1.5 ⚠️ |
| sar | memory.memused-percent | 0.062 | 0.094 | 0.091 | 1.5 ⚠️ |
| sar | paging.fault | 0.000 | 0.000 | 0.000 | nan |
| sar | network.net-dev[0].rxpck | 0.009 | 0.016 | 0.016 | 1.7 ⚠️ |
| sar | network.net-dev[0].txpck | 0.009 | 0.016 | 0.016 | 1.7 ⚠️ |
| sar | network.net-dev[1].rxpck | 0.024 | 0.523 | 0.523 | 21.4 ❌ |
| sar | network.net-dev[1].txpck | 0.073 | 0.091 | 0.089 | 1.2 ⚠️ |
| pcap | Header_Length | 0.031 | 0.295 | 0.296 | 9.6 ❌ |
| pcap | Protocol Type | 0.002 | 0.075 | 0.075 | 45.3 ❌ |
| pcap | Time_To_Live | 0.029 | 0.145 | 0.143 | 5.0 ❌ |
| pcap | Rate | 0.164 | 0.238 | 0.229 | 1.5 ⚠️ |
| pcap | syn_flag_number | 0.025 | 0.142 | 0.142 | 5.7 ❌ |
| pcap | rst_flag_number | 0.029 | 0.113 | 0.114 | 3.9 ❌ |
| pcap | ack_flag_number | 0.022 | 0.190 | 0.190 | 8.6 ❌ |
| pcap | TCP | 0.028 | 0.305 | 0.306 | 10.8 ❌ |
| pcap | UDP | 0.013 | 0.244 | 0.244 | 19.1 ❌ |
| pcap | DNS | 0.003 | 0.018 | 0.018 | 5.2 ❌ |
| pcap | Telnet | 0.036 | 0.210 | 0.207 | 5.8 ❌ |
| pcap | HTTP | 0.000 | 0.094 | 0.094 | nan |
| pcap | ICMP | 0.029 | 0.071 | 0.071 | 2.4 ❌ |
| pcap | Tot sum | 0.033 | 0.258 | 0.258 | 7.9 ❌ |
| pcap | AVG | 0.033 | 0.257 | 0.257 | 7.8 ❌ |
| pcap | Std | 0.034 | 0.329 | 0.330 | 9.7 ❌ |
| pcap | IAT | 0.170 | 0.240 | 0.233 | 1.4 ⚠️ |
| pcap | Number | 0.002 | 0.002 | 0.001 | 0.9 ✅ |

## Tóm tắt

| Bảng | KS-D lặp lại TB | KS-D vs dataset TB (từng lần) | vs dataset (gộp) | ✅ / ⚠️ / ❌ |
|---|---|---|---|---|
| strace | 0.011 | 0.030 | 0.030 | 1 / 3 / 11 |
| sar | 0.056 | 0.114 | 0.108 | 2 / 6 / 4 |
| pcap | 0.038 | 0.179 | 0.178 | 1 / 2 / 14 |
