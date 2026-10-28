# Đo cấu hình chạy 26/10/2026: chu kỳ quét realtime, số máy IoT mỗi chip

Mục tiêu: chọn cấu hình chạy đợt dài (≈ 3.000 mẫu thật còn lại) để vừa nhanh vừa không làm máy IoT chạy chậm (lệch dataset)
và realtime không trễ nhiều. Mọi lượt: mẫu thật, INetSim, realtime đọc RAM, `ANALYSIS_DURATION` 120 s, theo đợt từng chip
như CIC, 10 mẫu / chip. Dữ liệu thô nằm trên Ubuntu (`~/sandbox_var/runs`, `logs/host_usage_20261026_*.log`,
`logs/pidstat_20261026_*.log`); chạy lại: chép 2 script sang Ubuntu rồi `python3 analyze_short.py` / `python3 analyze_345.py`.

## 1. Chu kỳ quét của bộ đọc realtime (`RT_INTERVAL`), cùng 40 hash, 3 máy, 4 vCPU

| | 0,5 s | 1 s |
|---|---|---|
| Lượt/giờ | 51,5 | 49,5 |
| CPU bộ đọc (3 máy, thang 400 %) | 116 % | 97 % (−16 %) |
| strace / sar tới laptop sau khi mẫu chạy | 1,33 / 3,3 s | 1,71 / 4,0 s |
| Trễ strace trung vị / p99 | 1,81 / 3,26 s | 1,68 / 3,02 s |

Chọn **0,5 s**: quét thưa chỉ bớt 16 % CPU bộ đọc (phần lớn chi phí nằm ở khâu xử lý dữ liệu, không ở tần suất quét)
mà realtime chậm thêm 0,4–0,7 s.

## 2. Số máy IoT mỗi chip (khác bộ hash giữa các cấu hình)

| | 3 máy · 4 vCPU | **4 máy · 8 vCPU** | 5 máy · 8 vCPU |
|---|---|---|---|
| Lượt/giờ khi đủ máy | 64 | **76** | 99 |
| CPU rảnh | 23 % | **28 %** | 15 % |
| Tiến trình chờ CPU / vCPU | 4,8 / 4 | **7,1 / 8** | 10,1 / 8 |
| QEMU / bộ đọc mỗi máy (% 1 vCPU) | 51 / 39 | 64 / 51 | 60 / 48 |
| Trễ strace trung vị / p99 | 1,8 / 3,3 s | 2,0 / 4,6 s | 2,3 / 6,9 s |
| strace / sar / pcap tới laptop sau | 1,3 / 3,3 / 7,4 s | 1,9 / 5,4 / 8,6 s | 2,2 / 5,5 / 12,6 s |
| Lượt hỏng (mất đuôi strace, phá máy, lỗi pha 2) | 2 (MIPS, x86) | 0 | 0 |

Chọn **4 máy / chip** (`SLOTS_PER_CHIP=4`, `MAX_PARALLEL=4`): mức cao nhất mà hàng đợi CPU còn dưới số vCPU; 5 máy đã quá tải,
trễ realtime p99 gần 7 s. Hàng đợi 2.987 mẫu ≈ 39 h với 4 máy (3 máy ≈ 60 h).

Lưu ý khi đọc:
- Mỗi cấu hình lấy 10 mẫu / chip KHÁC nhau từ hàng đợi; thời gian 1 lượt phụ thuộc mẫu nhiều hơn số máy, nên dùng
  hàng đợi CPU và trễ realtime làm chỉ số quá tải, không dùng thời gian lượt.
- Lần chạy đầu mỗi chip chậm hơn các lần sau 12–33 s (các máy khởi động cùng lúc) → nên thử `--gap`.
- Phần CPU "khác" 9 % (không dashboard) → 29–50 % (dashboard hỏi `sandbox status` mỗi 2 s) → cần giảm tần suất.
- Lượt 3 máy chạy lúc máy ảo còn 4 vCPU; 4 và 5 máy lúc 8 vCPU / 12 GB.

## 3. Mô hình E9 trên dữ liệu sandbox (bộ nhận realtime trên laptop, 25/10 20:40 → 26/10 12:21)

| Nhóm | Số lượt | Bị E9 báo mã độc |
|---|---|---|
| Lành tính tự build | 186 | 186 (100 %) |
| Mẫu thật Mirai | 321 | 320 |
| Mẫu thật ngoài Mirai | 4 | 4 |

E9 (huấn luyện trên dataset CIC, chưa đổi) vẫn báo nhầm mọi lượt lành tính; nguyên nhân đã phân tích ở
`../inetsim_batch_20261025/README.md` (dữ liệu sandbox lệch dataset; chính dữ liệu sandbox thì tách lành / độc được).
