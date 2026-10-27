# Audit dữ liệu sandbox 26/10/2026 (trước khi chạy đợt dài)

Quét toàn bộ 1.197 thư mục lượt chạy trong `~/sandbox_var/runs` (Ubuntu) sau `sandbox convert --all`, đối chiếu
`outputs/results/hash_list.csv`. Bảng đầy đủ: [`audit_raw.md`](audit_raw.md). Chạy lại trong Ubuntu:
`python3 audit.py ~/Squad_3_IOC/outputs/results/hash_list.csv > audit_raw.md`.

## Kết luận nhanh

| | Trạng thái |
|---|---|
| Tập **cô lập · realtime RAM** (đợt đêm 25/10) | **Đủ**: thật 45 hash / chip, lành 57 / 45 / 45 / 45 |
| Tập **INetSim · realtime RAM** (25–26/10) | **Đủ**: thật 90 / 105 / 90 / 90, lành 58 / 55 / 55 / 55 hash |
| Tập **INetSim · forwarder** (24/10, thử, `ANALYSIS_DURATION` 30 s) | **Không dùng làm dữ liệu**: khác thời lượng (sar ~29 dòng), realtime chỉ đủ 18 % |
| Lượt hỏng nặng (thiếu file, phá máy, lỗi pha 2, strace 0 syscall, pcap 0 cửa sổ) | **0** |
| Mất đuôi strace (byte 0) | 4 lượt (INetSim, đều lúc 4 vCPU quá tải) |
| sar hỏng | 14 lượt (`sar.out` hỏng trang cuối): **đã sửa convert**, vẫn có bảng strace / pcap, chỉ thiếu sar |
| sar dòng / lượt (120 s) | trung vị 118–119 mọi chip; 64 lượt (7 %) < 100 dòng, nhiều nhất MIPSEL (dataset CIC cũng thiếu ~20 dòng ở MIPS / MIPSEL) |
| Nhãn | mọi hash mẫu thật có trong `hash_list.csv`; 16 hash dataset gốc không có sar (`in_sar = 0`) |
| Trùng lặp | 88 lượt chạy lại cùng hash cùng điều kiện (đợt đo 1 s, thử forwarder); convert giữ lượt **mới nhất** mỗi hash / điều kiện |

## Vấn đề cần xử lý trước khi đưa dữ liệu cho Tâm

1. **Cấu hình máy chủ trộn trong cùng tập INetSim.** 518 lượt chạy lúc máy ảo 4 vCPU / 8 GB với 3 máy (CPU rảnh ~6 %,
   quá tải), 120 lượt lúc 8 vCPU / 12 GB (40 lượt 5 máy, 80 lượt 4 máy; 40 lượt quét realtime 1 s). Máy chủ quá tải làm
   máy IoT chạy chậm → số syscall / sar trong 120 s có thể lệch. `run.json` đã ghi vCPU / RAM (`provenance`) nhưng không
   ghi máy chủ có đang quá tải không. **Đã sửa:** từ 26/10 tối mỗi lượt ghi thêm `host_at_start` = {load 1 / 5 phút, vCPU,
   RAM còn trống} lúc mẫu bắt đầu. Tài liệu cho Tâm phải nói rõ 2 nhóm phần cứng.
2. **sar hỏng kéo mất cả lượt** (trước: 16 lượt không có bảng nào). **Đã sửa convert:** vẫn xuất strace / pcap, `run.json`
   ghi `convert.sar.error`; bảng gộp mỗi nguồn lấy các lượt có nguồn đó (giống hash `in_sar = 0` của dataset gốc). Còn
   14 lượt thiếu sar.
3. **Hai tập khác bộ mẫu**: cô lập là 90 DarkNexus / 42 Mirai / 32 Gafgyt / 12 Generic…, INetSim là 366 Mirai / 9
   DarkNexus (hàng đợi xếp ngoài Mirai trước nên đã chạy hết họ hiếm ở đợt đêm). So "có mạng / không mạng" phải dùng
   cùng hash.
4. **Realtime về laptop**: 35 lượt thiếu một phần điểm chấm trên laptop (lúc khởi động lại bộ nhận / đường hầm, máy ảo
   khởi động lại). File dữ liệu trong Ubuntu vẫn đủ; chỉ ảnh hưởng số liệu đánh giá realtime.
5. Tập forwarder 24/10 và các lượt huỷ / selftest: loại khỏi dữ liệu.

## Theo điều kiện (lượt đạt, sau khi bỏ trùng)

| Điều kiện | Lượt | ANALYSIS_DURATION | Chế độ / số máy | Phần cứng (suy theo giờ) | realtime đủ / khớp strace.log | trễ strace trung vị / p99 |
|---|---|---|---|---|---|---|
| cô lập · realtime RAM | 372 | 120 s | theo đợt / 3 | 4 vCPU: 372 | 94 % / 94 % | 1,9 / 4,7 s |
| INetSim · realtime RAM | 638 | 120 s | theo đợt / 3 (518), 4 (80), 5 (40) | 4 vCPU: 518, 8 vCPU: 120 | 97 % / 100 % | 2,0 / 6,3 s |
| INetSim · forwarder | 168 | 30 s | theo đợt / 3 | 4 vCPU: 168 | 18 % / 18 % | - |
