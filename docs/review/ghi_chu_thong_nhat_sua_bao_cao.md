# Ghi chú thống nhất sửa báo cáo ngắn

Mục đích: đi qua từng bước nhỏ, thống nhất trước rồi mới sửa `DATN_Squad3_IoT_ban_day_du.docx` (báo cáo ngắn).
Căn cứ: ý kiến phản biện (mục D), `doi_chieu_so_lieu_2026-12-20.md` (mã A…, B…, C…), slide Canva.

Trạng thái: ⬜ chưa bàn · 🟡 đang bàn · ✅ đã chốt · ⏭ hoãn

## Lộ trình

| Bước | Nội dung | Liên quan | Trạng thái |
|---|---|---|---|
| 1 | Quy ước thuật ngữ, ký hiệu, cách viết số (áp cho toàn báo cáo) | A5, A13, B7, phản biện "dùng từ", "1,000", "p và π" | 🟡 |
| 2 | Khung 6 bước tiền xử lý (khớp slide 10–17) | B2, A7, A8, A9 | ⬜ |
| 3 | Bước làm sạch: căn chỉnh 3 nguồn (20.274 → 17.023) | A6 | ⬜ |
| 4 | Bước làm sạch: 23 cột bị cắt cụt | 6.1, phản biện "23 cột" | ⬜ |
| 5 | Chuẩn hóa tên lời gọi 181 → 133 | 6.4, phản biện "gom", "diff" | ⬜ |
| 6 | Họ dưới 10 mẫu | 6.2, phản biện "con gà quả trứng" | ⬜ |
| 7 | Hợp cột 4 kiến trúc, căn cứ dùng chung tên cột | A10, 6.3, phản biện "map cùng tên cột" | ⬜ |
| 8 | Lựa chọn đặc trưng: ngoại lệ K\*, ba con số 0,803 / 0,824 / 0,840 | A2, B1, B4 | ⬜ |
| 9 | Trực tuyến: bỏ 100 lời gọi đầu, p / π / α | A1, A3, A12, A13 | ⬜ |
| 10 | Kết quả trực tuyến: bảng 3.4–3.6, số chưa có nguồn | A4, C1, C2 | ⬜ |
| 11 | Phụ lục: danh mục, nội dung, trỏ tới script trong repo | phản biện Quang, Thuyên | ⬜ |
| 12 | Rà dấu vết văn phong, đồng bộ lần cuối với slide | phản biện "dò lại dấu vết AI" | ⬜ |

---

## Bước 1. Quy ước thuật ngữ, ký hiệu, cách viết số

**Đề xuất (chờ chốt):**

| # | Vấn đề | Hiện tại | Đề xuất |
|---|---|---|---|
| 1.1 | Ngoại tuyến / trực tuyến | Báo cáo không ghi tiếng Anh; slide lẫn "online" | Lần đầu ghi "phát hiện ngoại tuyến (offline detection)", "phát hiện trực tuyến (online detection)", kèm định nghĩa một câu; sau đó chỉ dùng tiếng Việt |
| 1.2 | "Gộp tên lời gọi theo ý nghĩa" | "gộp", slide "gom" | ? (xem câu hỏi bên dưới) |
| 1.3 | Hợp / giao | "hợp cột", "có ở cả bốn kiến trúc" | Dùng thuật ngữ tập hợp: "hợp (∪)", "giao (∩)" của các tập tên cột; định nghĩa ký hiệu C_ARM, C_MIPS, C_MIPSEL, C_x86 |
| 1.4 | Cách viết số | "1,000" cho cả 0,9997 và 1,0000 | Dấu phẩy thập phân, dấu chấm hàng nghìn, ghi ở Danh mục ký hiệu; macro-F1 gần 1 ghi 4 chữ số (0,9997) |
| 1.5 | p, π, α | Có công thức, chưa phân biệt rõ | Bảng ký hiệu: p (xác suất lớp Mirai do mô hình cho), b, n, π (điểm hiếm, **không phải** xác suất là mã độc), α (ngưỡng); giữ nguyên ký hiệu π, α như slide |
| 1.6 | "Mẫu", "Hash", "lần chạy" | Dùng lẫn | Mẫu = một tệp ELF (định danh bằng Hash); lần chạy = một lần chạy mẫu trong sandbox; trong bộ dữ liệu mỗi mẫu có đúng một lần chạy |

**Câu hỏi cần chốt:**
- 1.2: thay "gộp" bằng từ nào?
- 1.5: giữ π, α hay đổi ký hiệu (ghi chú phản biện có dòng "Đổi ký hiệu ngưỡng → pi")?

**Đã chốt:** (chưa)
