# Ghi chú thống nhất sửa báo cáo ngắn

Mục đích: đi qua từng bước nhỏ, thống nhất trước rồi mới sửa `DATN_Squad3_IoT_ban_day_du.docx` (báo cáo ngắn).
Căn cứ: ý kiến phản biện (mục D), `doi_chieu_so_lieu_2026-12-20.md` (mã A…, B…, C…), slide Canva.

Trạng thái: ⬜ chưa bàn · 🟡 đang bàn · ✅ đã chốt · ⏭ hoãn

## Lộ trình

| Bước | Nội dung | Liên quan | Trạng thái |
|---|---|---|---|
| 1 | Quy ước thuật ngữ, ký hiệu, cách viết số (áp cho toàn báo cáo) — đã chốt 1.1, 1.2 | A5, A13, B7, phản biện "dùng từ", "1,000", "p và π" | 🟡 |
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

**Thảo luận 1.2 (20/12):**
- Đề xuất của nhóm: "parsing tên lời gọi hệ thống giữa các kiến trúc, quy về 1 tên chung", nhấn mạnh chỉ cắt
  tiền tố/hậu tố theo từ khóa, không gộp nhiều tên thành 1.
- Kiểm tra code (`features.semantic_name`) trên dữ liệu thật: bước này gồm 2 quy tắc:
  1. Cắt theo mẫu: bỏ `_` đầu, `rt_`, `_time64`, `32`/`64` cuối (vd `fcntl64 → fcntl`).
  2. Bảng bí danh, 12/13 cặp được dùng: `llseek→lseek`, `newselect→select`, `ugetrlimit→getrlimit`, `mmap2→mmap`,
     `openat→open`, `unlinkat→unlink`, `pipe2→pipe`, `umount2→umount`, `epoll_pwait→epoll_wait`,
     `inotify_init1→inotify_init`, `set_tls→set_thread_area`, `fstatat→fstat` (`newfstatat→fstat` không xuất hiện).
- Có 32 nhóm mà nhiều cột **trong cùng một kiến trúc** được cộng thành 1 (ARM 9, MIPS 7, MIPSEL 8, x86 8), vd ARM
  `fstat ← fstat + fstat64 + fstatat64`, `open ← open + openat`; MIPS `mmap ← mmap + mmap2`. Số cột: ARM 119 → 109,
  MIPS 124 → 117, MIPSEL 129 → 121, x86 123 → 115.
- ⇒ Câu "chỉ trim, không gộp nhiều tên thành 1" không khớp code. Hai hướng:
  (a) giữ code, mô tả đúng 2 quy tắc + việc cộng số đếm, phụ lục liệt kê 181 tên gốc → tên chung + quy tắc áp dụng;
  (b) sửa code chỉ còn quy tắc 1 → phải chạy lại toàn bộ kết quả. Claude đề xuất (a).

**Thảo luận 1.2, lượt 2 (20/12):**
- Câu hỏi: từ chuẩn nhất là "parsing"? Claude: parsing (phân tích cú pháp) là việc tách tên lời gọi từ dòng log
  strace, bộ dữ liệu đã làm sẵn (`Call_<tên>`). Bước của nhóm là **chuẩn hóa tên (normalization)** = quy biến thể về
  tên chuẩn. "Parsing" chỉ hợp với quy tắc 1 (cắt chuỗi), không hợp với quy tắc 2 (tra bảng).
- Thống nhất cần **trích nguồn code**, ghim theo mã commit:
  `src/offline/features.py` dòng 39–58 (`_ALIASES`, `semantic_name`), 61 (`truncated_calls`),
  102–111 (`_sem_groups`, `_sem_expr` cộng theo dòng).
- Thống nhất cần **bảng thống kê**:
  - Thân bài: theo kiến trúc — `Call_` gốc | bỏ cắt cụt | sau chuẩn hóa | số nhóm ≥ 2 cột:
    ARM 131 → 119 → 109 (9); MIPS 127 → 124 → 117 (7); MIPSEL 129 → 129 → 121 (8); x86 132 → 123 → 115 (8);
    hợp 181 → 158 → 133, giao 92.
  - Phụ lục: mỗi tên gốc 1 dòng — tên gốc | kiến trúc | quy tắc | tên chung | căn cứ; sinh bằng script trong repo.
- Còn thiếu: căn cứ cho 12 cặp bí danh (code không ghi nguồn). Cần trích nguồn từng cặp (vd man page Linux);
  `fstatat → fstat` phải ghi là cặp đáng nghi.

**Đã chốt 1.2 (20/12):**
- Thuật ngữ: **"chuẩn hóa tên cột lời gọi hệ thống (strace) giữa các kiến trúc"** (chỉ cột strace; tên cột sar, pcap
  không đổi). Bỏ "gộp", "gom".
- Thân bài: tổng quan 2 quy tắc (cắt tiền tố/hậu tố theo mẫu; tra bảng bí danh) + 1 câu "trong cùng một kiến trúc,
  các biến thể của cùng một lời gọi được cộng số đếm theo từng dòng" + ví dụ (`mmap2 → mmap` giữa kiến trúc;
  ARM `fstat ← fstat + fstat64 + fstatat64`) + số 181 → 133 (giao 92) + trích dẫn code.
- Phụ lục: bảng trước → sau + quy tắc áp dụng cho từng tên, sinh bằng script.
- Còn mở: cột "căn cứ" ngắn cho 12 cặp bí danh trong bảng phụ lục (chưa có nguồn; chưa điền khi chưa đọc nguồn).

**Đã chốt 1.1 (20/12):**
- Lần đầu (Mở đầu và đầu Chương 2) ghi "phát hiện ngoại tuyến (offline detection)", "phát hiện trực tuyến (online
  detection)", sau đó chỉ dùng tiếng Việt. Slide sửa theo (bỏ "Mô hình online" ở slide 6).
- Định nghĩa đi kèm (dự thảo):
  - Ngoại tuyến: huấn luyện và đánh giá trên dữ liệu đã thu xong của cả lần chạy (bộ dữ liệu), không ràng buộc thời gian.
  - Trực tuyến: chấm điểm trong lúc mẫu đang chạy; mỗi quyết định chỉ dùng dữ liệu đã tới máy biên tính đến thời điểm đó.
  - Thêm 1 câu: mô hình của phần trực tuyến vẫn **được huấn luyện ngoại tuyến**; "trực tuyến" chỉ nói cách chấm điểm,
    không phải học trực tuyến (online learning).

1.3–1.6: chưa chốt.
