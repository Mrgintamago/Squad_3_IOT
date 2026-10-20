# Phân tích SHAP — Yếu tố ảnh hưởng đến kết quả phân loại

## 1. Top đặc trưng quan trọng nhất TOÀN CỤC (qua mọi lớp)

| Hạng | Đặc trưng | Trung bình \|SHAP\| |
|---|---|---|
| 1 | `strace_Call_set_tid_address_mean` | 0.77305 |
| 2 | `strace_Call_mprotect_max` | 0.22826 |
| 3 | `pcap_Telnet_mean` | 0.20834 |
| 4 | `strace_Call_setsid_mean` | 0.12586 |
| 5 | `strace_Call_send_mean` | 0.12368 |
| 6 | `sar_disk_0_.avgqu-sz_mean` | 0.10485 |
| 7 | `strace_Call_wait4_mean` | 0.09589 |
| 8 | `strace_Call_mmap2_max` | 0.09511 |
| 9 | `strace_Call_writev_mean` | 0.09001 |
| 10 | `strace_Call_mmap2_std` | 0.07648 |
| 11 | `strace_Call_munmap_std` | 0.07381 |
| 12 | `strace_Call_fcntl64_mean` | 0.07276 |
| 13 | `strace_Call_ioctl_std` | 0.07190 |
| 14 | `strace_Call_mmap_mean` | 0.06898 |
| 15 | `pcap_ack_flag_number_mean` | 0.06794 |

## 2. Top đặc trưng quan trọng nhất riêng cho lớp Mirai

| Hạng | Đặc trưng | Trung bình \|SHAP\| |
|---|---|---|
| 1 | `strace_Call_send_mean` | 0.83163 |
| 2 | `sar_disk_0_.avgqu-sz_mean` | 0.69782 |
| 3 | `strace_Call_wait4_mean` | 0.65907 |
| 4 | `strace_Call_mmap2_max` | 0.47186 |
| 5 | `strace_Call_writev_std` | 0.37029 |
| 6 | `strace_Call_ioctl_std` | 0.36732 |
| 7 | `strace_Call_mmap2_std` | 0.36039 |
| 8 | `sar_disk_0_.await_mean` | 0.30438 |
| 9 | `sar_disk_0_.await_max` | 0.30186 |
| 10 | `strace_Call_time_max` | 0.29594 |
| 11 | `strace_Call_mprotect_max` | 0.26505 |
| 12 | `strace_Call_rt_sigprocmask_std` | 0.23232 |
| 13 | `pcap_Tot sum_std` | 0.23216 |
| 14 | `pcap_ack_flag_number_mean` | 0.22910 |
| 15 | `strace_Call_open_mean` | 0.22060 |

## 3. Gợi ý diễn giải
- Đối chiếu tên các đặc trưng đứng đầu với kiến thức miền: nếu là đặc trưng liên quan mạng (VD `pcap_*rate*`, `pcap_*syn*`, `pcap_*Rate*`), phù hợp với hành vi quét cổng/tấn công DDoS đặc trưng của Mirai. Nếu là đặc trưng hệ thống (VD `sar_*process*`, `strace_Call_fork*`, `strace_Call_connect*`), phù hợp với hành vi tạo nhiều tiến trình con và thực hiện kết nối mạng liên tục của botnet.
- Cần thay các tên đặc trưng ở trên bằng tên THẬT xuất hiện trong file `shap_01_global_importance.png` sau khi chạy trên dữ liệu thật, rồi viết đoạn diễn giải cụ thể theo đúng đặc trưng thực tế xuất hiện.