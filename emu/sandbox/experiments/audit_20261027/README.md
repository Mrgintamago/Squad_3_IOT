# Audit mọi thứ chạy ngày 27/10 (làm lúc 16:45, trong khi lượt K‴ đang chạy)

`audit_day.py` (chạy trong Ubuntu, chỉ đọc `run.json`, `nice`) → `audit_raw.md`: bảng 24 đợt + danh sách lượt có vấn đề.
Lặp lại: `ssh wang@192.168.252.10 'nice -n 19 python3 - ~/sandbox_var 2026-10-27' < audit_day.py > audit_raw.md`.

## Tóm tắt

159 lượt: 151 mẫu thật (R1–R3, A, K, K′, K″, K‴ đang chạy) + 8 selftest (QEMU 6.2 lúc 10:46, tshark 3.6 lúc 12:05,
đạt cả 8). **0 lượt lỗi / huỷ.** Mỗi đợt đúng 10 hash của `hashes10.txt`. Tập convert giờ tách đúng theo điều kiện
(14 tập cho 20 hash: `silent+q62+…`, `silent+resp-<mã>+q62+…`).

## Phát hiện

1. **tshark đổi giữa A và K (nhiễu khi so).** A (10:51–11:42) chạy tshark 4.2.2, K / K′ / K″ / K‴ chạy 3.6.2 → so A với K
   là đổi **2 thứ** (tshark + responder). Selftest không thấy khác (cùng số gói), nhưng chưa A/B tshark trên mẫu thật. Các
   so sánh giữa K, K′, K″, K‴ thì sạch (cùng tshark). Muốn tách: chạy lại A với tshark 3.6 (không responder, ARM 2 + MIPS 3,
   ~26 phút).
2. **Hash MIPS `ed6baf48…` hỏng log 5/7 lần** (mất đuôi strace, sar hỏng): R1 3 máy, A 1 máy, K 3 máy + 1 máy, K′ 3 máy;
   lành ở A 3 máy, K′ 1 máy, K″. Mẫu này phá máy IoT (giống ca `guest_damaged` trước đây), không do responder. Đợt có lượt
   hỏng thì strace của hash này bị cụt → kéo tổng `sendto` / số cửa sổ của đợt xuống một chút; K″ không bị → một phần
   chênh K′ → K″ có thể do hash này. Cần so lại không có hash này (làm sau K‴).
3. ARM thiếu 1–3 dòng sar ở 3 lượt (116 / 118 vs 119) — nhỏ, đã gắn cờ `sar_thieu_dong`.
4. **Bản code của lượt:** mọi lượt xong trước 16:00 có `code_sync` 0 (chưa có tính năng; `repo_commit` sai — xem
   responder README mục Tái lập). Lượt đầu của K‴ đã có `code_sync` 1/1 → tính năng chạy trên lượt thật.
5. **Cô lập:** không có route mặc định, không ra được Internet (thử 1.1.1.1:443), 32 netns sandbox đều `ip_forward=0`,
   FORWARD mặc định DROP; `ip_forward=1` ở namespace gốc là của Docker (máy IoT không đi qua đó). Kiểm thật cô lập ĐẠT
   15:29. Hôm nay cắm NAT tạm 4 lần để cài (JDK / Node / Ghidra / REA, upx, QEMU 6.2, tshark 3.6) — lần nào cũng rút
   rồi kiểm "không ra Internet".
6. **Dọn dẹp:** không còn bản sao mẫu của REA (`~/rea_work/tmp_*` = 0; còn `out/` 1,9 MB kết quả JSON); `/opt/jammy` không
   còn mount `proc/sys/dev`; `sandbox.conf` đúng (ARM 2 / 60 s, chip khác 3); `~/sandbox_var/tmp` nhiều script cũ các
   ngày trước (không hại, dọn tay khi cần).

## Việc nên làm

- (1) chạy A′ = A với tshark 3.6 để so K với A sạch — hoặc chấp nhận và ghi rõ giới hạn trong báo cáo.
- (2) `ed6baf48…` (họ Generic) chỉ nằm trong `hashes10.txt` (bộ 300 đúng tỉ lệ không có MIPS Generic): so lại K′ vs K″
  vs K‴ không có hash này; bộ 300 không bị ảnh hưởng.
