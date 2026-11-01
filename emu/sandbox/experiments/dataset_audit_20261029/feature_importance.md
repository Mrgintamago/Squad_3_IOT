# E9 dựa vào đặc trưng nào (gain, chuẩn hoá mỗi mô hình tầm, trung bình các tầm)

Cột = tên gốc (bỏ tiền tố và hậu tố gộp). `% gain` = phần gain của nguồn đó; `tích luỹ` = cộng dồn.

## mirai

### pcap (6 tầm, 39 cột gốc)

| Cột | % gain | tích luỹ |
|---|---|---|
| Telnet | 43.8 | 44 |
| TCP | 19.4 | 63 |
| DHCP | 10.6 | 74 |
| IAT | 5.4 | 79 |
| Rate | 4.4 | 84 |
| DNS | 3.5 | 87 |
| AVG | 1.8 | 89 |
| syn_flag_number | 1.5 | 90 |
| Time_To_Live | 1.4 | 92 |
| Std | 1.4 | 93 |
| Tot_sum | 1.1 | 94 |
| Header_Length | 1.1 | 96 |
| HTTP | 0.9 | 96 |
| Min | 0.7 | 97 |
| ICMP | 0.6 | 98 |

### sar (8 tầm, 502 cột gốc)

| Cột | % gain | tích luỹ |
|---|---|---|
| disk_0_avgqu_sz | 21.5 | 21 |
| disk_0_await | 15.3 | 37 |
| filesystems_0_fsused | 12.8 | 50 |
| memory_dirty | 10.2 | 60 |
| filesystems_0_MBfsfree | 7.0 | 67 |
| network_net_sock_tcpsck | 4.3 | 71 |
| memory_cached | 3.1 | 74 |
| network_net_ip_idel | 2.3 | 77 |
| power_management_cpu_frequency_0_frequency | 2.1 | 79 |
| queue_ldavg_15 | 2.0 | 81 |
| queue_ldavg_5 | 1.9 | 83 |
| power_management_cpu_frequency_1_frequency | 1.9 | 85 |
| filesystems_0_ufsused | 1.3 | 86 |
| network_softnet_1_total | 1.1 | 87 |
| network_net_dev_3_rxmcst | 1.0 | 88 |

### strace (10 tầm, 133 cột gốc)

| Cột | % gain | tích luỹ |
|---|---|---|
| set_tid_address | 74.4 | 74 |
| set_thread_area | 10.0 | 84 |
| setsid | 1.9 | 86 |
| getsockname | 0.9 | 87 |
| times | 0.8 | 88 |
| getppid | 0.6 | 89 |
| fcntl | 0.3 | 89 |
| ioctl | 0.2 | 89 |
| readlink | 0.1 | 89 |
| mprotect | 0.1 | 89 |
| sigaction | 0.1 | 90 |
| sigprocmask | 0.1 | 90 |
| mmap | 0.1 | 90 |
| poll | 0.1 | 90 |
| chdir | 0.0 | 90 |

## malfam

### pcap (6 tầm, 39 cột gốc)

| Cột | % gain | tích luỹ |
|---|---|---|
| IAT | 15.1 | 15 |
| Header_Length | 14.0 | 29 |
| Rate | 12.6 | 42 |
| Std | 8.0 | 50 |
| Time_To_Live | 7.3 | 57 |
| DNS | 5.3 | 62 |
| Telnet | 5.2 | 67 |
| Tot_sum | 4.0 | 71 |
| syn_flag_number | 3.6 | 75 |
| HTTP | 2.6 | 78 |
| Min | 2.3 | 80 |
| TCP | 2.3 | 82 |
| Variance | 2.2 | 84 |
| UDP | 2.1 | 87 |
| ARP | 2.1 | 89 |

### sar (8 tầm, 502 cột gốc)

| Cột | % gain | tích luỹ |
|---|---|---|
| network_net_sock_tcpsck | 13.7 | 14 |
| memory_cached | 6.6 | 20 |
| process_and_context_switch_cswch | 6.3 | 27 |
| memory_commit | 6.2 | 33 |
| network_net_etcp_retrseg | 4.0 | 37 |
| memory_inactive | 3.9 | 41 |
| memory_dirty | 3.5 | 44 |
| filesystems_0_fsused | 3.0 | 47 |
| memory_memused | 2.9 | 50 |
| memory_active | 2.7 | 53 |
| memory_anonpg | 2.2 | 55 |
| serial_0_xmtin | 2.1 | 57 |
| filesystems_0_ufsused | 2.1 | 59 |
| network_net_dev_1_txpck | 2.1 | 61 |
| kernel_dentunusd | 1.9 | 63 |

### strace (10 tầm, 133 cột gốc)

| Cột | % gain | tích luỹ |
|---|---|---|
| mmap | 35.5 | 35 |
| open | 8.1 | 44 |
| sigaction | 6.0 | 50 |
| sigprocmask | 4.3 | 54 |
| brk | 3.6 | 57 |
| getsockname | 3.4 | 61 |
| sendto | 3.2 | 64 |
| getpid | 3.2 | 67 |
| ioctl | 2.0 | 69 |
| cacheflush | 1.9 | 71 |
| mprotect | 1.7 | 73 |
| listen | 1.6 | 74 |
| setsid | 1.6 | 76 |
| socket | 1.5 | 77 |
| read | 1.5 | 79 |

