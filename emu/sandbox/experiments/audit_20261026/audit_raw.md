convert_rc=0
14
0
# Audit dữ liệu sandbox (2026-10-26 18:53)

Tổng 1197 thư mục lượt chạy trong `~/sandbox_var/runs`.

## 1. Tồn kho theo điều kiện chạy × loại × trạng thái

| điều kiện | loại | trạng thái | tổng | arm | mips | mipsel | x86 |
|---|---|---|---|---|---|---|---|
| INetSim · forwarder | lành · ? | done | 48 | 18 | 10 | 10 | 10 |
| INetSim · forwarder | lành · ? | failed | 1 | 1 | 0 | 0 | 0 |
| INetSim · forwarder | lành · llm-handwritten | done | 16 | 4 | 4 | 4 | 4 |
| INetSim · forwarder | lành · llm-prompted | done | 25 | 7 | 6 | 6 | 6 |
| INetSim · forwarder | mẫu thật | done | 79 | 20 | 19 | 20 | 20 |
| INetSim · forwarder | mẫu thật | failed | 1 | 0 | 1 | 0 | 0 |
| INetSim · realtime RAM | lành · claude-haiku-5-5 | cancelled | 3 | 3 | 0 | 0 | 0 |
| INetSim · realtime RAM | lành · claude-haiku-5-5 | done | 99 | 27 | 24 | 24 | 24 |
| INetSim · realtime RAM | lành · gpt-5.6-luna | done | 80 | 20 | 20 | 20 | 20 |
| INetSim · realtime RAM | lành · llm-handwritten | done | 16 | 4 | 4 | 4 | 4 |
| INetSim · realtime RAM | lành · llm-prompted | done | 28 | 7 | 7 | 7 | 7 |
| INetSim · realtime RAM | mẫu thật | done | 415 | 100 | 115 | 100 | 100 |
| INetSim · realtime RAM | selftest | cancelled | 1 | 1 | 0 | 0 | 0 |
| cô lập · không realtime | selftest | done | 6 | 2 | 2 | 1 | 1 |
| cô lập · realtime RAM | lành · claude-haiku-5-5 | done | 148 | 46 | 34 | 34 | 34 |
| cô lập · realtime RAM | lành · llm-handwritten | done | 16 | 4 | 4 | 4 | 4 |
| cô lập · realtime RAM | lành · llm-prompted | done | 28 | 7 | 7 | 7 | 7 |
| cô lập · realtime RAM | mẫu thật | done | 180 | 45 | 45 | 45 | 45 |
| cô lập · realtime RAM | selftest | done | 7 | 7 | 0 | 0 | 0 |

## 2. Độ đủ: số hash khác nhau đã chạy đạt, theo điều kiện × chip (chỉ tiêu ≥ 45 lành + 45 thật / chip)

| điều kiện | loại | arm | mips | mipsel | x86 |
|---|---|---|---|---|---|
| INetSim · forwarder | lành | 11 ⚠ | 10 ⚠ | 10 ⚠ | 10 ⚠ |
| INetSim · forwarder | thật | 20 ⚠ | 19 ⚠ | 20 ⚠ | 20 ⚠ |
| INetSim · realtime RAM | lành | 58 | 55 | 55 | 55 |
| INetSim · realtime RAM | thật | 90 | 105 | 90 | 90 |
| cô lập · realtime RAM | lành | 57 | 45 | 45 | 45 |
| cô lập · realtime RAM | thật | 45 | 45 | 45 | 45 |

## 3. Cấu hình chạy (lượt đạt)

| điều kiện | lượt | ANALYSIS_DURATION | POST_WAIT | (chế độ, số máy) | RT_INTERVAL | gap | số bản worker |
|---|---|---|---|---|---|---|---|
| INetSim · forwarder | 168 | {30: 168} | {30: 168} | {('waves', 3): 168} | {None: 168} | {0: 168} | 1 |
| INetSim · realtime RAM | 638 | {120: 638} | {5: 638} | {('waves', 3): 518, ('waves', 5): 40, ('waves', 4): 80} | {None: 435, '0.5': 163, '1': 40} | {0: 598, 25: 40} | 1 |
| cô lập · realtime RAM | 372 | {120: 372} | {5: 372} | {('waves', 3): 372} | {None: 372} | {0: 372} | 1 |

## 4. Phần cứng máy ảo lúc chạy (`provenance.vcpu` / `mem_total_mb`, số máy cùng lúc `dispatch.max_parallel`)

| điều kiện | vCPU | MemTotal MB | máy cùng lúc | lượt |
|---|---|---|---|---|
| INetSim · forwarder | 4 | 7889 | 3 | 168 |
| INetSim · realtime RAM | 4 | 7889 | 3 | 518 |
| INetSim · realtime RAM | 8 | 11909 | 4 | 80 |
| INetSim · realtime RAM | 8 | 11909 | 5 | 40 |
| cô lập · realtime RAM | 4 | 7889 | 3 | 372 |

Lượt có `host_at_start` (tải lúc bắt đầu): 0

## 5. Lượt hỏng / suy giảm (trong lượt đạt)

| vấn đề | lượt | tỉ lệ | theo điều kiện |
|---|---|---|---|
| thiếu file (missing) | 0 | 0 % |  |
| mất đuôi strace (byte 0) | 4 | 0 % | INetSim · realtime RAM: 4 |
| máy IoT bị phá | 0 | 0 % |  |
| lỗi pha 2 | 0 | 0 % |  |
| khôi phục từ đĩa | 0 | 0 % |  |
| chưa convert (bản trùng: convert giữ lượt MỚI NHẤT mỗi hash / điều kiện) | 88 | 7 % | INetSim · forwarder: 48; INetSim · realtime RAM: 40 |
| sar hỏng (giữ strace / pcap) | 14 | 1 % | INetSim · realtime RAM: 8; cô lập · realtime RAM: 5; INetSim · forwarder: 1 |
| sar < 100 dòng (120 s) | 64 | 5 % | INetSim · realtime RAM: 55; cô lập · realtime RAM: 9 |
| strace 0 syscall | 0 | 0 % |  |
| pcap 0 cửa sổ | 0 | 0 % |  |

