# Đọc realtime từ RAM máy IoT (2026-10-21)

Script: `rt_ram.py`. Ý tưởng: strace/sar ghi file vào page cache của kernel máy IoT **ngay**; chỉ việc ghi xuống đĩa
mới trễ (dirty_expire 30 s). Page cache là RAM máy IoT = vùng nhớ của tiến trình QEMU trên Ubuntu. Ubuntu đọc
`/proc/<pid QEMU>/mem` (cần quyền root hoặc ptrace) rồi tìm các dòng strace.

**Không đổi gì trong máy IoT:** không thêm lệnh (khác `RT_DIRTY_CENTISECS`), không thêm tiến trình, thiết bị, gói tin;
lệnh QEMU giữ nguyên (thí nghiệm thay `-netdev tap` bằng `user,restrict=on` như `rt_measure.py`, vì không cần mạng).
Máy IoT không biết bị đọc; chỉ tốn CPU của Ubuntu cho lần quét.

Container Ubuntu 24.04, 4 vCPU, QEMU 8.2.2, image CIC, 60 s mỗi chip, quét mỗi 1 s, cùng chương trình lành tính như
`rt_measure.py` (không phải mẫu mã độc). Mỗi ô 1 lượt.

| Chip | RAM | 1 lần quét | Dòng strace thấy trong RAM / file thật | Dòng sai (có trong RAM, không có trong file) | Trễ | Trang 4 KB của sar.out nằm nguyên trong RAM |
|---|---|---|---|---|---|---|
| ARM | 128 MB | 0,12 s | 4757 / 4978 (95,6%) | 0 | < 1 s | 100 / 100 |
| MIPS | 128 MB | 0,12 s | 5914 / 6176 (95,8%) | 0 (lượt trước: 1, do ghép dòng vắt trang) | < 1 s | 46 / 46 |
| MIPSEL | 512 MB | 0,37 s | 5684 / 5950 (95,5%) | 0 | < 1 s | 45 / 45 |
| x86 | 512 MB | 0,37 s | 5995 / 6326 (94,8%) | 0 | < 1 s | 49 / 49 |

- "Trễ < 1 s": số đo ra âm vì đồng hồ máy IoT chỉ đo tới giây (`date +%s`); trễ thật ≤ chu kỳ quét (1 s).
- So với đọc đĩa: giữ nguyên máy IoT 9–16 s trung vị, tối đa 24–37 s (`ket_qua_2026-10-21.md`).
- **Dòng thiếu (~4–5%)** là dòng vắt qua 2 trang 4 KB (các trang của 1 file không liền nhau trong RAM). Cách xử lý đã
  thử (quét theo trang, chỉ nhận dòng nằm trọn trong 1 trang; dòng đầu trang chỉ nhận khi PID đã gặp ở dòng chắc chắn;
  ghép dòng vắt trang khi đúng dạng kết thúc của strace): hết dòng sai do nối nhầm, nhưng ghép vắt trang vẫn sai 1 lần
  / ~6000 dòng → khi đưa vào forwarder **bỏ ghép**, dòng vắt trang lấy sau từ đĩa / từ strace.log thật cuối lượt.
- **sar:** mọi trang của `sar.out` nằm nguyên trong RAM → đọc realtime được, nhưng là file nhị phân của sysstat (ARM
  11.6.0, 3 chip kia 12.7.5): phải tự xếp trang theo bố cục file (header + bản ghi cỡ cố định, mỗi giây 1 bản ghi có
  dấu thời gian) và có bộ đọc đúng 2 phiên bản. Chưa làm.