Lượt chưa vào bảng đặc trưng: mips/d4aa235bd1b9, mips/6b9ee70ee519, mips/354f526c5d19, mips/fb15e10c2ac3, mips/2609d0aeed9d, mips/26698822003a, mips/4702f8fe69b6, mips/25ab8dd7ac88, mips/4324db1b5f7f, mips/26bd66f84022, mips/168839be8002, mips/267f9360c348, mips/25f1069ad86f, mips/700d522f3828, mips/a81ac2fd5eec, mips/250ec2f615f1, mips/4a4006452cfc, mips/260657b09537, mips/259b374f496b, mips/266b62f9967d

## 6. Số liệu mỗi lượt (trung vị), để đối chiếu dataset

| điều kiện | loại | chip | lượt | sar dòng | syscall | pcap cửa sổ | sysstat |
|---|---|---|---|---|---|---|---|
| INetSim · forwarder | lành | arm | 11 | 29 | 226 | 4 | 11.6.0 |
| INetSim · forwarder | lành | mips | 10 | 29 | 249 | 8 | 12.7.5 |
| INetSim · forwarder | lành | mipsel | 10 | 29 | 232 | 9 | 12.7.5 |
| INetSim · forwarder | lành | x86 | 10 | 29 | 156 | 7 | 12.7.5 |
| INetSim · forwarder | thật | arm | 20 | 29 | 158 | 2 | 11.6.0 |
| INetSim · forwarder | thật | mips | 19 | 29 | 437 | 7 | 12.7.5 |
| INetSim · forwarder | thật | mipsel | 20 | 28 | 317 | 17 | 12.7.5 |
| INetSim · forwarder | thật | x86 | 20 | 28 | 86 | 5 | 12.7.5 |
| INetSim · realtime RAM | lành | arm | 58 | 119 | 812 | 14 | 11.6.0 |
| INetSim · realtime RAM | lành | mips | 55 | 119 | 846 | 27 | 12.7.5 |
| INetSim · realtime RAM | lành | mipsel | 55 | 117 | 678 | 26 | 12.7.5 |
| INetSim · realtime RAM | lành | x86 | 55 | 119 | 542 | 20 | 12.7.5 |
| INetSim · realtime RAM | thật | arm | 90 | 119 | 34 | 7 | 11.6.0 |
| INetSim · realtime RAM | thật | mips | 105 | 118 | 1987 | 92 | 12.7.5 |
| INetSim · realtime RAM | thật | mipsel | 90 | 118 | 2150 | 76 | 12.7.5 |
| INetSim · realtime RAM | thật | x86 | 90 | 119 | 596 | 31 | 12.7.5 |
| cô lập · realtime RAM | lành | arm | 57 | 119 | 743 | 8 | 11.6.0 |
| cô lập · realtime RAM | lành | mips | 45 | 119 | 710 | 17 | 12.7.5 |
| cô lập · realtime RAM | lành | mipsel | 45 | 119 | 689 | 17 | 12.7.5 |
| cô lập · realtime RAM | lành | x86 | 45 | 119 | 513 | 15 | 12.7.5 |
| cô lập · realtime RAM | thật | arm | 45 | 119 | 330 | 7 | 11.6.0 |
| cô lập · realtime RAM | thật | mips | 45 | 119 | 3947 | 140 | 12.7.5 |
| cô lập · realtime RAM | thật | mipsel | 45 | 118 | 2394 | 67 | 12.7.5 |
| cô lập · realtime RAM | thật | x86 | 45 | 119 | 575 | 27 | 12.7.5 |

## 7. Realtime (lượt có đọc realtime)

| điều kiện | lượt | đủ (complete) | khớp strace.log (verified) | có luồng gửi laptop | bản tin rớt | lỗi luồng | trễ trung vị (s) | trễ p99 (s) |
|---|---|---|---|---|---|---|---|---|
| INetSim · forwarder | 168 | 18 % | 18 % | 30 | 0 | 0 | 0 | 0 |
| INetSim · realtime RAM | 638 | 97 % | 100 % | 638 | 0 | 35 | 2.04 | 6.34 |
| cô lập · realtime RAM | 372 | 94 % | 94 % | 355 | 0 | 0 | 1.89 | 4.71 |

## 8. Nhãn mẫu thật (theo hash_list.csv)

| điều kiện | hash | họ |
|---|---|---|
| INetSim · forwarder | 79 | Mirai 78, Generic 1 |
| INetSim · realtime RAM | 375 | Mirai 366, DarkNexus 9 |
| cô lập · realtime RAM | 180 | DarkNexus 90, Mirai 42, Gafgyt 32, Generic 12, Agent 2, Rudedevil 1, Tsunami 1 |

Hash mẫu thật thiếu nguồn trong dataset gốc (in_sar, in_pcap, in_strace = 0): ('0', '1', '1'): 16

## 9. Trùng lặp: cùng hash chạy đạt nhiều lần trong CÙNG điều kiện

| điều kiện | loại | số hash chạy > 1 lần |
|---|---|---|
| INetSim · forwarder | benign | 40 |
| INetSim · realtime RAM | sample | 40 |

Khi gộp dữ liệu cần chọn 1 lượt mỗi hash mỗi điều kiện (vd lượt đầu, hoặc lượt có realtime đủ).

