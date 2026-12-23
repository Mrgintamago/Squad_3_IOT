# Ghi chú thống nhất sửa báo cáo ngắn

Mục đích: đi qua từng bước nhỏ, thống nhất trước rồi mới sửa `DATN_Squad3_IoT_ban_day_du.docx` (báo cáo ngắn).
Căn cứ: ý kiến phản biện (mục D), `doi_chieu_so_lieu_2026-12-20.md` (mã A…, B…, C…), slide Canva.

Trạng thái: ⬜ chưa bàn · 🟡 chờ duyệt · ✅ đã chốt · ⏭ hoãn
Quy ước tên tệp: mọi tệp code và tệp đầu ra mới của phần rà soát này có tiền tố `tamhv14_` (vd
`docs/review/scripts/tamhv14_rename_table.py`, `docs/review/tamhv14_rename/tamhv14_names.csv`).

## Lộ trình

| Bước | Nội dung | Liên quan | Trạng thái |
|---|---|---|---|
| 0 | Rà Chương 1: mục kiến trúc + lời gọi hệ thống, viết lại 1.3 bộ dữ liệu, lối tắt, … — ✅ chốt Chương 1 (1.1–1.10) 20/12 | phản biện "không có gì là mặc nhiên" | ✅ |
| 1 | Quy ước thuật ngữ, ký hiệu, cách viết số (áp cho toàn báo cáo) — ✅ chốt 1.1–1.6 | A5, A13, B7, phản biện "dùng từ", "1,000", "p và π" | ✅ |
| 2 | Khung 6 bước tiền xử lý (theo thứ tự code) | B2, A7, A8, A9 | ✅ |
| 3 | Bước làm sạch: căn chỉnh 3 nguồn (20.274 → 17.023) | A6 | ✅ |
| 4 | Bước làm sạch: 23 cột bị cắt cụt | 6.1, phản biện "23 cột" | ✅ |
| 5 | Chuẩn hóa tên lời gọi 181 → 133 | 6.4, phản biện "gom", "diff" | ✅ |
| 6 | Họ dưới 10 mẫu | 6.2, phản biện "con gà quả trứng", B4.1–B4.3 | ✅ |
| 7 | Hợp cột 4 kiến trúc, căn cứ dùng chung tên cột | A10, 6.3, phản biện "map cùng tên cột", "Linux tầng trên", "đưa về 1 phần cứng" | ✅ |
| 8 | Lựa chọn đặc trưng: ngoại lệ K\*, ba con số 0,803 / 0,824 / 0,840 (đối chiếu nhánh Thuyên `feature/analysis` và báo cáo full) | A2, B1, B4, phản biện Thuyên "lựa chọn đặc trưng không thấy trong quyển báo cáo" | ✅ |
| 9 | Trực tuyến: bỏ 100 lời gọi đầu, p / r / α | A1, A3, A12, A13 | ✅ |
| 10 | Kết quả trực tuyến: bảng 3.4–3.6, số chưa có nguồn | A4, C1, C2 | ✅ (đợt 07/12 đã đưa vào báo cáo 23/12: dữ liệu `emu/sandbox/experiments/set400_20261207/` (commit 09891ee), Bảng 3.5, 3.6, K.1, mục 3.2.2 (b6894c3)) |
| 11 | Phụ lục: danh mục, nội dung, trỏ tới script trong repo — `tamhv14_phu_luc.md` | phản biện Quang, Thuyên | ✅ |
| 12 | Rà dấu vết văn phong, đồng bộ lần cuối với slide | phản biện "dò lại dấu vết AI" | 🟡 |

---

## Bước 0. Rà Chương 1 — chỗ cần bổ sung (20/12, chờ duyệt)

Ưu tiên cao:
1. **Mục mới "Kiến trúc vi xử lý và lời gọi hệ thống"** (sau 1.1): ARM 32 bit, MIPS (big-endian), MIPSEL
   (little-endian), x86-32; nhận kiến trúc từ header ELF; mỗi kiến trúc một bảng lời gọi hệ thống → tên/số hiệu khác
   (biến thể 64 bit trên máy 32 bit: `_llseek`, `fcntl64`, `stat64`, `mmap2`, `*_time64`; riêng kiến trúc: `set_tls`
   ARM, `cacheflush` ARM/MIPS); thư viện C chọn biến thể ([G1]–[G3], [M1]); liên kết tĩnh/động → TLS sau `execve`
   (nền cho "dấu vân tay khởi động"); bộ đếm sar khác theo phần cứng giả lập (ARM 443, MIPS/MIPSEL 373, x86 374 cột số).
2. **Viết lại 1.3 Bộ dữ liệu** (việc của tác giả ở 1.3, việc của nhóm ở Chương 2): nguồn mẫu (IoTPOT 2023–2024;
   lành tính GPT-4.1-mini, toolchain OpenWrt — bài báo tr. 5, 8); quy trình thu (QEMU + OpenWrt, `strace -f -tt -T -y
   -yy`, sar 1 s, tshark tap0, ~120 s, `kill -9` strace, khởi động lại lấy log — `analysis.py` dòng 229, 252); lọc lần
   chạy hỏng (tr. 8); nhãn MalwareBazaar, 2.647 Unknown = không strace; quy mô 20.274 Hash (ARM 5.599, MIPS 4.709,
   MIPSEL 5.491, x86 4.475); 12 tệp parquet (chuyển Bảng 2.1 lên); `description.xlsx`; đặc điểm: thời điểm thu tách
   biệt, image ARM OpenWrt 18.06, strace ARM rất ngắn (trung vị Mirai 34 so với 4.615 ở MIPS).
3. **Khái niệm lối tắt (shortcut learning)** vào 1.7 kèm nguồn: Arp [2]; Geirhos và cộng sự, Nature Machine
   Intelligence 2020 (cần kiểm trích dẫn).

Ưu tiên trung bình:
4. 1.2: `strace -f`; ba nguồn không đồng bộ thời gian; strace không có cột thời gian.
5. Định nghĩa ngoại tuyến / trực tuyến (chốt 1.1) đặt ở Chương 1.
6. Thay đổi phân bố (domain shift): 1 câu ở 1.7/1.8 (chuẩn bị cho báo nhầm sandbox 25% so với 0,67%).
7. 1.4: trọng số lớp; LightGBM/XGBoost xử lý giá trị thiếu.
8. 1.6: định nghĩa Nogueira/Jaccard nếu slide 30 giữ.
9. 1.1: 1 câu về Tsunami, Agent, Rudedevil.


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

**✅ Đã chốt 1.3 (20/12):**
- Ký hiệu: C_a^s = tập tên cột số của nguồn s trên kiến trúc a, sau làm sạch (strace: sau bỏ 23 cột cắt + chuẩn hóa
  tên). Hợp U^s = ∪_a C_a^s (bảng đầu vào); giao I^s = ∩_a C_a^s (cột có ở cả 4 kiến trúc).
- Bảng: strace 109 / 117 / 121 / 115, ∪ 133, ∩ 92; sar (cột số, tên gốc) 443 / 373 / 373 / 374, ∪ 500, ∩ 313;
  pcap 39 ở cả 4, ∪ = ∩ = 39. Số đặc trưng 3 × (133 + 500 + 39) = 2.016.
- Điền cột ∈ U \ C_a: strace = 0 (24 / 16 / 12 / 18 cột); sar = NaN (57 / 127 / 127 / 126 cột); pcap không cần.
- ∪ cho bảng chính; ∩ cho kiểm tra giữ lại một kiến trúc (bộ F = 92 × 3 = 276).
- Ghi chú sar: 500 / 313 theo tên gốc; sau làm sạch `filesystems[0].Iused` và `%Iused` trùng tên (giữ cả hai, hậu tố
  `_1`) → báo cáo đầy đủ ghi 499 / 312. Thống nhất 500 / 313.
- Miền giá trị từng cột chung giữa 4 kiến trúc: chuyển sang bước 7 (mới chắc strace: số nguyên 0–20).

**✅ Đã chốt 1.4 (20/12) — cách viết số:**
- Kiểm hình trong báo cáo ngắn: Hình 3.4 có cả "0.8" (chấm thập phân), "0,47" (phẩy thập phân), "1.000" (chấm hàng
  nghìn) trong 1 hình, nhãn "test"; Hình 3.1 "100.0%" cạnh "(1.865)", "tập test"; Hình 3.3 "0.85", chú thích tên
  biến `dong_thuan_da_tia`, nhãn "validation"; Hình 3.2 "0.25", "lgbm, SHAP trên test"; Hình 2.3 trục "1000" (không
  dấu hàng nghìn), "α = 0,0013" khác văn bản 0,00134. Hình 3.5 ổn.
- Đề xuất: (1) văn bản/bảng: phẩy thập phân, chấm hàng nghìn, ghi quy ước ở Danh mục ký hiệu; (2) giá trị gần 1 ghi
  4 chữ số (0,9997 / 1,0000); (3) vẽ lại hình theo quy ước, nhãn tiếng Việt (kiểm định, kiểm thử, LightGBM), bỏ tên biến
  code trong chú thích (script: `src/offline/fig_thesis.py`, `emu/sandbox/experiments/figures_20261104/make_figures.py`);
  (4) α viết thống nhất "α ≈ 0,00134 (ngay dưới 2/1.492)" ở văn bản, hình, slide; (5) slide áp cùng quy ước (slide 19,
  45 đang "1,000"). Tên đặc trưng trong Hình 3.2 giữ nguyên.

**Đề xuất 1.5 (20/12, chờ chốt) — ký hiệu p, π, α:**
- Vấn đề: báo cáo dùng p cho xác suất mô hình nhưng lại gọi π là "giá trị p thực nghiệm" → "p" hai nghĩa.
- Bảng ký hiệu (mục 1.8 + Danh mục ký hiệu): p = xác suất lớp Mirai của mô hình LightGBM ở một lần chấm, [0, 1];
  n = số lần chạy lành tính tập kiểm định được cùng mô hình chấm (pcap 1.491, strace 1.167); b = số lần trong n có
  điểm ≥ p; π = (1 + b)/(1 + n), điểm hiếm, [1/(1+n), 1]; π_min = π nhỏ nhất qua mọi lần chấm của 1 lần chạy;
  α = ngưỡng, báo động khi π ≤ α, α ≈ 0,00134 (ngay dưới 2/1.492).
- 3 câu kèm: π không phải xác suất là mã độc; trong conformal prediction π gọi là giá trị p thực nghiệm, báo cáo gọi
  "điểm hiếm" để tránh nhầm với p; với α đã chọn, π ≤ α ⇔ b = 0.
- Giữ ký hiệu π, α (khớp slide). Hỏi lại nhóm ý "Đổi ký hiệu ngưỡng → pi" của phản biện.

**Thảo luận 1.5 (20/12):** nhóm yêu cầu đổi π thành **n thường** và sửa luôn mục 1.8 báo cáo.
- Va chạm: n đang là số lần chạy so sánh (π = (1 + b)/(1 + n)). Phương án nếu dùng n: N (hoa) = số lần chạy so sánh,
  n = (1 + b)/(1 + N) = điểm hiếm, n_min, báo động khi n ≤ α.
- Lo ngại đã nêu: n hay được hiểu là "số lượng"; N/n chỉ khác hoa/thường. Phương án khác: r (rarity), giữ n là số lần chạy.
- Phạm vi sửa: báo cáo 1.8, Danh mục ký hiệu, 2.2.3, 2.2.5, Bảng 2.9, 2.11, Sơ đồ 2.5, Hình 2.3; slide 33, 36, 37, 38,
  54; code giữ tên biến `pi` (ghi 1 dòng trong báo cáo).
- Chờ nhóm chốt ký hiệu (N/n hay r) rồi mới sửa 1.8.

**Thảo luận 1.5, lượt 2 (20/12):**
- Ký hiệu thay π: đề xuất **r** (rarity); loại q (phân vị/q-value), p̂ (dính p), s (lẫn với score). Bộ ký hiệu:
  p, n, b, r = (1 + b)/(1 + n), r_min, α; báo động khi r ≤ α. Chờ chốt.
- Nguyên tắc (nhóm đề xuất, Claude đồng ý): mọi ví dụ trong slide/báo cáo là **lát cắt từ thí nghiệm**, ghi nguồn
  (tệp + run_id / Hash) và lệnh tái lập trong phụ lục; script in ra đúng con số. Ví dụ đã là số thật: Mirai
  `0a12a110` pcap-20 (p = 0,8057, b = 11); lượt `mipsel-2-20261103052117-001b26c1` (Bảng 2.9); mẫu `ab6c9f36`.
  Ví dụ bịa phải thay: "n = 4, điểm 0,1/0,3/0,7/0,95, p = 0,8" (mục 1.8, slide 54).
- Trình bày: mục 1.8 = hình "thước lành tính" vẽ từ số thật (1.491 điểm lành tính của pcap-20, đặt p = 0,8057,
  tô b = 11, r = 12/1.492) + bảng ví dụ thật; mục 2.2.3 = mã giả Thuật toán 2.1 (chọn α: r_min theo lần chạy, bỏ
  chính lần chạy khi so, k = ⌊1% × 1.491⌋ = 14, α liền dưới giá trị thứ k+1) và Thuật toán 2.2 (quyết định khi chạy),
  trỏ tới `stream_policy.alpha_for_rate`, `Tail.pi_loo`. Chờ chốt.

**Thảo luận 1.5, lượt 3 (20/12) — hình "thước lành tính":**
- Hình nhóm gửi (minh họa vẽ tay/AI): ~38 chấm rải đều 0–1, 11 chấm bên phải chiếm ~1/3 trục → gợi ý ~30% lành tính
  có điểm ≥ p, **trái ngược** r ≈ 0,8%. Không phải số thật; thiếu α và điều kiện báo động (b = 0); "khoảng 0,80%
  lần chạy có điểm ≥ p" chưa chính xác (11/1.491 = 0,74%; 0,80% là sau khi cộng 1 ở tử và mẫu).
- Phân bố thật pcap-20 (1.491 điểm): trung vị 0,0; 75% ≤ 0,0002; 138 điểm ≥ 0,1; 36 ≥ 0,5; 11 ≥ 0,8057;
  cao nhất 0,9936.
- Bản nháp Claude (vẽ từ số thật, chưa đưa vào repo): (a) đường "số lần chạy lành tính có điểm ≥ x" theo x, thang log,
  đánh dấu p = 0,8057 → b = 11 → r ≈ 0,0080 > α, và vùng p > 0,9936 → b = 0 → báo động; (b) phóng to 0,70–1,00
  thấy từng điểm, mũi tên b = 11.
- Đã kiểm lại ví dụ slide 36 từ parquet gốc: mẫu `0a12a110…` (ARM, tập kiểm định, Mirai): pcap-1 p = 0,59431
  (b = 98), pcap-2 0,57115 (94), pcap-20 0,80567 (11), pcap-50 0,99965 (0) — khớp.

**Thảo luận 1.5, lượt 4 (20/12) — trình bày bằng bảng (dòng = lần chạy/Hash, cột = 16 mô hình):**
- Hằng số: α ≈ 0,00134 (1 số cho 16 mô hình); mỗi mô hình h: n_h và tập điểm lành tính S_h.
- Theo ô: p_h = xác suất thuần của mô hình; b_h, r_h phải tính (cần S_h); ô trống khi lần chạy ngắn không đủ mốc
  strace. Kết quả dòng: r_min = min theo cột, báo động nếu r_min ≤ α.
- Tương đương với α hiện tại: r ≤ α ⇔ b = 0 ⇔ **p_h > t_h** với t_h = điểm lành tính cao nhất của mô hình h. Bảng chỉ
  cần dòng hằng số t_h + ô p_h (tô ô p_h > t_h). Chỉ đúng với α này; đổi mục tiêu báo nhầm thì phải tính lại b, r.
- t_h (bundle bo100_nosar): pcap-1 0,9999; pcap-2 0,9971; pcap-5 0,9909; pcap-10 0,9980; pcap-20 0,9936;
  pcap-50 0,9988; strace-1 0,9996; strace-2 0,9991; strace-5 0,9991; strace-10 0,9997; strace-20 0,9995;
  strace-50 0,9999; strace-100 0,9997; strace-200 0,9989; strace-500 0,0142; strace-1000 0,0041.

**Sửa thuật ngữ 1.5 (20/12) — không pha trộn:** "điểm lành tính" ở các lượt trên là **sai từ**. Code
(`src/offline/exp_stream.py` dòng 186, 195–197): `p = model.proba(X, MIRAI)`; tập so sánh = các giá trị p đó của lần
chạy nhãn Benign. Thống nhất:
- p_h(x) = **xác suất Mirai** mô hình h dự đoán cho lần chạy x.
- S_h = xác suất Mirai của các lần chạy lành tính tập kiểm định (n_h phần tử); b = số phần tử S_h ≥ p;
  r = (1 + b)/(1 + n_h) (độ hiếm).
- t_h = max S_h = xác suất Mirai lớn nhất mô hình h gán cho một lần chạy lành tính (pcap-20: 0,9936).
- Báo động: p_h > t_h (tương đương r ≤ α với α hiện tại).
- Không dùng chữ "điểm" cho p, S_h, t_h. Hình nháp: đổi "Điểm x" → "Xác suất Mirai x".

**Bảng nháp 1.5 (20/12): dòng = lần chạy tập kiểm định, cột = 16 mô hình, ô = xác suất Mirai p_h**

Tính lại p_h cho toàn bộ 2.670 lần chạy kiểm định (1.491 Benign, 1.179 Mirai) bằng `stream_features` + bundle
`bo100_nosar` (script nháp `scratchpad/tbl/val_probs.py`, chưa đưa vào repo). Kết quả: báo nhầm **10/1.491**, phát hiện
**1.076/1.179** — khớp `shortcut/alarm_val.csv`; mọi p_h của lần chạy lành tính trùng khớp phần tử trong S_h.
Tương đương "r ≤ α ⇔ p_h > t_h" đúng ở **35.117/35.117** lần chấm (với lần chạy lành tính kiểm định: t_h tính khi bỏ
chính lần chạy đó).

| Lần chạy | KT | Nhãn | pcap-1 | pcap-2 | pcap-5 | pcap-10 | pcap-20 | pcap-50 | strace-1 | strace-2 | strace-5 | strace-10 | strace-20 | strace-50 | strace-100 | strace-200 | strace-500 | strace-1000 | Kết quả |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| **t_h** | | | 0,999941 | 0,9971 | 0,9909 | 0,9980 | 0,9936 | 0,9988 | 0,999617 | 0,999142 | 0,999113 | 0,999700 | 0,999506 | 0,999939 | 0,999731 | 0,9989 | 0,0142 | 0,0041 | |
| 0a12a110 | ARM | Mirai | 0,5943 | 0,5711 | 0,1613 | 0,4728 | 0,8057 | **0,999646*** | 0,9935 | **0,999720** | **0,999989** | **0,999983** | **0,999994** | **0,999994** | **1,000000** | **1,000000** | **1,000000** | **1,000000** | báo động |
| 01233770 | MIPS | Mirai | **0,999989** | **0,999993** | **0,999985** | **0,999999** | **0,999997** | **1,000000** | **0,999958** | **0,999975** | **1,000000** | **1,000000** | **1,000000** | **0,999998** | **0,999999** | **1,000000** | **1,000000** | **1,000000** | báo động |
| 03451da0 | ARM | Mirai | 0,4930 | 0,6893 | 0,4509 | 0,1867 | 0,1919 | 0,5845* | — | — | — | — | — | — | — | — | — | — | không báo |
| 00cabfa8 | x86 | Benign | 0,0040 | 0,0002 | 0,0000 | 0,0000 | 0,0000 | 0,0000* | 0,0001 | 0,0000 | 0,0000 | 0,0000 | 0,0000 | 0,0000 | 0,0000 | 0,0000 | 0,0000 | 0,0000 | không báo |
| 2afcc732 | ARM | Benign | 0,3466 | 0,5002 | 0,2499 | **0,9980** | 0,9655 | **0,9988*** | — | — | — | — | — | — | — | — | — | — | báo động |

- In đậm = lần chấm gây báo động. `*` = chấm lúc kết thúc lần chạy trên toàn bộ dữ liệu đã có (ít hơn mốc).
  `—` = không chấm (strace ≤ 119 dòng nên không còn dữ liệu sau khi bỏ 100 lời gọi đầu).
- `2afcc732` (lành tính, báo nhầm): chính nó là lần chạy có xác suất Mirai cao nhất ở pcap-10 (0,9980 = t_h) và pcap-50;
  khi bỏ nó ra, ngưỡng pcap-10 còn 0,9886 → p > ngưỡng → báo nhầm. Cơ chế này giải thích 10 lần báo nhầm trên tập kiểm định.
- Phát hiện thêm: cả **103 lần chạy Mirai bị bỏ sót đều không có lần chấm strace nào** (strace ≤ 119 dòng); 99/103 là ARM.
- Lưu ý định nghĩa S_h của strace: luôn n_h = 1.167 phần tử ở mọi mốc; lần chạy ngắn hơn mốc được chấm trên toàn bộ
  dòng có (như bảng tiền tố lúc huấn luyện).
- Vấn đề trình bày: xác suất gần 1 phải ghi 6 chữ số mới so được với t_h; bảng 19 cột cần trang ngang hoặc tách 2 bảng
  (pcap 6 cột, strace 10 cột).

**Diễn giải từng dòng (20/12, nhóm chưa hiểu cách tính) — đề xuất làm khung cho mục 1.8:**
1. Chuẩn bị (1 lần): 16 mô hình theo mốc → cho mỗi mô hình chấm 1.491 lần chạy lành tính kiểm định → t_h = xác suất
   Mirai lớn nhất (pcap-20: 0,9936).
2. Chấm 1 ô (lần chạy `0a12a110`, ARM, 26 dòng pcap, 66.891 dòng strace): (a) lấy N dòng đầu (strace: sau khi bỏ 119
   dòng); (b) mean/std/max từng cột (pcap 39 cột → 117 số; vd `Tot size` 20 dòng → 327,22 / 19,65 / 342; strace 133
   loại → 399 số); (c) mô hình mốc N → p; (d) so p với t_h. pcap-20: 0,8057 < 0,9936 không báo; pcap-50 (chỉ 26 dòng,
   chấm lúc kết thúc trên cả 26 dòng): 0,999646 > 0,9988 báo; strace-1: 0,9935 < 0,999617; strace-2: 0,999720 >
   0,999142 báo.
3. Kết luận dòng: ≥ 1 ô có p > t_h → báo động, tại lần chấm vượt ngưỡng sớm nhất.
4. Công thức r, α đưa vào cuối như cách viết tương đương: b = 11 → r = 12/1.492 ≈ 0,0080; α ngay dưới 2/1.492 → chỉ
   b = 0 (p > t_h) mới ≤ α.

**Làm rõ (20/12):** S_h, t_h chỉ lấy từ **1.491 Hash Benign của tập kiểm định** (`exp_stream.py` dòng 195–197,
`neg = y == BENIGN`). 1.179 Hash Mirai kiểm định chỉ để đo phát hiện; họ khác không tham gia; không dùng tập huấn luyện
(mô hình đã thấy → lạc quan) và tập kiểm thử (giữ kín). Strace: 1.167/1.491 Hash có > 119 dòng. Trong bộ dữ liệu 1 Hash
= 1 lần chạy → báo cáo viết "Hash lành tính của tập kiểm định" thay "lần chạy lành tính" (liên quan 1.6); "lần chạy"
dùng cho sandbox (1 Hash có thể chạy nhiều lần).

**Bảng nháp kiểu "dòng = Hash, nhóm theo mô hình" (20/12, nhóm đề xuất):** mỗi nhóm = 1 mô hình; phần "Thước" là các
Hash Benign kiểm định có xác suất Mirai cao nhất (hạng 1 = t), phần "Chấm" là các Hash ví dụ.

**Nhóm pcap-20** — S = xác suất Mirai của 1.491 Hash Benign tập kiểm định; t = max S = 0,9936

| Phần | Hash | Nhãn | Số dòng dùng | Xác suất Mirai p | b (số Hash Benign có p ≥ p này) | r = (1+b)/(1+n) | p > t ? |
|---|---|---|---|---|---|---|---|
| Thước (hạng 1) | b7c3fd46 | Benign | 20 | 0,9936 | — | — | — |
| Thước (hạng 2) | 05243ee6 | Benign | 20 | 0,9872 | — | — | — |
| Thước (hạng 3) | 2afcc732 | Benign | 20 | 0,9655 | — | — | — |
| Thước | … 1.488 Hash Benign khác | Benign | | < 0,9655 | | | |
| Chấm | 0a12a110 | Mirai | 20 | 0,8057 | 11 | 12/1.492 = 0,0080 | không |
| Chấm | 01233770 | Mirai | 20 | 0,999997 | 0 | 1/1.492 = 0,0007 | **có → báo** |
| Chấm | 03451da0 | Mirai | 20 | 0,1919 | 97 | 98/1.492 = 0,0657 | không |
| Chấm | 00cabfa8 | Benign | 20 | 0,0000 | 822 (bỏ chính nó) | 823/1.492 = 0,5516 | không |
| Chấm | 2afcc732 | Benign | 20 | 0,9655 | 2 (bỏ chính nó) | 3/1.492 = 0,0020 | không |

**Nhóm strace-2** — S = xác suất Mirai của 1.167 Hash Benign tập kiểm định; t = max S = 0,999142

| Phần | Hash | Nhãn | Số dòng dùng | Xác suất Mirai p | b (số Hash Benign có p ≥ p này) | r = (1+b)/(1+n) | p > t ? |
|---|---|---|---|---|---|---|---|
| Thước (hạng 1) | a0219588 | Benign | 2 | 0,999142 | — | — | — |
| Thước (hạng 2) | e492f1da | Benign | 2 | 0,9983 | — | — | — |
| Thước (hạng 3) | 4ac7c004 | Benign | 2 | 0,9956 | — | — | — |
| Thước | … 1.164 Hash Benign khác | Benign | | < 0,9956 | | | |
| Chấm | 0a12a110 | Mirai | 2 | 0,999720 | 0 | 1/1.168 = 0,0009 | **có → báo** |
| Chấm | 01233770 | Mirai | 2 | 0,999975 | 0 | 1/1.168 = 0,0009 | **có → báo** |
| Chấm | 03451da0 | Mirai | — | không chấm | | | |
| Chấm | 00cabfa8 | Benign | 2 | 0,0000 | 532 (bỏ chính nó) | 533/1.168 = 0,4563 | không |
| Chấm | 2afcc732 | Benign | — | không chấm | | | |

- Ghi chú: `b7c3fd46` (hạng 1 pcap-20) chính là 1 trong 10 Hash Benign bị báo nhầm (khi chấm nó, bỏ nó ra thì b = 0).
  `2afcc732` vừa ở phần Thước (hạng 3) vừa ở phần Chấm → b = 2 sau khi bỏ chính nó.
- Cần sửa trình bày: p rất nhỏ hiển thị "0,0000" nhưng b = 822 → ghi dạng 3·10⁻⁵ cho p < 0,0001.

**Làm rõ cột và b (20/12):**
- "Số dòng dùng" → đổi tên **"Dữ liệu đã dùng"**: pcap = N cửa sổ 10 gói đầu (ít hơn thì dùng hết, vd 26); strace =
  N dòng sau khi bỏ 119 dòng (strace-2 = dòng 120–121).
- b bằng lời: số Hash lành tính của tập kiểm định mà mô hình này chấm xác suất Mirai cao bằng hoặc cao hơn Hash đang xét.
  Ký hiệu: b = #{ x ∈ B_h, x ≠ y : p_h(x) ≥ p_h(y) }, B_h = Hash Benign kiểm định có dữ liệu cho mô hình h, |B_h| = n_h.
- Ví dụ pcap-20, `0a12a110`, p = 0,8057: các giá trị ≥ p: 0,8147; 0,8250; 0,8341; 0,8428; 0,8657; 0,8957; 0,9217;
  0,9260; 0,9655; 0,9872; 0,9936 → b = 11; r = 12/1.492 ≈ 0,0080. b = 0 ⇔ p_h(y) > t_h ⇔ báo động.

**t_h có mâu thuẫn với r = (1 + b)/(1 + 1.491) không? (20/12):** không. r là phương pháp tổng quát; "p > t_h" là hệ quả
của α hiện tại (chỉ b = 0 qua). Kiểm 35.117/35.117 lần chấm khớp. Đổi mục tiêu thì tách ra (tính lại trên kiểm định):
1% → α 0,001340, b ≤ 0 / 0 (pcap/strace), báo nhầm 10/1.491, phát hiện 1.076/1.179; 2% → α 0,003351, b ≤ 3 / 2,
28/1.491, 1.096/1.179; 5% → α 0,006849, b ≤ 9 / 6, 72/1.491, 1.108/1.179. Nhất quán: viết **p > t_h** (không ≥) vì b
đếm "≥"; Hash Benign kiểm định thì t_h = max của các Hash khác, mẫu số giữ 1 + n. Báo cáo: trình bày r, α là phương
pháp + 1 câu tương đương "p > t_h"; bảng nhóm theo mô hình dùng t_h.

**Dự thảo mục 1.8 (20/12, chờ duyệt) — lý thuyết; r, α là định nghĩa; bảng t_h ở 2.2.3 chỉ minh họa:**

> ### 1.8 Ngưỡng báo động hiệu chỉnh trên dữ liệu lành tính
> Ở phần trực tuyến, mỗi Hash được chấm nhiều lần, mỗi lần bằng một trong 16 mô hình theo mốc quan sát (mục 2.2.2).
> Một lần chấm là một lần mô hình h nhận đặc trưng của Hash y và cho ra xác suất Mirai p_h(y). Báo động khi p vượt một
> ngưỡng cố định như 0,5 có hai vấn đề: cùng một giá trị p ở hai mô hình khác nhau có thể ứng với tỉ lệ báo nhầm khác
> nhau trên dữ liệu lành tính; và mỗi lần chấm thêm là thêm một cơ hội báo nhầm, nên tỉ lệ báo nhầm tính trên cả Hash
> cao hơn tỉ lệ của từng lần chấm.
>
> Để đưa 16 mô hình về cùng một thang, đồ án so p với các Hash lành tính đã biết, chấm bằng cùng mô hình. Gọi B_h là
> tập Hash lành tính của tập kiểm định có dữ liệu cho mô hình h, n_h = |B_h|. Độ hiếm của lần chấm:
> r = (1 + b) / (1 + n_h), với b = #{ x ∈ B_h, x ≠ y : p_h(x) ≥ p_h(y) }.
> b là số Hash lành tính mà mô hình h chấm xác suất Mirai cao bằng hoặc cao hơn Hash đang xét; x ≠ y: khi Hash đang xét
> thuộc B_h thì không đếm chính nó. [Bảng ký hiệu p_h(y), B_h, n_h, b, r, r_min(y), α.]
>
> r càng nhỏ thì p càng hiếm gặp ở dữ liệu lành tính; nhỏ nhất là 1/(1 + n_h) khi b = 0. r không phải xác suất Hash là
> mã độc. Trong conformal prediction, r được gọi là giá trị p thực nghiệm [19]; báo cáo gọi là độ hiếm để tránh nhầm
> với xác suất p. Cách làm này đã được dùng trong phân loại mã độc [9].
>
> Ví dụ (thí nghiệm của nhóm, Phụ lục …): mô hình pcap-20, n = 1.491; Hash Mirai 0a12a110 có p = 0,8057; 11 Hash lành
> tính có xác suất Mirai ≥ 0,8057, nên b = 11, r = 12/1.492 ≈ 0,0080.
>
> Quy tắc báo động: báo động ngay ở lần chấm đầu tiên có r ≤ α. Vì chỉ cần một lần chấm vượt ngưỡng, α được chọn trên
> r_min của từng Hash lành tính tập kiểm định: α lớn nhất sao cho số Hash lành tính có r_min ≤ α không vượt quá τ = 1%
> số Hash lành tính (Thuật toán 2.1, mục 2.2.3). Tăng α thì báo động sớm hơn, phát hiện nhiều hơn nhưng báo nhầm cũng
> tăng; giảm α thì ngược lại.
>
> Hệ quả với α của đồ án (mục 2.2.3): α ≈ 0,00134 nằm ngay dưới 2/1.492, nên r ≤ α chỉ khi b = 0, tương đương báo động
> khi p_h(y) > t_h, t_h là xác suất Mirai cao nhất mô hình h gán cho một Hash lành tính tập kiểm định. Bảng 2.x (mục
> 2.2.3) dùng dạng t_h để minh họa; công thức r, α mới là định nghĩa.

Thay đổi so với bản cũ: π → r; "điểm" → "xác suất Mirai"; "lần chạy lành tính" → "Hash lành tính của tập kiểm định";
b có ký hiệu và x ≠ y; chọn α theo r_min; thêm bảng ký hiệu, câu "r không phải xác suất", câu hệ quả p_h > t_h; bỏ ví
dụ bịa n = 4, thay số thật.

**Dự thảo 1.8, bản 2 (20/12, theo yêu cầu: tổng quát, làm bật thang chung là tỉ lệ thay ngưỡng xác suất cố định):**

> ### 1.8 Ngưỡng báo động hiệu chỉnh trên dữ liệu lành tính
> Trong phát hiện trực tuyến, mỗi Hash được chấm nhiều lần bởi nhiều mô hình, mỗi mô hình cho ra một xác suất Mirai p.
> Đặt một ngưỡng cố định trên xác suất (ví dụ p ≥ 0,5) không phù hợp vì hai lý do: thang xác suất của các mô hình không
> tương đương — cùng một giá trị p, mô hình này hiếm khi gán cho dữ liệu lành tính, mô hình kia thì thường xuyên; và
> ngưỡng xác suất không cho biết trước tỉ lệ báo nhầm sẽ là bao nhiêu.
>
> Đồ án thay thang xác suất bằng một thang tỉ lệ chung. Với mỗi mô hình h, chọn một tập tham chiếu B_h gồm n_h Hash
> lành tính đã biết nhãn (tập kiểm định), chấm bằng chính mô hình đó. Một xác suất p được quy đổi thành độ hiếm
> r = (1 + b) / (1 + n_h), với b là số Hash trong B_h có xác suất Mirai lớn hơn hoặc bằng p.
> Như vậy r xấp xỉ tỉ lệ dữ liệu lành tính bị mô hình chấm cao bằng hoặc hơn p — một đại lượng có cùng ý nghĩa ở mọi
> mô hình, bất kể thang xác suất riêng của từng mô hình. r càng nhỏ, kết quả chấm càng hiếm gặp ở dữ liệu lành tính;
> r không phải xác suất là mã độc. Đây là giá trị p thực nghiệm trong phương pháp dự đoán phù hợp (conformal
> prediction) [19], đã được áp dụng trong phân loại mã độc [9].
>
> Trên thang chung này, hệ thống dùng một ngưỡng α duy nhất cho mọi mô hình và báo động khi r ≤ α. Vì r là tỉ lệ, α
> được chọn trực tiếp theo tỉ lệ báo nhầm chấp nhận được: trên tập kiểm định, α là giá trị lớn nhất sao cho tỉ lệ Hash
> lành tính bị báo động — tính trên tất cả các lần chấm của mỗi Hash — không vượt quá mục tiêu (1%). α lớn hơn thì
> phát hiện sớm và nhiều hơn nhưng báo nhầm tăng; α nhỏ hơn thì ngược lại. Cách tính cụ thể và giá trị α của đồ án
> trình bày ở mục 2.2.3.

Chuyển sang 2.2.3: bảng ký hiệu chi tiết, điều kiện x ≠ y, ví dụ số, câu tương đương p > t_h, mã giả, bảng minh họa.
Bản 1 (ở trên) giữ để tham khảo, thay bằng bản 2 nếu được duyệt.

**Dự thảo 1.8, bản 3 (20/12) — nhóm nhắc: đây là Chương 1, người đọc chưa biết Chương 2.** Chỉ dùng khái niệm đã có
ở 1.1–1.7 (Hash, mô hình phân loại, tập huấn luyện/kiểm định/kiểm thử, tỉ lệ báo nhầm); không nhắc 16 mô hình, mốc,
lần chấm.

> ### 1.8 Ngưỡng báo động hiệu chỉnh trên dữ liệu lành tính
> **Bài toán chọn ngưỡng.** Mô hình phân loại cho mỗi mẫu một xác suất p thuộc lớp mã độc; để quyết định báo động hay
> không cần một ngưỡng. Ngưỡng quyết định hai loại sai đối nghịch: báo nhầm và bỏ sót. Trong giám sát an ninh, báo nhầm
> phải giữ dưới một mức cho trước vì mỗi cảnh báo sai tốn công người kiểm tra.
>
> **Hạn chế của ngưỡng đặt trên xác suất** (vd p ≥ 0,5): (1) xác suất của mô hình học máy không nhất thiết khớp tần
> suất thực tế nên từ ngưỡng không suy ra được tỉ lệ báo nhầm; (2) các mô hình khác nhau có thang xác suất khác nhau;
> (3) khi một mẫu được kiểm tra nhiều lần, mỗi lần thêm một cơ hội báo nhầm.
>
> **Quy đổi xác suất thành tỉ lệ.** Lấy tập tham chiếu n mẫu lành tính đã biết nhãn, không dùng khi huấn luyện, cho mô
> hình chấm. Mẫu mới có xác suất p: b = số mẫu tham chiếu có xác suất ≥ p; r = (1 + b)/(1 + n). r xấp xỉ tỉ lệ mẫu
> lành tính bị chấm cao bằng hoặc hơn mẫu đang xét (vị trí của p trên phân bố xác suất của dữ liệu lành tính). +1 tính cả
> chính mẫu mới nên r > 0. Giá trị p thực nghiệm trong conformal prediction [19]; đã dùng trong phân loại mã độc [9]. r
> không phải xác suất mẫu là mã độc.
>
> **Tính chất làm r thành thang đo chung.** Nếu mẫu mới là lành tính và cùng phân bố với tập tham chiếu thì
> P(r ≤ α) ≤ α với mọi α [19]: ngưỡng trên r chính là tỉ lệ báo nhầm của một lần kiểm tra, bất kể mô hình. Nhiều mô hình
> dùng chung một α; báo động khi r ≤ α. Kiểm tra nhiều lần: α chọn trên tập kiểm định sao cho tỉ lệ mẫu lành tính bị
> báo ở ít nhất một lần không vượt mức cho phép. Đánh đổi α. Tính chất chỉ đúng khi dữ liệu lành tính lúc vận hành cùng
> phân bố với tập tham chiếu; môi trường thay đổi thì báo nhầm thực tế có thể cao hơn α.
>
> Cách áp dụng và giá trị α cụ thể: mục 2.2.3.

Ghi chú: P(r ≤ α) ≤ α là tính chất chuẩn của giá trị p conformal (cần trích đúng chương/định lý trong [19] khi viết);
câu về thay đổi phân bố giải thích trước khoảng cách 0,67% (kiểm định) và 25% (sandbox).

**✅ Đã chốt 1.5, 1.6 (20/12) — bước 1 hoàn tất:**
- 1.5 ký hiệu: p (xác suất lớp mã độc; phần trực tuyến = lớp Mirai), n (1.491 pcap / 1.167 strace), b, r = tỉ lệ vượt
  (thay π / điểm hiếm / độ hiếm), r_min, α, τ (= 1%, mới), t_h (chỉ minh họa 2.2.3). Slide: π → r.
- 1.6: mẫu = tệp ELF; Hash = SHA-256, đơn vị chia và đánh giá ngoại tuyến, dùng khi nói bộ dữ liệu (1 Hash = 1 lần
  chạy); lần chạy = chỉ sandbox; lần chấm = 1 lần mô hình theo mốc cho xác suất.

### 1.2-bis. Căn cứ cho bảng bí danh và quy tắc cắt (20/12)

**Nguồn 1 — tài liệu của tác giả bộ dữ liệu (`description.xlsx`, sheet `strace`):** mỗi cặp trong bảng bí danh có
**cùng một dòng mô tả** và cùng trích [4] = syscalls(2) Linux manual page. Ví dụ `Call_openat` / `Call_open`: "open and
possibly create a file"; `Call_set_tls`: "manipulate thread-local storage information (arm-only)" /
`Call_set_thread_area`: "manipulate thread-local storage information". Sheet `Reference` còn trích [5], [6] (thư glibc về
`clock_gettime` 32 bit và `clock_nanosleep_time64`), tức tác giả biết các biến thể `_time64`. Nhưng tác giả **không**
chuẩn hóa tên (dữ liệu phát hành giữ tên gốc) và **không** nói nên gộp. File mô tả có lỗi nhỏ: mô tả `Call_mmap` bị
lặp chữ; `Call_stat` dùng mô tả của lệnh stat(1) thay vì lời gọi stat(2).

**Nguồn 2 — Linux man-pages** (đọc từ bản sao `github.com/mkerrisk/man-pages`, nhánh master; man7.org bị chặn trong môi
trường này, cần đối chiếu lại khi trích vào báo cáo):

| Biến thể → tên chung | Trích nguyên văn | Trang |
|---|---|---|
| `openat → open` | "The openat() system call operates in exactly the same way as open(), except for the differences described here." | open(2) |
| `unlinkat → unlink` | "The unlinkat() system call operates in exactly the same way as either unlink() or rmdir(2) …" | unlink(2) |
| `pipe2 → pipe` | "If flags is 0, then pipe2() is the same as pipe()." | pipe(2) |
| `inotify_init1 → inotify_init` | "If flags is 0, then inotify_init1() is the same as inotify_init()." | inotify_init(2) |
| `umount2 → umount` | "umount() and umount2() remove the attachment of the (topmost) filesystem mounted on target." | umount(2) |
| `epoll_pwait → epoll_wait` | "The following epoll_pwait() call … is equivalent to atomically executing the following calls: … pthread_sigmask(…); ready = epoll_wait(…)" | epoll_wait(2) |
| `mmap2 → mmap` | "The mmap2() system call provides the same interface as mmap(2), except that the final argument specifies the offset into the file in 4096-byte units" | mmap2(2) |
| `_llseek → lseek` | "The _llseek() system call repositions the offset of the open file description … to the value (offset_high << 32) \| offset_low" | llseek(2) |
| `_newselect → select` | "there is a __NR__newselect that corresponds directly to sys_select()" | syscalls(2) |
| `ugetrlimit → getrlimit` | "In Linux 2.4, a new version of getrlimit(2) appeared, with the old and the new kernel routines being named sys_old_getrlimit() (slot __NR_getrlimit) and sys_getrlimit() (slot __NR_ugetrlimit)." | syscalls(2) |
| `set_tls → set_thread_area` | **Không có câu nói tương đương.** syscalls(2) chỉ ghi set_tls "ARM OABI/EABI only"; set_thread_area(2) không nhắc set_tls. Căn cứ duy nhất: cùng mô tả trong `description.xlsx` | syscalls(2) |
| `fstatat → fstat` | **Đáng nghi:** "The fstatat() system call is a more general interface for accessing file information which can still provide exactly the behavior of each of stat(), lstat(), and fstat()." → fstatat có thể ứng với stat, lstat **hoặc** fstat; gán vào fstat là một lựa chọn, không có căn cứ | stat(2) |
| Quy tắc cắt `rt_` | "with the addition of real-time signals in Linux 2.2 … a new system call, rt_sigaction(), was added to support an enlarged sigset_t type" | sigaction(2) |
| Quy tắc cắt `64` | "The original Linux fcntl() system call was not designed to handle large file offsets … Consequently, an fcntl64() system call was added in Linux 2.4." | fcntl(2) |
| Quy tắc cắt `64` (stat) | "three successive versions of stat(): sys_stat() …, sys_newstat() …, and sys_stat64() … on 32-bit platforms such as i386" | stat(2) |
| Quy tắc cắt `_time64` | Chưa tìm được câu trong man-pages; tác giả bộ dữ liệu trích [5], [6] (thư glibc) | description.xlsx |

**Nguồn 3 — bài báo:** chưa tìm được bài báo nào chuẩn hóa tên lời gọi giữa các kiến trúc theo cách này; chưa đọc
toàn văn bài báo của tác giả bộ dữ liệu [5] trong báo cáo. Không khẳng định là có hay không.

**Lập luận (đề xuất đưa vào báo cáo):** đặc trưng chỉ **đếm số lần gọi**, không dùng đối số. Các biến thể chỉ khác ở
(a) phiên bản ABI cho số 64 bit trên máy 32 bit (`fcntl64`, `stat64`, `_llseek`, `mmap2`, `_time64`), (b) thêm tham số
tùy chọn mà khi để mặc định thì giống bản gốc (`openat`, `unlinkat`, `pipe2`, `inotify_init1`, `umount2`,
`epoll_pwait`), (c) tên riêng của một kiến trúc (`set_tls` của ARM). Chọn biến thể nào là do thư viện C và kiến trúc
quyết định, không phải do chương trình, nên coi là cùng một hành vi khi đếm.

**Còn phải chốt:** (i) `set_tls → set_thread_area`: ✅ đã chốt (xem dưới); (ii) `fstatat → fstat`: ✅ đã chốt (xem dưới; bỏ ý "không
có căn cứ" ở bản trước).

**Đo ảnh hưởng `fstatat → fstat` (20/12):** `Call_fstatat64` chỉ có ở ARM; trong 4.904 Hash ARM chỉ **2 Hash** (đều
Generic) có giá trị > 0; mọi Benign, Mirai đều = 0. Đổi sang `stat` chỉ làm đổi số đếm của 2/17.023 mẫu. Đề xuất: giữ
nguyên, ghi 1 câu hạn chế kèm con số này.

**Lý do chọn `fstatat → fstat` (20/12, theo yêu cầu: phải có lý do, không ghi "không có căn cứ"):**
1. glibc, `sysdeps/unix/sysv/linux/fstat64.c` (bminor/glibc, nhánh master, đọc 20/12): với "All kABIs with non-LFS
   support and with old 32-bit time_t support e.g. arm, csky, i386, …", `fstat()` được cài bằng
   `__fstatat64_time64 (fd, "", buf, AT_EMPTY_PATH)`; hàm này gọi `statx` hoặc syscall `fstatat64`
   (`fstatat64.c`). ⇒ `fstatat64` trên ARM thường là `fstat()` của chương trình. Khớp việc `Call_fstatat64` chỉ có
   ở ARM (MIPS, MIPSEL, x86 không có cột này).
2. `description.xlsx`: `Call_fstatat64` = `Call_fstat` = "get file status"; `Call_stat` mô tả khác.
3. Nhất quán với họ `-at`: `openat → open`, `unlinkat → unlink`.
- Giới hạn: không có đối số nên không kiểm từng lần gọi; chưa biết libc của 2 mẫu Generic; ảnh hưởng 2/4.904 mẫu ARM.
- Trích nguồn khi viết vào báo cáo: [G1], [G2], [D1] (xem danh mục nguồn bên dưới).
- Câu dự thảo cho báo cáo: "`fstatat64` được quy về `fstat` vì trên ARM 32 bit, glibc thực hiện `fstat()` bằng
  `fstatat64(fd, "", …, AT_EMPTY_PATH)` [glibc, fstat64.c], và tài liệu bộ dữ liệu mô tả hai lời gọi như nhau. Do dữ
  liệu không ghi đối số, không kiểm được từng lần gọi; lời gọi này chỉ xuất hiện ở 2/4.904 mẫu ARM."
- ✅ **Đã chốt (20/12):** giữ `fstatat → fstat`, dùng nguyên câu dự thảo trên.

**Lý do chọn `set_tls → set_thread_area` (20/12):**
- glibc (bminor/glibc, master, đọc 20/12), macro `TLS_INIT_TP` (đặt TLS lúc khởi động):
  ARM `sysdeps/unix/sysv/linux/arm/tls.h` dòng 35 `INTERNAL_SYSCALL_CALL (set_tls, (tcbp))`;
  MIPS `sysdeps/mips/nptl/tls.h` dòng 117 `INTERNAL_SYSCALL_CALL (set_thread_area, …)`;
  i386 `sysdeps/i386/nptl/tls.h` dòng 193 `INTERNAL_SYSCALL_CALL (set_thread_area, …)`.
- Dữ liệu: lời gọi thứ 2 của 100% Benign là `set_tls` (ARM) / `set_thread_area` (MIPS, MIPSEL, x86)
  (`audit/10_startup_tls.csv`). `description.xlsx`: cùng mô tả, `set_tls` ghi thêm "(arm-only)".
- Câu dự thảo: "`set_tls` (chỉ có trên ARM) được quy về `set_thread_area` vì cả hai là lời gọi mà thư viện C dùng để
  thiết lập vùng nhớ riêng của luồng (TLS) khi chương trình khởi động: glibc gọi `set_tls` trên ARM và
  `set_thread_area` trên MIPS, x86 [glibc, `TLS_INIT_TP` trong `tls.h` của từng kiến trúc]. Trong dữ liệu, hai lời gọi
  này cùng đứng ở vị trí thứ hai của 100% mẫu lành tính trên kiến trúc tương ứng."
- Ghi chú: chuẩn hóa cặp này giúp thấy "dấu vân tay khởi động" là cùng một dấu hiệu trên 4 kiến trúc.
- ✅ **Đã chốt (20/12):** dùng nguyên câu dự thảo, kèm trích nguồn [G3], [D1] và `audit/10_startup_tls.csv` (xem danh mục nguồn bên dưới).

### Danh mục nguồn cần thêm vào tài liệu tham khảo (dùng cho mục 1.2)

Ghim theo commit để người đọc mở ra đúng dòng. Bản chính của glibc ở sourceware.org; `bminor/glibc` là bản sao trên
GitHub. man-pages đọc từ bản sao `mkerrisk/man-pages` (man7.org bị chặn trong môi trường này; khi in báo cáo nên trích
trang man7.org tương ứng và ghi ngày truy cập).

| Mã | Nguồn | Dùng cho |
|---|---|---|
| [G1] | GNU C Library (glibc), `sysdeps/unix/sysv/linux/fstat64.c`, dòng 62–70, commit `04e750e7`: https://github.com/bminor/glibc/blob/04e750e75b73957cf1c791535a3f4319534a52fc/sysdeps/unix/sysv/linux/fstat64.c#L62-L70 | `fstatat → fstat` |
| [G2] | glibc, `sysdeps/unix/sysv/linux/fstatat64.c`, dòng 50 (statx), 95–99 (fstatat64), commit `04e750e7`: https://github.com/bminor/glibc/blob/04e750e75b73957cf1c791535a3f4319534a52fc/sysdeps/unix/sysv/linux/fstatat64.c#L50 | `fstatat → fstat` |
| [G3] | glibc, macro `TLS_INIT_TP`, commit `04e750e7`: ARM `sysdeps/unix/sysv/linux/arm/tls.h` dòng 35; MIPS `sysdeps/mips/nptl/tls.h` dòng 117; i386 `sysdeps/i386/nptl/tls.h` dòng 193 (https://github.com/bminor/glibc/blob/04e750e75b73957cf1c791535a3f4319534a52fc/sysdeps/unix/sysv/linux/arm/tls.h#L35, …/sysdeps/mips/nptl/tls.h#L117, …/sysdeps/i386/nptl/tls.h#L193) | `set_tls → set_thread_area` |
| [M1] | Linux man-pages, commit `ae6b2218` (https://github.com/mkerrisk/man-pages/tree/ae6b221882ce71ba82fcdbe02419a225111502f0/man2): open(2), unlink(2), pipe(2), inotify_init(2), umount(2), epoll_wait(2), mmap2(2), llseek(2), stat(2), fcntl(2), sigaction(2), syscalls(2); bản trên web: https://man7.org/linux/man-pages/man2/<tên>.2.html | 10 cặp bí danh còn lại + quy tắc cắt `rt_`, `64` |
| [D1] | `description.xlsx` của CIC-YNU-IoTMal 2026, sheet `strace` (mô tả từng cột `Call_*`) và sheet `Reference` ([4] syscalls(2), [5], [6] thư glibc về `_time64`) | mọi cặp; quy tắc cắt `_time64` |
| [C1] | Mã của nhóm: `src/offline/features.py` dòng 39–58 (`_ALIASES`, `semantic_name`), 61 (`truncated_calls`), 102–111 (`_sem_groups`, `_sem_expr`), ghim theo commit của bản nộp | mô tả cách làm |

### Bài báo của tác giả bộ dữ liệu (Dadkhah và cộng sự, Information Systems 140 (2026) 102722) — 20/12

- Chưa đọc được toàn văn trong phiên này: bài trả phí (ScienceDirect), doi.org và ScienceDirect bị chặn; PDF nhóm có
  không ở trên git (bản quyền). Cần nhóm tải PDF lên để đọc hết và trích theo trang.
- Ghi chú của nhóm khi đọc toàn văn 22/10 (`docs/research_notes/Phát hiện mã độc IoT bằng C/theory_background.md` Q1,
  `cic_sandbox_doi_chieu.md` mục 8): mục 3.4.2 (tr. 9) chỉ mô tả cửa sổ trượt 20 lời gọi, đếm số lần, bỏ thời điểm,
  tham số, mã trả về, thời gian. Không ghi nhận gì về chuẩn hóa tên giữa kiến trúc hay cột bị cắt tên. Lần đọc đó
  không nhằm tìm điểm này → **chưa khẳng định**.
- **Bằng chứng mới cho bước 4 (23 cột cắt cụt):** mã sandbox của tác giả `UNBCIC/CIC-YNU-IoTMal-Sandbox` commit
  `0ce8796`, `sandbox-worker/service/analysis.py` dòng 229 `strace -f -tt -T -y -yy -s 2048 -o /strace.log ./exec`,
  dòng 252 `kill -9 $(cat strace_pid)`: strace bị dừng cưỡng bức khi hết thời gian → dòng log cuối có thể bị cắt.
  Khớp đo đạc: 28/28 giá trị khác 0 của 23 cột nằm ở **dòng cuối** của mẫu. Ghi chú "Incomplete output due to program
  termination" trong `description.xlsx` có cơ chế cụ thể.

### Câu hỏi: chuẩn hóa tên có làm mất ý nghĩa vốn có của lời gọi? (20/12)

- Đặc trưng = số lần gọi trong cửa sổ 20; tác giả đã bỏ tham số, cờ, giá trị trả về, thời gian (bài báo tr. 9) → khác
  biệt "vận hành" giữa biến thể (offset mmap2, cấu trúc fcntl64…) vốn không có trong dữ liệu; chuẩn hóa không làm mất thêm.
- Thứ bị mất: "biến thể nào" = dấu vết bộ công cụ biên dịch (đo trên parquet gốc, theo Hash):
  MIPS mmap/mmap2: Benign 0 / 2.617, Mirai 514 / 95; x86: Benign 0 / 2.570, Mirai 837 / 142;
  MIPS pipe/pipe2: Benign 509 / 1.688, Mirai 34 / 0 → lối tắt cùng loại "dấu vân tay khởi động"; chuẩn hóa bỏ nó.
- Cặp có thể khác chức năng, hiếm (Hash ARM / 4.904): unlinkat (rmdir) 2, fstatat 2, openat 2, epoll_pwait 5 → hạn chế.
- Thực nghiệm (LightGBM family, `benchmark/summary.csv`, `crossarch/macro_f1_table.csv`): tên gốc ("repo", còn giữ 23
  cột cắt) vs chuẩn hóa: chia chính 0,7535 [0,6619–0,8271] vs 0,7951 [0,6844–0,8699]; giữ ARM 0,233 [0,214–0,252]
  vs 0,312 [0,298–0,324]; giữ x86 0,532 [0,503–0,555] vs 0,565 [0,548–0,581]; MIPS 0,742 vs 0,754; MIPSEL 0,756 vs
  0,753. Lưu ý: tác động gộp 2 bước; strace vẫn đoán kiến trúc macro-F1 0,686 (tên gốc 0,689) → chuẩn hóa không xóa
  hết dấu vết kiến trúc.
- Đoạn đề xuất cho báo cáo: xem trả lời trong hội thoại 20/12 (chờ duyệt).

## Bảng thuật ngữ dùng xuyên suốt báo cáo (20/12) — ✅ đã chốt; GLOSSARY.md đã cập nhật

Nguyên tắc: giữ từ báo cáo đang dùng nếu đã chuẩn; chỉ đổi chỗ đã chốt hoặc gây nhầm. Trạng thái: giữ / đổi / mới.

**A. Đối tượng, dữ liệu:** mẫu (sample) — giữ; Hash — giữ; nhãn — giữ; họ mã độc — giữ; lành tính / mã độc — giữ;
kiến trúc (không "chip") — giữ, sửa slide; nguồn dữ liệu (không "modality") — giữ; lời gọi hệ thống (không "syscall"
trong câu văn) — giữ; cửa sổ — giữ; **dòng = dòng tệp parquet thô** — giữ (khác GLOSSARY); **cột** = cột tệp thô
(`Call_socket`) vs **đặc trưng** = cột bảng đầu vào sau tổng hợp (`strace_sem_socket_mean`) — đổi (slide 16 trộn);
bảng đặc trưng — giữ; **lần chạy** chỉ dùng cho sandbox, bộ dữ liệu dùng "Hash" — đổi; tập huấn luyện / kiểm định /
kiểm thử (không "validation/test" trong câu và hình) — giữ; giữ lại một kiến trúc — giữ.

**B. Tiền xử lý:** căn chỉnh ba nguồn — giữ; cột bị cắt cụt tên — giữ; chuẩn hóa tên cột lời gọi hệ thống (không gộp,
gom, parsing, tái phân loại) — đổi; tên gốc / tên chung (không "tên ngữ nghĩa") — đổi; tổng hợp theo mẫu — giữ; hợp
cột (∪) / giao cột (∩) — đổi; giá trị thiếu (NaN) ≠ 0 — giữ.

**C. Mô hình, đánh giá:** bài toán family/malfam/mirai/binary — giữ; trọng số lớp — giữ; lối tắt (shortcut) ≠ rò rỉ
dữ liệu (leakage) — giữ, thêm định nghĩa Chương 1; lệch miền (domain shift, không "drift") — mới; xếp hạng đồng thuận,
K* — giữ.

**D. Trực tuyến:** phát hiện ngoại tuyến / trực tuyến (không "online", "phát hiện sống") — đổi; mốc quan sát (không
"tầm") — giữ; mô hình theo mốc pcap-1…pcap-50, strace-1…strace-1000 — giữ; bỏ 100 lời gọi đầu (= 119 dòng) — giữ, ghi
119; lần chấm — giữ; xác suất Mirai p (không "điểm") — đổi; tỉ lệ vượt r (không "độ hiếm", "điểm hiếm", π) — đổi; tập hiệu chỉnh (không "tập tham chiếu") — mới; ngưỡng α — giữ;
**báo động** (không trộn "cảnh báo") — đổi, slide sửa theo; báo nhầm / bỏ sót, tỉ lệ luôn nói rõ đơn vị (Hash hay lần
chạy) — giữ; thời gian phát hiện (không "TTD") — giữ; độ trễ xử lý — giữ; phát lại / chạy thật — giữ; sandbox, máy
ảo QEMU, máy biên (không "gateway") — giữ.

**E. Ký hiệu:** p, B, n, b, r, α, τ (= 1%), t_h (chỉ ở phần minh họa).

**GLOSSARY.md cần cập nhật sau khi chốt:** "dòng", "tầm" → "mốc quan sát", "phát hiện sống" → "phát hiện trực tuyến",
"điểm π" → "độ hiếm r".

## Khung Chương 1 — ✅ đã chốt (20/12): tách mục kiến trúc riêng, đánh số lại

| Mới | Nội dung | Cũ |
|---|---|---|
| 1.1 | Mã độc IoT và các họ mã độc (+1 câu Tsunami, Agent, Rudedevil) | 1.1 |
| 1.2 | **Kiến trúc vi xử lý và lời gọi hệ thống** (mới) | — |
| 1.3 | Ba nguồn dữ liệu hành vi và cửa sổ trượt (+ `strace -f`, không đồng bộ, không cột thời gian, sar khác theo phần cứng) | 1.2 |
| 1.4 | Bộ dữ liệu CIC-YNU-IoTMal 2026 (viết lại; Bảng 2.1 chuyển lên) | 1.3 |
| 1.5 | Mô hình học máy dạng cây (+ trọng số lớp, giá trị thiếu) | 1.4 |
| 1.6 | Giải thích mô hình bằng SHAP | 1.5 |
| 1.7 | Lựa chọn đặc trưng (+ Nogueira/Jaccard nếu slide giữ) | 1.6 |
| 1.8 | Chỉ số đánh giá (+ ngoại tuyến/trực tuyến, lối tắt, rò rỉ, lệch miền) | 1.7 |
| 1.9 | Ngưỡng báo động hiệu chỉnh trên dữ liệu lành tính (bản 3) | 1.8 |

Tham chiếu phải đổi trong báo cáo ngắn (theo dòng của bản chuyển markdown): Danh mục ký hiệu (mục 1.8 → 1.9); 1.6 cũ
"như mục 1.5" → 1.6; 1.8 cũ "mục 1.7" → 1.8; 2.1.7 "mục 1.4" → 1.5, "mục 1.6" → 1.7; 2.2.3 "mục 1.8" → 1.9; 3.1.1
"mục 1.7" → 1.8; 3.1.3 "mục 1.7" → 1.8; 3.1.4 "mục 1.5" → 1.6; ghi chú Bảng 3.5 "mục 1.7" → 1.8; Mục lục; Kết cấu
báo cáo (Mở đầu 5). Slide: trang 28 "mục 1.6" → 1.7 (rà lại toàn bộ slide khi sửa).

### Bản nháp mục 1.2 mới (20/12) — ✅ đã duyệt

> **1.2 Kiến trúc vi xử lý và lời gọi hệ thống.** Kiến trúc: ARM; MIPS và MIPSEL (cùng tập lệnh, khác thứ tự byte:
> big-endian / little-endian); x86 bản 32 bit. Header ELF ghi kiến trúc đích; tệp của kiến trúc này không chạy trên
> kiến trúc khác → mã độc IoT biên dịch nhiều bản (DarkNexus 12 kiến trúc [22]). Liên kết tĩnh / động; sau `execve`
> có chuỗi lời gọi chuẩn bị (thiết lập TLS) do cách biên dịch và thư viện C quyết định. Tên lời gọi khác theo kiến
> trúc vì mỗi kiến trúc có bảng lời gọi riêng [M1 syscalls(2)]: (1) biến thể 64 bit trên máy 32 bit — `fcntl64`,
> `stat64`, `_llseek`, `mmap2`, `clock_gettime64`; (2) bản mới có thêm tham số — `openat`/`open`, `pipe2`/`pipe`,
> `rt_sigaction`; (3) tên riêng kiến trúc — `set_tls` (ARM) ↔ `set_thread_area` (MIPS, MIPSEL, x86) [G3],
> `chown32` (ARM, x86) ↔ `chown` (MIPS, MIPSEL). Biến thể do thư viện C và kiến trúc quyết định (vd glibc ARM:
> `fstat()` → `fstatat64` [G1]); hai biến thể có thể cùng có trên một kiến trúc (cả 4 kiến trúc có `mmap` và `mmap2`)
> → cần đưa về tên chung (mục 2.1.3).

Đã kiểm trên schema: `chown` (MIPS, MIPSEL), `chown32` (ARM, x86), `set_tls` (ARM), `set_thread_area` (MIPS, MIPSEL,
x86), `cacheflush` (ARM, MIPS, MIPSEL), `mmap2`/`fcntl64`/`_llseek`/`rt_sigaction` (cả 4), `clock_gettime64` (MIPS,
MIPSEL, x86), `openat` (ARM). Không khẳng định "lành tính liên kết động, mã độc liên kết tĩnh" (chưa kiểm trên tệp mẫu).

### Bản nháp bổ sung 1.1 và mục 1.3 (ba nguồn dữ liệu) — 20/12, ✅ đã duyệt (thêm nguồn AhnLab; cụm "như Mirai" cần số trang trong [1], không có thì bỏ)

**1.1 (chỉ thêm):** Gafgyt thêm trích [1]; đoạn mới sau danh sách 4 họ: "Ngoài bốn họ trên, bộ dữ liệu còn có các nhãn
Tsunami, Agent và Rudedevil, mỗi nhãn chỉ 1–3 mẫu (mục 1.4). Tsunami (Kaiten) là bot DDoS điều khiển qua IRC [nguồn mới:
AhnLab ASEC]. Agent và Generic là nhãn tổng quát của công cụ gán nhãn, không ứng với một họ cụ thể." Rudedevil: chỉ ghi
số mẫu (bản đầy đủ mô tả không có nguồn).

**1.3 (giữ 4 đoạn cũ, thêm):**
- strace: bộ dữ liệu ghi bằng `strace -f -tt -T -y -yy` [32] (`analysis.py` dòng 229); `-f` ghi cả tiến trình con;
  các tùy chọn khác ghi thời điểm, thời lượng, tên tệp nhưng bộ dữ liệu chỉ giữ tên lời gọi (mục 1.4).
- sar: tập bộ đếm phụ thuộc phần cứng (CPU, đường ngắt, card mạng) → số cột khác giữa kiến trúc (mục 1.4); một số
  trường sadf là chuỗi định danh (tên card mạng, số hiệu ngắt).
- pcap: bắt trên card mạng ảo phía máy chủ, ngoài máy ảo.
- cửa sổ: dòng k kết thúc tại lời gọi k; 19 dòng đầu tổng 1…19; hai dòng liên tiếp khác đúng 1 lời gọi vào, 1 ra.
- đoạn mới "Ba nguồn không đồng bộ thời gian": strace theo lời gọi, sar theo giây, pcap theo 10 gói; chỉ sar giữ dấu
  thời gian; không ghép theo thời điểm, tổng hợp riêng từng nguồn (mục 2.1.4).
- Cần quyết: giữ cụm "như Mirai" (chưa lấy số trang trong [1]); thêm nguồn AhnLab cho Tsunami.

### Bản nháp mục 1.4 Bộ dữ liệu (20/12) — ✅ đã duyệt

Ý chính theo đoạn: (1) đơn vị công bố [5, 23]; mã độc IoTPOT [16] 2023–2024; giữ 4 kiến trúc qua header ELF [5 tr. 5];
lành tính GPT-4.1-mini, toolchain OpenWrt, > 3.000/kiến trúc, có mạng + ghi đĩa [5 tr. 8]. (2) Quy trình thu [32]:
QEMU + OpenWrt firmware sạch; sar mỗi giây + strace trong máy ảo, tshark phía máy chủ; hết giờ `kill -9` strace (dòng
cuối có thể bị cắt); khởi động lại để chép log. Thời lượng: bài báo không ghi; đo được sar trung vị 119–120 bản ghi/Hash
(ARM, x86), 95–98 (MIPS, MIPSEL; p5 = 82). Lọc lần chạy hỏng [5 tr. 8]. (3) Chuyển bảng: cửa sổ 20 lời gọi chỉ giữ tên;
pcap2csv 10 gói [5 tr. 9; 15]; mã chuyển đổi không công bố. (4) Nhãn MalwareBazaar, Benign, Unknown [5 tr. 9].
(5) 12 tệp parquet — Bảng 1.1 (Bảng 2.1 cũ chuyển lên, thêm số dòng: strace 22,0/30,0/27,6/25,9 triệu; sar
646/431/517/529 nghìn; pcap 738/870/1.104/456 nghìn); `description.xlsx`. (6) Bảng 1.2 kiến trúc × nhãn, 20.274 Hash
(`audit/1_counts_full.csv`). (7) Đặc điểm: mã độc chạy 2025, lành tính 01/2026; 2.647 Unknown đều không strace; strace
ARM trung vị 16 (Benign) / 34 (Mirai) dòng so với 822 / 4.580 ở MIPS (đo trên dữ liệu thô, chỉ Benign và Mirai).
Bỏ "image ARM OpenWrt 18.06" (chưa có nguồn công bố). Số trang [5] theo ghi chú 22/10 — cần đối chiếu PDF. Đánh số bảng
Chương 2 phải dời.

### Bản nháp 1.5 và 1.7 (20/12) — ✅ đã duyệt (1.7 có thêm đoạn độ ổn định)

**1.5 (thêm 2 đoạn):** Trọng số lớp w_c = N / (C · N_c), nhân vào hàm mất mát, tổng trọng số mỗi lớp = N/C, không
thêm bớt mẫu. Giá trị thiếu: XGBoost, LightGBM học hướng đi mặc định tại mỗi nút chia [4]; logistic, cây đơn, RF
(scikit-learn) cần điền trước, giá trị điền tính trên tập huấn luyện rồi dùng lại (tránh rò rỉ, mục 1.8). Khớp
`src/offline/zoo.py` (class_weight="balanced", SimpleImputer median). Nguồn LightGBM riêng: chưa thêm.

**1.7:** phụ thuộc slide 30. Giữ slide → thêm đoạn độ ổn định: Jaccard |A ∩ B| / |A ∪ B|; Nogueira (hiệu chỉnh theo
trùng ngẫu nhiên) [nguồn mới: Nogueira và cộng sự, JMLR 2018 — cần kiểm trích dẫn] + thêm kết quả ổn định vào 3.1.4
(`select/stability.csv`: MI 0,93/0,87; gain 0,44/0,31; SHAP 0,55/0,41; đồng thuận 0,65/0,51). Bỏ slide → 1.7 giữ nguyên.

### Nguyên tắc (20/12): code là nguồn sự thật
Báo cáo mô tả đúng những gì code làm; số liệu lấy từ tệp kết quả code sinh ra (ghi script + tệp). Slide làm lại toàn bộ
sau, theo báo cáo. Các mục B (lệch slide) ở `doi_chieu_so_lieu` chuyển thành "làm lại slide".

- 1.5: khớp code (`zoo.py`: class_weight balanced, SimpleImputer median trên train) → đề xuất duyệt.
- 1.7: code có tính độ ổn định (`exp_select.py` bước 4, `_nogueira` dòng 106, `select/stability.csv`) → thêm đoạn
  Jaccard + Nogueira. Trích dẫn: README `github.com/nogueirs/JMLR2018`: "On the Stability of Feature Selection",
  Nogueira, Sechidis, Brown, JMLR — cần đối chiếu tên đầy đủ, tập, trang (jmlr.org bị chặn).
- **Lệch báo cáo ↔ code (đưa vào bước 8):** `exp_select.py` có 6 bước: (1) lọc; (2) xếp hạng đồng thuận + tỉa
  Spearman; (3) đường K → K*; (4) độ ổn định; (5) chi phí thu thập + chọn mô hình gọn trên kiểm định; (6) kiểm thử 1 lần:
  gọn K* 0,8399 vs đầy đủ 0,7951 (`select/test.csv`). Báo cáo 2.1.7 có 4 bước (tách tỉa thành bước riêng, thiếu 4–6);
  3.1.4 ghi 0,824 = `exp_chooseset` (LightGBM mặc định, bộ A), không phải số kiểm thử của bước chọn đặc trưng.

### Phân biệt thử nghiệm và mô hình kết quả cuối (20/12) — ✅ đã chốt: bộ F = thử nghiệm; LightGBM và mô hình gọn K* = 100 = kết quả cuối ngoại tuyến; bo100_nosar = kết quả cuối trực tuyến
Nhóm: `exp_*` là thử nghiệm; báo cáo phải tách rõ thử nghiệm và mô hình dùng cho kết quả cuối; phần thiếu đối chiếu bản full.

**A. Mô hình kết quả cuối:**
- A1 LightGBM đầy đủ, family: 300 cây, sâu 8, bảng 2.016 đặc trưng (1.558 cột còn thông tin); kiểm thử 0,795
  (`exp_benchmark.py`, `benchmark/summary.csv`); SHAP giải thích mô hình này.
- A2 Mô hình gọn: K* = 100, 50 cây, sâu 4; kiểm thử 0,840 [0,740–0,901] (`exp_select.py`, `select/test.csv`; bản full
  Bảng 3.4).
- A3 `bo100_nosar`: 16 LightGBM (150 cây, lr 0,2), α ≈ 0,00134 (`exp_shortcut.py` → bundle, `live.py`).

**B. Thử nghiệm:** so sánh 6 mô hình (chọn LightGBM, Bảng 3.1); kiểm tra dữ liệu / lối tắt (Bảng 2.3, 2.4, Hình 2.1,
2.2: `exp_audit`, `exp_early`); chất lượng theo độ dài (Hình 3.4: `exp_early`); so sánh bộ đặc trưng + giữ lại một
kiến trúc (Bảng 3.3, số 0,824: `exp_chooseset`, `exp_loaosets`); biến thể trực tuyến (lý do chốt bo100_nosar:
`exp_shortcut`, `exp_stream`); phát lại sandbox (`exp_sandbox_live`).

Cách viết: mỗi bảng/hình ghi "Mô hình A1/A2/A3" hoặc "Thử nghiệm: …" + script + tệp ở dòng nguồn. 3.1.4: 0,824 → 0,840.
Cần chốt: (1) bộ F (bản full gọi "bộ nền hiện hành") → đề xuất xếp thử nghiệm + hướng phát triển; (2) giữ cả A1 và A2
là kết quả cuối ngoại tuyến hay chỉ một.

**Sửa (20/12): không đặt tên mới.** Bỏ nhãn A1/A2/A3. Dùng tên có sẵn: "LightGBM" (family, 2.016 đặc trưng; Bảng 3.1);
"mô hình gọn K* = 100" (50 cây, sâu 4; `select/test.csv`); mô hình theo nguồn và mốc pcap-1 … pcap-50, strace-1 …
strace-1000, cấu hình `bo100_nosar`; bộ F giữ tên Bảng 3.3 "F: strace chung bốn kiến trúc". Dòng nguồn dưới bảng/hình
ghi tên mô hình + "thử nghiệm" hoặc "kết quả cuối" + script + tệp.

### Bản nháp bổ sung mục 1.8 Chỉ số đánh giá (mục 1.7 cũ) — 20/12, ✅ đã duyệt (cùng 1.5, 1.7; thêm nguồn Geirhos sau khi kiểm)
Giữ định nghĩa chỉ số, ma trận nhầm lẫn, bootstrap, ba nguyên tắc. Thêm:
- **Ngoại tuyến / trực tuyến** (định nghĩa chốt 1.1; mô hình trực tuyến vẫn huấn luyện ngoại tuyến). Đơn vị: ngoại tuyến
  = Hash; trực tuyến = Hash (bộ dữ liệu) hoặc lần chạy (sandbox). Tỉ lệ báo nhầm / phát hiện viết theo "Hash (lần chạy)".
  Thay câu cũ "đơn vị đánh giá là lần chạy".
- **Rò rỉ dữ liệu vs lối tắt** [2]: rò rỉ = thông tin kiểm định/kiểm thử lọt vào huấn luyện/lựa chọn (vd dòng cùng
  Hash ở cả hai tập — lỗi [20] chỉ ra; giá trị điền tính trên toàn bộ dữ liệu); lối tắt = dấu hiệu tách nhãn nhưng
  không phải hành vi (thời điểm thu, cách biên dịch) [2; Geirhos và cộng sự 2020 — nguồn mới, cần kiểm]; lối tắt có thể
  tồn tại khi không rò rỉ; cách phát hiện: mô hình chỉ dùng thông tin không mang hành vi (thời điểm, độ dài, kiến trúc).
- **Lệch miền** (domain shift): phân bố lúc vận hành khác lúc huấn luyện/hiệu chỉnh → chỉ số kiểm định có thể không còn
  đúng [17].
Còn chờ duyệt: 1.5, 1.7 (khớp code).

### Bản cuối mục 1.9 (1.8 cũ) theo thuật ngữ đã chốt — 20/12, chờ duyệt
Bản 3 viết lại với: "độ hiếm r"; tham chiếu mục 1.8 cho báo nhầm / bỏ sót và lệch miền (không định nghĩa lại); giá trị
nhỏ nhất 1/(1 + n); trỏ mục 2.2.3 cho cách áp dụng và α cụ thể. Bốn đoạn: bài toán chọn ngưỡng; 3 hạn chế của ngưỡng
xác suất; quy đổi thành độ hiếm r = (1 + b)/(1 + n) (tập tham chiếu n mẫu lành tính không dùng khi huấn luyện; r không
phải xác suất là mã độc; [19], [9]); thang đo chung: P(r ≤ α) ≤ α nếu cùng phân bố [19] → một α cho nhiều mô hình,
chọn trên tập kiểm định theo "ít nhất một lần kiểm tra", đánh đổi α, điều kiện không lệch miền.
Cần khi đưa vào: chương/mệnh đề trong [19] cho tính chất P(r ≤ α) ≤ α (nhóm tra sách).
Mục 1.6 SHAP: giữ nguyên.

**Sửa (20/12) — p chưa được định nghĩa trước 1.9:** Chương 1 chưa nói xác suất mô hình cho ra là gì (1.5 chỉ có F(x)
của boosting, softmax chỉ cho logistic).
- Thêm cuối 1.5 đoạn "Đầu ra của mô hình": xác suất mỗi lớp trong [0, 1], cộng bằng 1, dự đoán lớp xác suất cao nhất;
  boosting: σ(F) = 1/(1 + e^(−F)) cho 2 lớp, softmax cho nhiều lớp; RF: trung bình xác suất của các cây; 2 lớp → dự đoán
  mã độc khi xác suất > 0,5.
- Sửa câu mở 1.9: "Xét bài toán hai lớp mã độc / lành tính. Gọi p là xác suất lớp mã độc mô hình cho ra với một mẫu
  (mục 1.5); xác suất lớp lành tính là 1 − p. Mặc định dự đoán mã độc khi p > 0,5. Để báo động có thể dùng ngưỡng khác…"
- "Lớp mã độc = lớp Mirai của bài toán mirai" để ở 2.2.3.

**20/12:** ✅ duyệt đoạn "Đầu ra của mô hình" (1.5) và câu định nghĩa p (1.9).
**Thảo luận tên "độ hiếm" (mơ hồ):** r thực chất là tỉ lệ mẫu lành tính (trong tập tham chiếu, tính cả mẫu đang xét) có
xác suất mã độc ≥ p. Vd pcap-20, p = 0,8057, b = 11 → r = 12/1.492 ≈ 0,8% mẫu lành tính bị chấm cao bằng hoặc hơn.
+1: đếm cả mẫu đang xét → r > 0 và tính chất P(r ≤ α) ≤ α đúng. Đề xuất đổi tên → **"tỉ lệ vượt"** (exceedance / tail
proportion; code: `Tail`), kèm câu "trong conformal prediction, r là giá trị p thực nghiệm [19]". Phương án khác: "giá
trị p thực nghiệm" (dính chữ p), giữ "độ hiếm" + định nghĩa. Nếu đổi: sửa bảng thuật ngữ và GLOSSARY.md. Chờ chốt.
**Làm rõ "bị cái gì chấm, lượt nào, mô hình nào" (20/12):** ví dụ đầy đủ: tập tham chiếu = 1.491 Hash lành tính tập kiểm
định (mỗi Hash 1 lần chạy của bộ dữ liệu); mô hình pcap-20 chấm mỗi Hash 1 lần trên 20 cửa sổ pcap đầu (ít hơn thì dùng
hết), chấm sẵn và cố định → 1.491 xác suất Mirai; Hash `0a12a110` được cùng mô hình pcap-20 chấm trên 20 cửa sổ pcap đầu
→ p = 0,8057; 11 giá trị ≥ p → r ≈ 0,008: khoảng 0,8% Hash lành tính tập kiểm định bị chính pcap-20, xem cùng lượng dữ
liệu, chấm cao bằng hoặc hơn. Định nghĩa phải ghi 3 điều kiện "cùng": cùng mô hình; cùng lượng dữ liệu (mốc — đặt ở
2.2.3); tập tham chiếu cố định, không dùng khi huấn luyện, chấm sẵn 1 lần. Câu định nghĩa 1.9 sửa: "...cho chính mô
hình đó chấm từng mẫu một lần... b là số mẫu tham chiếu được cùng mô hình chấm xác suất ≥ p. r là tỉ lệ mẫu lành tính
trong tập tham chiếu (tính cả mẫu đang xét) mà mô hình chấm cao bằng hoặc hơn mẫu đang xét."
**"Tập tham chiếu" là gì (20/12):** tập mẫu lành tính làm mốc so sánh; trong conformal prediction gọi là calibration set
→ đề xuất đổi tên **"tập hiệu chỉnh"** (khớp tiêu đề 1.9). Trong đồ án: 1.491 Hash Benign của tập kiểm định (strace:
1.167 Hash có > 119 dòng); mỗi mô hình một bộ xác suất riêng trên cùng các Hash. Ba điều kiện + lý do: chỉ lành tính
(ngưỡng khống chế báo nhầm; Mirai kiểm định chỉ đo phát hiện); không dùng khi huấn luyện (mô hình chấm mẫu đã thấy thấp
hơn thực tế → r nhỏ đi → báo nhầm tăng; tập kiểm thử giữ kín); cùng phân bố với lúc vận hành (điều kiện của P(r ≤ α) ≤ α;
sandbox lệch miền → báo nhầm 25%). Câu 1.9: "Với mỗi mô hình, lấy một tập hiệu chỉnh (calibration set) gồm n mẫu lành
tính đã biết nhãn, không dùng khi huấn luyện, có cùng phân bố với dữ liệu lúc vận hành; cho chính mô hình đó chấm từng
mẫu một lần và giữ lại n xác suất." 2.2.3 ghi tập cụ thể. Chờ chốt (cùng tên "tỉ lệ vượt").

### Mục mới 1.9 "Phát hiện trực tuyến và mô hình theo mốc" + 1.10 (ngưỡng, cũ 1.9) — 20/12: ✅ 1.9 đã duyệt; 1.10 viết lại (dưới)
Nhóm yêu cầu: tập hiệu chỉnh thuộc tập kiểm định; nói cách tính α; thêm mục về phát hiện trực tuyến, các phương pháp
đã được nghiên cứu, và phương pháp mô hình theo mốc. Chương 1 thành 1.1–1.10.

**1.9 (mới), nguồn từ `docs/research_notes/.../realtime_syscall_detection.md`:** bài toán = phân loại sớm chuỗi thời
gian, đánh đổi độ sớm / chính xác [Dachraoui]; hướng nghiên cứu: Rhode 2018 (GRU, 10 chỉ số máy mỗi giây; 80% ở 1 s,
93% ở 5 s, Bảng 7), Rhode 2019 (theo tiến trình; FPR 14% quá cao; làm mượt 2 lần đo / ≥ 2 cảnh báo), PROPEDEUTICA
(hai tầng nhanh/chậm), [11] (botnet IoT tại biên). Ba cách dùng mô hình: (1) mô hình cả lần chạy áp lên dữ liệu một
phần — lệch phân bố (std = 0 ở ít dòng); (2) 1 mô hình + lượng dữ liệu làm đặc trưng; (3) mô hình theo mốc — 1 mô hình
mỗi mốc, học trên N dòng đầu, chấm khi đủ N dòng [Mori — cần kiểm]; đổi lại nhiều mô hình, nhiều lần chấm → cần ngưỡng
chung (1.10). Luật quyết định: báo khi 1 lần chấm vượt vs nhiều lần cùng vượt [Rhode 2019].

**1.10 (bổ sung):** tập hiệu chỉnh = mẫu lành tính của tập kiểm định. Cách tính α: (1) mỗi mẫu lành tính x: r ở mọi lần
chấm, khi tính cho chính x không đếm x, giữ mẫu số 1 + n (`Tail.pi_loo`) → r_min(x); (2) sắp tăng, k = ⌊τ · n⌋;
(3) α ngay dưới r_min thứ k + 1 → ≤ k mẫu lành tính báo nhầm. Lý do bỏ x và giữ mẫu số. Số cụ thể ở 2.2.3.

Nguồn mới cần kiểm: Rhode 2018 (C&S 77, 578–594); Rhode 2019 (arXiv 1902.02598, tiền in); Sun PROPEDEUTICA (arXiv
1712.01145); Dachraoui (qua tslearn); Mori 2017 (DMKD — chưa có trong ghi chú, Claude nhớ, phải kiểm).

### Mục 1.10 viết lại toàn bộ (20/12, chờ duyệt)
Mạch: (1) bài toán chọn ngưỡng — p = xác suất lớp mã độc (mục 1.5), mặc định > 0,5; τ = tỉ lệ báo nhầm cho phép;
(2) 3 hạn chế của ngưỡng xác suất (gắn mô hình theo mốc, mục 1.9); (3) tập hiệu chỉnh = n mẫu lành tính của tập kiểm
định, chính mô hình chấm sẵn 1 lần; 3 điều kiện (chỉ lành tính; không dùng khi huấn luyện; cùng phân bố lúc vận hành);
(4) tỉ lệ vượt r = (1 + b)/(1 + n), b = số mẫu tập hiệu chỉnh được cùng mô hình chấm ≥ p; nghĩa; miền [1/(1+n), 1];
+1; [19], [9]; không phải xác suất là mã độc; (5) thang đo chung: P(r ≤ α) ≤ α nếu cùng phân bố → một α cho mọi mô
hình; (6) chọn α khi chấm nhiều lần: r_min; 3 bước (không đếm chính x, giữ mẫu số 1 + n; k = ⌊τ · n⌋; α ngay dưới r_min
thứ k + 1); (7) đánh đổi α; điều kiện không lệch miền; số cụ thể ở 2.2.3.
Còn: vị trí trong [19]; chốt tên "tập hiệu chỉnh", "tỉ lệ vượt" → cập nhật bảng thuật ngữ, GLOSSARY.md.

### Quy ước văn phong (20/12, nhóm yêu cầu)
Không dùng đại từ "ta"; văn phong học thuật, khách quan: chủ ngữ là phương pháp / đồ án / đại lượng, câu bị động khi
cần; không giọng hội thoại; hạn chế in đậm (chỉ tiêu đề đoạn); công thức đánh số (1.x). Áp dụng khi soát lại 1.1–1.9 đã
duyệt trước khi đưa vào docx.

### Mục 1.10 bản học thuật (20/12) — ✅ đã duyệt
Cùng nội dung bản viết lại trước (bài toán chọn ngưỡng; 3 hạn chế; tập hiệu chỉnh ⊂ tập kiểm định + 3 điều kiện; tỉ lệ
vượt r = (1 + b)/(1 + n) đánh số công thức; thang đo chung P(r ≤ α) ≤ α [19]; chọn α 3 bước với r_min, k = ⌊τ · n⌋, α
là giá trị lớn nhất nhỏ hơn r_min thứ k + 1; đánh đổi α; điều kiện không lệch miền; số cụ thể ở 2.2.3), viết lại theo
quy ước văn phong: "Ký hiệu p là…", "Tập hiệu chỉnh gồm…", "Tỉ lệ vượt của mẫu mới được định nghĩa…", "Ngưỡng α được
xác định trên tập hiệu chỉnh theo ba bước…".

## ✅ Chốt Chương 1 (20/12)
Khung 1.1–1.10 (1.2 kiến trúc và lời gọi hệ thống; 1.4 bộ dữ liệu viết lại; 1.9 phát hiện trực tuyến và mô hình theo
mốc; 1.10 ngưỡng báo động bản học thuật). Thuật ngữ bổ sung đã chốt: **tập hiệu chỉnh** (calibration set; thay "tập
tham chiếu"), **tỉ lệ vượt r** (thay "độ hiếm"). Bảng thuật ngữ và GLOSSARY.md đã cập nhật.
Việc còn lại trước khi đưa vào docx: soát văn phong 1.1–1.9 theo quy ước; kiểm 6 nguồn mới (AhnLab, Geirhos, Nogueira,
Rhode 2018/2019, Sun, Dachraoui, Mori); vị trí trong [19]; số trang [5] đối chiếu PDF; đánh số lại tham chiếu "mục 1.x",
bảng, công thức.

## Bước 2. Khung 6 bước tiền xử lý (20/12) — ✅ đã chốt (kèm lý do loại họ hiếm)
Lệch slide ↔ code: slide lặp "gộp tên" (Bước 2 mục 3 và Bước 3); code tổng hợp theo Hash trước rồi mới căn chỉnh
(`data.aligned`), slide đặt căn chỉnh đầu (kết quả như nhau vì mọi phép tính theo từng Hash). Theo code:
1. **Đọc dữ liệu thô:** 12 tệp, DuckDB; kiểm Hash liền khối (`_check_contiguous` dòng 114); chỉ cột số, bỏ cột chuỗi sar,
   `timestamp`, `interval` (`_numeric_cols` dòng 85). Vd ab6c9f36: 2.161 / 91 / 51 dòng.
2. **Làm sạch cột strace:** bỏ 23 cột cắt (`truncated_calls` 61); chuẩn hóa tên (`semantic_name` 47), cộng số đếm theo
   dòng (`_sem_groups`/`_sem_expr` 102–111); sar, pcap: inf/NaN → thiếu (`_aggs` guard 91–96). Vd MIPS 127 → 124 → 117.
3. **Tổng hợp theo Hash:** mean, std (chia N), max (`_full_*` 126–160). Vd socket 0,1758 / 0,4620 / 2.
4. **Ghép bốn kiến trúc theo hợp cột** (20/12: đổi từ "Ghép một bảng", khớp tiêu đề đoạn mục 2.1.5 và slide trang 7): 3 nguồn theo Hash (cờ `has_*`), 4 kiến trúc theo hợp cột; strace thiếu → 0 (dòng 208), sar → NaN
   (`_merge_modalities` 161, `build_full` 183). Vd 48 đặc trưng = 0, 381 = NaN.
5. **Căn chỉnh và chọn mẫu:** đủ 3 nguồn + nhãn ≠ Unknown 20.274 → 17.023 (`data.aligned` 51); family/malfam bỏ họ < 10
   (`frequent_families` 59, `MIN_CLASS_HASHES`) — là định nghĩa bài toán, không phải làm sạch; vẫn ở binary.
6. **Đầu vào mô hình:** 17.023 × 2.016; chia 64/16/20 (2.1.6); NaN: LightGBM/XGBoost giữ, mô hình khác điền trung vị học
   trên train, logistic chuẩn hóa (`splits.py`, `zoo.py`).
Chi tiết từng bước thuộc bước 3–7 của lộ trình; bước 2 chỉ chốt khung, thứ tự, tên bước.

### Bước 2 / bước 5 lộ trình — lý do loại họ dưới 10 mẫu (20/12) — ✅ đã duyệt
Nhóm yêu cầu: có điều kiện loại, rationale, số liệu, ước lượng ảnh hưởng, đo thực tế, tài liệu; gộp hướng phát triển.
**Đo thực tế** (nay tái lập bằng `docs/review/scripts/tamhv14_rare_families.py`, xem Bước 6):

| Hash | Họ | KT | Phần | family LightGBM (không học họ này) | binary LightGBM (huấn luyện bỏ 6 mẫu) | bo100_nosar |
|---|---|---|---|---|---|---|
| 2e3a8f45 | Agent | ARM | train | Mirai, P(Benign) 0,00 | P(mã độc) 1,00 | không báo (r_min 0,012; 6 lần chấm) |
| a95e6c1f | Tsunami | ARM | train | Mirai, 0,00 | 1,00 | báo pcap-1 |
| b04de82e | Tsunami | ARM | val | Mirai, 0,00 | 1,00 | báo pcap-2 |
| b70614e7 | Tsunami | ARM | train | Mirai, 0,00 | 1,00 | báo pcap-1 |
| ac32d173 | Agent | MIPSEL | train | Mirai, 0,00 | 1,00 | báo pcap-1 |
| d7aa8821 | Rudedevil | MIPSEL | train | Mirai, 0,00 | 1,00 | báo pcap-1 |

1. Điều kiện: < 10 Hash sau căn chỉnh (`MIN_CLASS_HASHES`, đặt trước) → chỉ loại khỏi family / malfam; vẫn ở binary và
   bộ phát hiện; không xóa khỏi dữ liệu.
2. Số liệu: 6 Hash (0,035% / 17.023; 0,078% / 7.700 mã độc); chia 5 / 1 / 0; họ tiếp theo Generic 47 → mọi ngưỡng 4–47
   cùng kết quả.
3. Không giữ lớp riêng: kiểm thử 0 mẫu → F1 không xác định; 1 mẫu kiểm định → F1 0 hoặc 1, macro-F1 8 lớp dao động 0,125;
   trọng số Rudedevil ≈ 10.894/(8 × 1) ≈ 1.362 ≈ tổng trọng số ~6.000 Benign → học thuộc; Agent là nhãn tổng quát.
4. Ảnh hưởng đo được: family 6/6 xếp vào lớp mã độc; binary 6/6; bo100_nosar 5/6 (sót 1 Agent ARM strace ngắn — cùng
   nguyên nhân 103 Mirai sót). Cận trên: tỉ lệ phát hiện giảm ≤ 0,078 điểm %.
5. Giới hạn: binary / family có thể nhờ lối tắt thời điểm thu; bo100_nosar đáng tin hơn; mẫu quá ít; chỉ chứng minh
   phát hiện, chưa phân đúng họ.
6. Tài liệu: Transcend [9] (giá trị p thực nghiệm từ chối mẫu khác dữ liệu học), TESSERACT [17]; mới cần kiểm: CADE (Yang
   và cộng sự, USENIX Security 2021).
7. Hướng phát triển: thu thêm mẫu; hai tầng phát hiện → phân họ; "họ chưa xác định" bằng ngưỡng trên tỉ lệ vượt (như
   1.10, theo [9]); đánh giá trên họ không có trong huấn luyện.

## Bước 3. Căn chỉnh ba nguồn (20/12) — ✅ đã duyệt (kèm phần lớp hiếm)
1. Quy tắc (`data.aligned`, data.py dòng 51): đủ strace, sar, pcap + nhãn ≠ Unknown: 20.274 → 17.023 (loại 3.251).
2. Phân rã: 2.647 Unknown (100% không strace: 2.562 chỉ thiếu strace, 84 thiếu sar + strace, 1 thiếu pcap + strace) +
   604 có nhãn thiếu sar (đều có strace, pcap; Benign 355, Mirai 234, Gafgyt 9, DarkNexus 6; ARM 112, MIPS 263, MIPSEL
   190, x86 39).
3. Lý do: Unknown không dùng được cho học có giám sát, không strace; thiếu sar → 1.500 đặc trưng trống, "thiếu sar" có
   thể thành lối tắt nếu tỉ lệ thiếu khác theo nhãn.
4. Thiên lệch: tỉ lệ thiếu sar theo nhãn Benign 3,67%, Mirai 3,08%, DarkNexus 2,67%, Gafgyt 13,04% (9/69); theo kiến
   trúc ARM 2,28%, MIPS 6,10%, MIPSEL 4,62%, x86 0,91%. Gafgyt mất nhiều nhất (69 → 60).
5. Đo ảnh hưởng: LightGBM strace + pcap học trên train căn chỉnh, chấm 604 Hash bị loại: binary 604/604; family Benign
   355/355, Mirai 232/234, DarkNexus 5/6, Gafgyt 7/9 — tương đương tập kiểm thử (1.865/1.865, 1.464/1.474, 43/44, 7/12)
   → không che giấu ca khó.
6. Không khớp bài báo: [5 tr. 8] nói lần chạy thiếu tệp bị loại, nhưng dữ liệu phát hành còn 3.251 Hash thiếu nguồn —
   ghi nhận, không suy đoán.
7. Giới hạn: đo bằng mô hình strace + pcap. Hướng phát triển: dùng 604 Hash cho đánh giá trực tuyến (bo100_nosar không
   dùng sar).
8. Tài liệu: complete-case analysis không thiên lệch khi việc thiếu không liên quan nhãn (mục 4 kiểm); nguồn mới cần
   kiểm: Little & Rubin, Statistical Analysis with Missing Data.
(Script đo ở scratchpad, chuyển vào script phụ lục.)
**Bước 3 — lớp hiếm (20/12, nhóm hỏi):** (1) họ < 10 mẫu: 6/6 đủ 3 nguồn → bước căn chỉnh không ảnh hưởng. (2) Lớp
hiếm của family: có nhãn → sau căn chỉnh (bị bỏ, tỉ lệ): Benign 9.678 → 9.323 (355, 3,7%); Mirai 7.602 → 7.368 (234,
3,1%); DarkNexus 225 → 219 (6, 2,7%); **Gafgyt 69 → 60 (9, 13,0%)**; Generic 47 → 47 (0). Lý do không giữ 9 Gafgyt:
thiếu sar ở Gafgyt gấp ~4 lần lớp khác → giữ (sar NaN) dễ sinh lối tắt "thiếu sar → Gafgyt"; 9 mẫu bị bỏ không khó hơn
(strace + pcap đoán đúng 7/9 Gafgyt, 5/6 DarkNexus ≈ kiểm thử 7/12, 43/44); điểm yếu Gafgyt do ít mẫu (12 mẫu kiểm thử,
CI macro-F1 0,684–0,870), không do bước này. Chưa đo: recall Gafgyt nếu giữ 9 mẫu (cần chạy lại, lẫn tác động lối tắt).
Hướng phát triển: mô hình chịu được thiếu một nguồn (vd strace + pcap riêng cho mẫu không có sar).

## Bước 4. 23 cột bị cắt cụt (20/12) — ✅ đã duyệt
1. Định nghĩa: 23 cột `Call_<tên>` có tên bị cắt; `description.xlsx`: "Incomplete output due to program termination".
2. Cơ chế: sandbox `kill -9` strace khi hết giờ (`analysis.py` dòng 252, commit `0ce8796`) → dòng cuối strace.log cắt giữa
   tên → bộ chuyển đổi tạo cột mới.
3. Thống kê (parquet gốc): miền {0, 1}, không NaN; mỗi cột khác 0 ở 1–2 dòng; 28 dòng / 77,8 triệu dòng (ARM, MIPS, x86;
   MIPSEL không có); 28 Hash (24 Mirai, 2 DarkNexus, 2 Benign); 28/28 ở dòng cuối của Hash.
4. Tên đầy đủ: 8/23 suy ra duy nhất (cloc → clock_gettime, gettime → gettimeofday, na → nanosleep, readlin → readlink,
   rt_sigact → rt_sigaction, socke → socket, setso → setsockopt, ioct → ioctl); 15/23 mơ hồ (Call_g > 14 ứng viên,
   Call_s > 25). Phụ lục: bảng 23 dòng (cột, kiến trúc, tên có thể, số dòng ≠ 0, nhãn Hash, vị trí, độ dài bản ghi).
5. Chỉ bỏ cột, không bỏ dòng / mẫu (trả lời "xác nhận dòng bỏ là benign": không có dòng nào bị bỏ).
6. Ảnh hưởng: ước lượng ≤ 1/157 ≈ 0,0064 vào mean; thí nghiệm thêm 69 đặc trưng vào LightGBM family: kiểm định 0,7589
   [0,6702–0,8434] → 0,7589; kiểm thử 0,7951 [0,6781–0,8696] → 0,7951 — giống hệt (mô hình không dùng).
7. Không ghép về tên đầy đủ: 15/23 không xác định; 8 còn lại chỉ thêm 1 lần đếm ở 1–2 mẫu, không đổi kết quả.
8. Nguồn: description.xlsx, mã sandbox tác giả; số liệu nhóm đo. (Script ở scratchpad → script phụ lục.)

### Bước 4 bổ sung (20/12): bước phân tích miền giá trị + lát cắt 23 cột — ✅ đã duyệt
Nhóm yêu cầu: phân tích miền giá trị toàn bộ 3 nguồn × 4 kiến trúc, output lên git, trích nguồn; cắt lát 23 cột vào báo cáo, rationale rõ.
- Script `docs/review/scripts/tamhv14_domain.py` (tạo ở commit `afd642f` dưới tên `src/offline/exp_domain.py`, bước `domain` của `run_offline.py`; 20/12 chuyển ra docs/review, thêm tiền tố, bỏ khỏi pipeline chung); đầu ra `docs/review/tamhv14_domain/`: tamhv14_columns.csv (2.325 cột), tamhv14_cross_arch.csv, tamhv14_truncated_23.csv, tamhv14_summary.json. Chạy từ gốc repo: `python docs/review/scripts/tamhv14_domain.py` (~5,5 phút). Chạy lại 20/12 (duckdb 1.5.6 theo `src/requirements.txt`; bản 2.x không chạy được): mọi số đếm, min, max, trung bình khớp bản đã commit; chỉ phân vị xấp xỉ (`approx_quantile`, p01/p50/p99) lệch nhẹ giữa các lần chạy (21/2.325 ô p99 của columns, 45/8.449 ô p50/p99 của distribution), cùng giá trị chuỗi mẫu và thứ tự Hash trong ô. Tệp giữ bản đã commit. Khi trích phân vị vào báo cáo ghi là giá trị xấp xỉ.
- Kết quả phụ: mọi cột `Call_*` strace ở 4 kiến trúc là số nguyên 0–20, không thiếu (dùng cho bước 7); pcap `Rate` có giá trị vô cực ở cả 4 kiến trúc (563/449/540/483 dòng); mô tả khớp description.xlsx: sar, pcap 100%, strace 99,8%.

**Tóm tắt theo kiến trúc**

| Kiến trúc | Số cột bị cắt | Tổng dòng strace | Số dòng khác 0 | Số Hash khác 0 (nhãn) | Dòng khác 0 là dòng cuối của Hash |
|---|---|---|---|---|---|
| ARM | 12 | 21.989.296 | 15 | 15 (Mirai 14, Benign 1) | 15/15 |
| MIPS | 3 | 29.993.871 | 3 | 3 (DarkNexus 1, Benign 1, Mirai 1) | 3/3 |
| MIPSEL | 0 | 27.622.368 | 0 | 0 | — |
| x86 | 9 | 25.854.653 | 10 | 10 (Mirai 9, DarkNexus 1) | 10/10 |

**Chi tiết từng cột (phụ lục)**

| Cột | Kiến trúc | Miền giá trị | Số dòng khác 0 | Hash : nhãn | Độ dài bản ghi | Tên đầy đủ có thể |
|---|---|---|---|---|---|---|
| `Call_cloc` | ARM | {0, 1} | 1 | 73ae75f7:Benign | 3879 | clock_gettime |
| `Call_g` | ARM | {0, 1} | 1 | 71ba2e9b:Mirai | 3236 | 14 ứng viên |
| `Call_ge` | ARM | {0, 1} | 2 | 5baaa1df:Mirai; 15719089:Mirai | 3220; 3106 | 14 ứng viên |
| `Call_get` | ARM | {0, 1} | 2 | 54640feb:Mirai; 0ad3d4a0:Mirai | 3105; 3403 | 14 ứng viên |
| `Call_gett` | ARM | {0, 1} | 2 | ea812e83:Mirai; f395406e:Mirai | 2439; 6383 | gettid, gettimeofday |
| `Call_getti` | ARM | {0, 1} | 1 | 2711b285:Mirai | 4732 | gettid, gettimeofday |
| `Call_gettime` | ARM | {0, 1} | 1 | b06692c1:Mirai | 45349 | gettimeofday |
| `Call_na` | ARM | {0, 1} | 1 | b1a3a339:Mirai | 157 | nanosleep |
| `Call_readlin` | ARM | {0, 1} | 1 | a13c6c32:Mirai | 2952 | readlink |
| `Call_rt_` | ARM | {0, 1} | 1 | 7ba04865:Mirai | 3150 | rt_sigaction, rt_sigprocmask, rt_sigreturn |
| `Call_rt_sigact` | ARM | {0, 1} | 1 | b41f4a2e:Mirai | 244 | rt_sigaction |
| `Call_socke` | ARM | {0, 1} | 1 | 5d17639f:Mirai | 3059 | socket |
| `Call_rt_si` | MIPS | {0, 1} | 1 | d153a697:DarkNexus | 324 | 4 ứng viên |
| `Call_setso` | MIPS | {0, 1} | 1 | 1d944984:Benign | 308 | setsockopt |
| `Call_wri` | MIPS | {0, 1} | 1 | 4bbe96b9:Mirai | 602 | write, writev |
| `Call_fc` | x86 | {0, 1} | 1 | ee1a5f58:Mirai | 2635 | fcntl, fcntl64 |
| `Call_g` | x86 | {0, 1} | 1 | 610d50e1:DarkNexus | 36450 | 14 ứng viên |
| `Call_getd` | x86 | {0, 1} | 1 | 54bb2281:Mirai | 1622 | getdents, getdents64 |
| `Call_ioct` | x86 | {0, 1} | 1 | 5036306b:Mirai | 112261 | ioctl |
| `Call_r` | x86 | {0, 1} | 1 | 0aecb650:Mirai | 7118 | 13 ứng viên |
| `Call_re` | x86 | {0, 1} | 1 | 732e8dac:Mirai | 4317 | 8 ứng viên |
| `Call_rt_sig` | x86 | {0, 1} | 1 | 109bfa41:Mirai | 4735 | 4 ứng viên |
| `Call_s` | x86 | {0, 1} | 1 | b70380af:Mirai | 1375 | 25 ứng viên |
| `Call_tim` | x86 | {0, 1} | 2 | 04623ccf:Mirai; 4b4f335d:Mirai | 4526; 3400 | time, times |

### Bước 4 bổ sung (20/12): phân bố giá trị (theo lời dặn của thầy) — ✅ đã duyệt
Script `tamhv14_domain.py` thêm (commit `2b6c7c0`): `tamhv14_distribution.csv` (mỗi cột × kiến trúc × nhóm nhãn Benign / Mirai / mã độc
khác / Unknown: số dòng, tỉ lệ khác 0, trung bình, phân vị 1/50/99, max, số Hash khác 0) và `tamhv14_sparse_columns.csv`
(mọi cột số khác 0 ở 1–70 Hash, mỗi Hash một dòng: nhãn, số dòng khác 0, độ dài bản ghi, vị trí từ cuối).
Chạy riêng: `python docs/review/scripts/tamhv14_domain.py --only dist` (~5 phút).

Kết quả "giá trị rải rác" (328 cặp cột–kiến trúc khác 0 ở ≤ 70 Hash):

| Nhóm | Số cặp (cột, kiến trúc) | Số lượt Hash có giá trị khác 0 | Chỉ 1 dòng khác 0 | Dòng khác 0 là dòng cuối | Nhãn |
|---|---|---|---|---|---|
| 23 cột cắt cụt (loại) | 24 (strace) | 28 | 100% | 100% | Mirai 24, Benign 2, DarkNexus 2 |
| Cột rải rác khác (giữ) | 304 (strace 208, sar 84, pcap 12) | 4.034 | 15,4% | 11,2% | Mirai 2.037, Benign 1.724, Unknown 184, Generic 53, DarkNexus 27, Gafgyt 6, Rudedevil 3 |

Rationale: tiêu chí loại không phải "hiếm" (304 cặp cột rải rác khác vẫn giữ, vì là lời gọi / bộ đếm hợp lệ, vd
`shmget`, `shmat` ở Mirai); 23 cột bị loại vì (1) tên không phải lời gọi hệ thống hợp lệ và (2) khác 0 đúng 1 dòng, luôn
ở dòng cuối (100% so với 11,2% của cột rải rác khác) = dấu vết ngắt ghi `kill -9`. Lát cắt này đưa vào báo cáo cạnh
bảng 23 cột.

## Bước 5. Chuẩn hóa tên cột lời gọi hệ thống 181 → 133 (20/12) — ✅ đã duyệt
Gom các phần đã chốt ở 1.2, 1.2-bis và "Câu hỏi: chuẩn hóa tên có làm mất ý nghĩa" thành một bước, thêm script sinh
bảng phụ lục và trả lời từng góp ý phản biện liên quan.

**1. Script và đầu ra.** `docs/review/scripts/tamhv14_rename_table.py`, thuộc phần rà soát báo cáo, không phải bước của
pipeline chung (`run_offline.py` giữ nguyên); chạy từ gốc repo `python docs/review/scripts/tamhv14_rename_table.py`, khoảng 2
giây. Script đọc lại đúng các hàm của `features.py` đang dùng
(`truncated_calls` dòng 61, `_ALIASES` dòng 39, `semantic_name` dòng 47, `_sem_groups` dòng 102, `_sem_expr` dòng
110), không đổi đặc trưng. Có kiểm tra: các bước quy tắc script ghi ra phải cho đúng kết quả của `semantic_name`.
Đầu ra `docs/review/tamhv14_rename/`:
- `tamhv14_names.csv`: 181 tên gốc, mỗi tên 1 dòng: có ở kiến trúc nào, xử lý (bỏ / giữ nguyên / đổi tên), các bước quy tắc,
  tên chung, nhóm biến thể, mã căn cứ, mô tả trong `description.xlsx`, số Hash khác 0 ở từng kiến trúc (từ `tamhv14_domain.py`).
- `tamhv14_rename_diff.txt`: dạng diff theo góp ý "dùng diff để tập trung xem 181 → 133": mỗi tên chung bị thay đổi có dòng
  `-` (tên gốc, kiến trúc, quy tắc, căn cứ) và dòng `+` (tên chung); cuối tệp là 23 cột bị bỏ.
- `tamhv14_per_arch.csv`, `tamhv14_merged_within_arch.csv`, `tamhv14_sources.csv` (câu trích nguyên văn), `tamhv14_summary.json`.

**2. Bảng thân bài** (`tamhv14_per_arch.csv`):

| Kiến trúc | `Call_*` gốc | Bỏ 23 cột cắt cụt | Sau chuẩn hóa | Số cột đổi tên | Tên chung gom ≥ 2 cột |
|---|---|---|---|---|---|
| ARM | 131 | 119 | 109 | 28 | 9 |
| MIPS | 127 | 124 | 117 | 18 | 7 |
| MIPSEL | 129 | 129 | 121 | 21 | 8 |
| x86 | 132 | 123 | 115 | 29 | 8 |
| Hợp (∪) | 181 | 158 | 133 | 37 | — |
| Giao (∩) | 87 | 87 | 92 | — | — |

Số mới: **giao tăng 87 → 92** nhờ chuẩn hóa, tức có 5 lời gọi trước đây mang tên khác nhau giữa các kiến trúc, nay được
nhận ra là có ở cả bốn kiến trúc. Đây là số đo trực tiếp cho mục đích của bước này.

**3. 37 tên đổi, chia 6 nhóm, 0 tên thiếu căn cứ** (`tamhv14_names.csv`, `tamhv14_sources.csv`):

| Nhóm biến thể | Số tên | Tên gốc | Căn cứ |
|---|---|---|---|
| Bản 64 bit trên máy 32 bit (offset, kích thước tệp, thời gian) | 13 | `_llseek`, `mmap2`, `fcntl64`, `fstat64`, `lstat64`, `stat64`, `truncate64`, `ftruncate64`, `getdents64`, `statfs64`, `sendfile64`, `clock_gettime64`, `clock_nanosleep_time64` | man-pages: llseek, mmap2, fcntl, stat, truncate, getdents, statfs, sendfile; glibc `clock_gettime.c`, `clock_nanosleep.c` |
| UID/GID 32 bit (bản cũ chỉ 16 bit) | 7 | `chown32`, `getuid32`, `geteuid32`, `getgid32`, `setuid32`, `setgid32`, `setresuid32` | man-pages: chown, getuid, getgid, setuid, setgid, setresuid ("Linux 2.4 added …32(), supporting 32-bit IDs") |
| Tín hiệu thời gian thực (`rt_`) | 4 | `rt_sigaction`, `rt_sigprocmask`, `rt_sigreturn`, `rt_sigsuspend` | man-pages: sigaction, sigprocmask, sigreturn, sigsuspend |
| Cùng hàm thư viện, nhân đặt tên lời gọi khác | 5 | `_newselect`, `ugetrlimit`, `pread64`, `pwrite64`, `prlimit64` | syscalls(2); pread(2) "pread() became pread64() … The system call numbers remained the same"; getrlimit(2) |
| Bản mới thêm tham số / cờ | 7 | `openat`, `unlinkat`, `pipe2`, `umount2`, `epoll_pwait`, `inotify_init1`, `fstatat64` | man-pages: open, unlink, pipe, umount, epoll_wait, inotify_init; glibc `fstat64.c` |
| Tên riêng của kiến trúc | 1 | `set_tls` (ARM) | syscalls(2) "ARM OABI/EABI only"; glibc `TLS_INIT_TP` |

Nguồn mới được bổ sung so với danh mục 1.2-bis: man-pages chown(2), getuid(2), getgid(2), setuid(2), setgid(2),
setresuid(2), truncate(2), getdents(2), statfs(2), sendfile(2), pread(2), getrlimit(2), sigprocmask(2), sigreturn(2),
sigsuspend(2) (cùng commit `ae6b2218`); glibc `clock_gettime.c` dòng 33–34, 68 và `clock_nanosleep.c` dòng 42–43, 48
(cùng commit `04e750e7`): với kiến trúc không có lời gọi `_time64`, glibc định nghĩa `__NR_clock_gettime64` chính là
`__NR_clock_gettime`, tức hai tên là một lời gọi. Quy tắc cắt `_time64` vì vậy có căn cứ trong mã glibc, không chỉ dựa
vào thư glibc mà tác giả bộ dữ liệu trích.

**4. Cộng số đếm trong cùng kiến trúc: biến thể nào được dùng phụ thuộc nhãn** (`tamhv14_merged_within_arch.csv`, số Hash có
giá trị khác 0):

| Kiến trúc | Tên chung | Biến thể cũ: Benign / Mirai | Biến thể mới: Benign / Mirai | Hash dùng cả hai |
|---|---|---|---|---|
| MIPS | fcntl | `fcntl` 0 / 1.475 | `fcntl64` 2.617 / 101 | 98 |
| MIPS | mmap | `mmap` 0 / 514 | `mmap2` 2.617 / 95 | 11 |
| x86 | mmap | `mmap` 0 / 837 | `mmap2` 2.570 / 142 | 160 |
| MIPS | pipe | `pipe` 509 / 34 | `pipe2` 1.688 / 0 | 448 |
| ARM | fcntl | `fcntl` 0 / 1.070 | `fcntl64` 1.980 / 1.269 | 1.068 |
| x86 | getdents | `getdents` 0 / 12 | `getdents64` 355 / 949 | 0 |

Đọc bảng: với `fcntl`, `mmap`, `lseek`, `fstat`, `getdents`, **không Hash lành tính nào** dùng tên cũ ở mọi kiến trúc
có cả hai cột, trong khi hàng trăm đến hơn một nghìn Hash Mirai dùng tên cũ. Không phải cặp nào cũng vậy: với `pipe`
và `sigreturn`, Hash lành tính dùng cả tên cũ (MIPS `pipe` 509, `sigreturn` 1.257). Vậy **tên biến thể là dấu vết của thư viện C và bộ công cụ biên dịch, không phải hành vi**, cùng loại với
"dấu vân tay khởi động" đã nêu ở mục lối tắt. Chuẩn hóa cộng hai biến thể nên xóa dấu vết này. Đây là lý do chính để
chuẩn hóa, ngoài việc khớp tên giữa các kiến trúc.

**5. Chuẩn hóa có làm mất ý nghĩa của lời gọi không** (trả lời góp ý "khác version có cùng nghĩa không"):
- Bộ dữ liệu chỉ giữ số lần gọi trong cửa sổ 20 lời gọi, đã bỏ đối số, cờ, giá trị trả về, thời gian [5 tr. 9]. Khác
  biệt giữa hai biến thể (đơn vị offset của `mmap2`, cấu trúc `flock64` của `fcntl64`, cờ của `pipe2`…) nằm ở đối số nên
  vốn không có trong dữ liệu; chuẩn hóa không làm mất thêm.
- Thông tin duy nhất bị mất là "biến thể nào được dùng", tức dấu vết bộ công cụ biên dịch (mục 4). Đây là thông tin
  nhóm chủ động loại vì là lối tắt.
- Cặp có thể khác chức năng, đều hiếm, số Hash trên ARM: `unlinkat` (có thể là `rmdir`) 2, `fstatat64` (có thể là
  `stat`/`lstat`) 2, `openat` 2, `epoll_pwait` 5. Ghi là hạn chế.
- Đo bằng thực nghiệm (LightGBM, bài toán family; `benchmark/summary.csv`, `crossarch/macro_f1_table.csv`): bộ tên gốc
  `repo` (3 × (181 + 500 + 39) = 2.160 đặc trưng, còn 23 cột cắt cụt) so với bộ chuẩn hóa `all` (2.016 đặc trưng):

  | Đánh giá | Tên gốc | Chuẩn hóa |
  |---|---|---|
  | Chia chính, kiểm định | 0,7850 | 0,7589 |
  | Chia chính, kiểm thử | 0,7535 [0,6619–0,8271] | 0,7951 [0,6844–0,8699] |
  | Giữ lại ARM | 0,233 [0,214–0,252] | 0,312 [0,298–0,324] |
  | Giữ lại x86 | 0,532 [0,503–0,555] | 0,565 [0,548–0,581] |
  | Giữ lại MIPS | 0,742 [0,708–0,768] | 0,754 [0,723–0,777] |
  | Giữ lại MIPSEL | 0,756 [0,727–0,777] | 0,753 [0,720–0,775] |

  Trên chia chính, kiểm định và kiểm thử đi ngược chiều nhau và khoảng tin cậy chồng nhau: **không kết luận được** chuẩn
  hóa tốt hơn hay kém hơn. Khi giữ lại một kiến trúc, chuẩn hóa tăng rõ ở ARM (khoảng tin cậy không chồng nhau) và x86,
  là hai kiến trúc có nhiều tên khác biệt nhất (hậu tố `32`, `set_tls`, `openat`: 28 và 29 cột đổi tên); gần như không
  đổi ở MIPS, MIPSEL (18, 21 cột đổi tên, phần lớn tên chung đã có sẵn). Bước 4 cho thấy 23 cột cắt cụt không ảnh hưởng
  kết quả, nên chênh lệch chủ yếu đến từ chuẩn hóa. Malfam cùng chiều (ARM 0,353 → 0,432; x86 0,384 → 0,449).
- Giới hạn: strace sau chuẩn hóa vẫn đoán được kiến trúc (macro-F1 0,686, tên gốc 0,689): chuẩn hóa không xóa hết dấu
  vết kiến trúc. Căn cứ glibc chỉ đúng cho chương trình dùng glibc; mã độc IoT thường liên kết tĩnh với thư viện C
  khác. Các câu trích man-pages nói về lời gọi của nhân Linux nên không phụ thuộc thư viện C.

**6. Trả lời các góp ý phản biện liên quan:**
- *"Không nên dùng từ gom, đề xuất tái phân loại":* nhóm dùng **"chuẩn hóa tên cột lời gọi hệ thống"**. Lý do: "phân
  loại" trong báo cáo đã dùng cho bài toán gán nhãn (bài toán phân loại family, malfam…), nên "tái phân loại" dễ bị hiểu
  là gán lại nhãn mẫu; bước này chỉ đưa các biến thể tên của cùng một lời gọi về một tên chung, đúng nghĩa thông dụng
  của "chuẩn hóa" (normalization) trong xử lý dữ liệu. Báo cáo ghi một câu giải thích lựa chọn này khi định nghĩa.
- *"Khi gom tên khác version là cùng nghĩa không? Nếu người tạo không có thông tin thì nhóm đề xuất xử lý":* tác giả bộ
  dữ liệu không chuẩn hóa tên (dữ liệu phát hành giữ tên gốc) nhưng mô tả mỗi cặp bằng cùng một câu trong
  `description.xlsx` và trích syscalls(2). Nhóm đề xuất xử lý và lấy căn cứ cho từng tên từ man-pages và mã glibc
  (mục 3), kèm số liệu cho thấy điều gì bị mất (mục 4, 5).
- *"Dùng diff để tập trung xem 181 → 133":* `tamhv14_rename_diff.txt`.
- *"Kiến trúc có khác nhau không? So sánh ý nghĩa: thủ công":* có, bảng mục 2 theo từng kiến trúc. Việc so sánh ý
  nghĩa là đối chiếu thủ công từng tên với man-pages và glibc; script không tự suy ra ý nghĩa mà chỉ áp hai quy tắc và
  ghi lại căn cứ đã đối chiếu (`BASIS` trong `tamhv14_rename_table.py`). Nếu dữ liệu mới có tên đổi mà chưa đối chiếu, script ghi
  "CHƯA CÓ CĂN CỨ" (hiện 0).

**7. Đoạn đề xuất cho báo cáo (mục 2.1.3, văn phong học thuật):**

> **Chuẩn hóa tên cột lời gọi hệ thống.** Cùng một lời gọi hệ thống có thể mang tên khác nhau giữa các kiến trúc và
> giữa các phiên bản nhân Linux (mục 1.2), vì vậy cột `Call_mmap2` của MIPS và `Call_mmap` của x86 ghi cùng một hành vi
> nhưng là hai cột khác nhau. Đồ án đưa các biến thể này về một tên chung (chỉ áp dụng cho cột strace; tên cột sar, pcap
> giữ nguyên) bằng hai quy tắc: (1) cắt theo mẫu: bỏ dấu `_` ở đầu, tiền tố `rt_`, hậu tố `_time64` và hậu tố `32`,
> `64`; (2) tra bảng bí danh cho các biến thể có tên khác hẳn (`mmap2` → `mmap`, `openat` → `open`, `set_tls` →
> `set_thread_area`, …) [C1]. Mỗi biến thể được đối chiếu với trang hướng dẫn Linux [M1] hoặc mã nguồn glibc [G1]–[G3];
> danh sách đầy đủ 181 tên gốc, quy tắc áp dụng, tên chung và căn cứ được trình bày ở Phụ lục …. Trong cùng một kiến
> trúc, các biến thể của cùng một lời gọi được cộng số đếm theo từng dòng; ví dụ trên ARM, `fstat` là tổng của
> `fstat`, `fstat64` và `fstatat64`. Sau khi bỏ 23 cột bị cắt cụt và chuẩn hóa, số tên lời gọi giảm từ 181 xuống 133
> (Bảng 2.x); số lời gọi có ở cả bốn kiến trúc tăng từ 87 lên 92.
>
> Thuật ngữ "chuẩn hóa" được dùng thay cho "phân loại lại" vì bước này không thay đổi nhãn của mẫu, chỉ đưa các tên
> khác nhau của cùng một lời gọi về một tên. Do bộ dữ liệu chỉ ghi số lần gọi, không ghi đối số, khác biệt giữa các
> biến thể vốn không có trong dữ liệu. Thông tin bị mất là biến thể nào được dùng; thông tin này phản ánh thư viện C và
> bộ công cụ biên dịch hơn là hành vi: trên MIPS, 2.617 mẫu lành tính chỉ dùng `fcntl64`, trong khi 1.475 mẫu Mirai
> dùng `fcntl` (Bảng 2.y). Giữ lại tên gốc vì vậy tạo điều kiện cho lối tắt (mục 1.8).

**8. Còn mở:** (a) số trang [5] cho câu "chỉ giữ số lần gọi" (đối chiếu PDF); (b) số thứ tự [M1], [G1]–[G3], [C1] khi
đưa vào danh mục tài liệu tham khảo; (c) Bảng 2.y trong báo cáo chọn mấy dòng của mục 4 (đề xuất 3 dòng: MIPS fcntl,
x86 mmap, MIPS pipe).

## Bước 6. Họ dưới 10 mẫu — bổ sung theo góp ý B4.1–B4.3 (20/12) — ✅ đã duyệt
Phần lý do đã chốt cùng bước 2 (mục "Bước 2 / bước 5 lộ trình — lý do loại họ dưới 10 mẫu"). Bước này bổ sung: script
tái lập trong repo, luật IF … THEN (B4.1), thí nghiệm "tách ra thành nhóm hiếm" (B4.2), trả lời "con gà và quả trứng"
và "nếu họ đó quá nguy hiểm thì sao".

**1. Script và đầu ra.** `docs/review/scripts/tamhv14_rare_families.py` (chạy từ gốc repo, khoảng 5 phút; cần bảng đặc
trưng trong `outputs/cache`, dựng bằng `features.build_all()`, khoảng 7 phút). Không đổi dữ liệu, split hay mô hình của
pipeline; chỉ học thêm LightGBM cùng cấu hình benchmark (300 cây, sâu 8, trọng số lớp cân bằng) và đọc bundle
`bo100_nosar` đã lưu. Đầu ra `docs/review/tamhv14_rare_families/`: `tamhv14_label_counts.csv`, `tamhv14_rare_hash.csv`,
`tamhv14_online_checks.csv`, `tamhv14_rare_class.csv`, `tamhv14_rare_class_changed.csv`, `tamhv14_summary.json`.
Kiểm tra tái lập: mô hình family 5 lớp cho macro-F1 kiểm thử **0,7951**, trùng `benchmark/summary.csv`; Hash
`2e3a8f45` có r_min = 0,012 sau 6 lần chấm, trùng bảng đo cũ ở bước 2.

**2. Luật loại (B4.1), đúng như `data.frequent_families` và `data.task_frame`:**

> IF số Hash của một họ trong bảng căn chỉnh (đủ 3 nguồn, nhãn khác Unknown) < `MIN_CLASS_HASHES` (= 10, `config.py`)
> THEN họ đó không là một lớp của bài toán family và malfam: các Hash của họ không vào tập huấn luyện, kiểm định,
> kiểm thử của hai bài toán này;
> ELSE họ đó là một lớp.
> Ở bài toán binary và ở bộ phát hiện trực tuyến, các Hash này vẫn mang nhãn mã độc, không bị loại.

Bài toán family vì vậy có **5 lớp**: Benign, Mirai, DarkNexus, Gafgyt, Generic (trả lời góp ý "mô hình 5 lớp không
thấy ở đâu": báo cáo phải ghi rõ con số và tên 5 lớp ở mục định nghĩa bài toán).

| Nhãn | Ban đầu | Sau căn chỉnh | Huấn luyện | Kiểm định | Kiểm thử | Là lớp family |
|---|---|---|---|---|---|---|
| Benign | 9.678 | 9.323 | 5.967 | 1.491 | 1.865 | có |
| Mirai | 7.602 | 7.368 | 4.715 | 1.179 | 1.474 | có |
| DarkNexus | 225 | 219 | 140 | 35 | 44 | có |
| Gafgyt | 69 | 60 | 38 | 10 | 12 | có |
| Generic | 47 | 47 | 29 | 8 | 10 | có |
| Tsunami | 3 | 3 | 2 | 1 | 0 | không |
| Agent | 2 | 2 | 2 | 0 | 0 | không |
| Rudedevil | 1 | 1 | 1 | 0 | 0 | không |
| Unknown | 2.647 | 0 | — | — | — | không |

Khoảng trống giữa họ hiếm lớn nhất (3) và họ nhỏ nhất còn là lớp (Generic 47): mọi ngưỡng từ 4 đến 47 cho cùng kết quả,
nên kết quả không phụ thuộc việc chọn đúng số 10.

**3. Các mô hình làm gì với 6 Hash bị loại** (`tamhv14_rare_hash.csv`, `tamhv14_online_checks.csv`):

| Hash | Họ | KT | Phần | Dòng strace / pcap | Family 5 lớp: đoán, P(Benign) | Binary (học không có 6 Hash): P(mã độc) | Trực tuyến `bo100_nosar` |
|---|---|---|---|---|---|---|---|
| 2e3a8f45 | Agent | ARM | train | 20 / 26 | Mirai, 6·10⁻⁸ | 1,000000 | không báo: chỉ 6 lần chấm pcap (strace 20 dòng ≤ 119), r_min 0,012 > α |
| ac32d173 | Agent | MIPSEL | train | 6.297 / 335 | Mirai, 4·10⁻⁸ | 0,999999 | báo từ pcap-1 và strace-1 |
| d7aa8821 | Rudedevil | MIPSEL | train | 279 / 207 | Mirai, 2·10⁻⁶ | 0,999999 | báo từ pcap-1 |
| a95e6c1f | Tsunami | ARM | train | 3.855 / 387 | Mirai, 5·10⁻⁹ | 1,000000 | báo từ pcap-1 |
| b04de82e | Tsunami | ARM | val | 41.225 / 32 | Mirai, 5·10⁻⁸ | 1,000000 | báo từ pcap-2 |
| b70614e7 | Tsunami | ARM | train | 3.638 / 367 | Mirai, 3·10⁻⁹ | 1,000000 | báo từ pcap-1 |

α = 0,00134 (luật `any`). Không mẫu nào bị coi là lành tính. Bộ phát hiện trực tuyến bắt 5/6; mẫu bị sót
`2e3a8f45` sót vì cùng nguyên nhân với 103 Hash Mirai bị sót (strace ngắn hơn 119 dòng nên không có lần chấm strace),
không vì thuộc họ hiếm.

**4. Thử "tách ra thành nhóm hiếm" (B4.2):** gộp Tsunami, Agent, Rudedevil thành một lớp "Hiếm" (6 Hash), bài toán 6 lớp.
- (a) Học trên tập huấn luyện (5 Hash Hiếm), chấm tập kiểm thử (0 Hash Hiếm): không Hash kiểm thử nào bị đoán là
  Hiếm. Macro-F1 của 5 lớp lớn 0,7951 → 0,8423, nhưng chỉ do **6 Hash** kiểm thử đổi dự đoán, chủ yếu ở Generic
  (10 mẫu kiểm thử, F1 0,40 → 0,625; `tamhv14_rare_class_changed.csv`). Khoảng tin cậy 95% của chênh lệch (bootstrap
  ghép cặp 1.000 lần trên tập kiểm thử) là **[−0,006; 0,106]**, chứa 0: không phân biệt được với dao động do số mẫu nhỏ
  của Generic và Gafgyt. Không dùng con số 0,8423 làm kết quả.
- (b) Bỏ-một-ra trên 6 Hash Hiếm (học với 5 Hash Hiếm còn lại, đoán Hash bị bỏ ra): **0/6** được đoán là Hiếm; cả 6
  bị đoán là Mirai, xác suất lớp Hiếm lớn nhất 1,8·10⁻⁴. Với 5 mẫu của 3 họ khác nhau, lớp "Hiếm" không học được: các
  họ này không có chung một hành vi để mô hình nhận ra.
- Kết luận: tách nhóm hiếm không thêm khả năng nhận diện họ hiếm; giữ cách làm hiện tại (loại khỏi bài toán phân họ,
  giữ ở bài toán phát hiện).

**5. "Con gà và quả trứng" và "nếu họ đó quá nguy hiểm thì sao":**
- Loại chỉ áp cho bài toán *phân họ*. Bài toán *phát hiện* (binary, trực tuyến) không cần biết họ: mô hình chỉ cần tách
  mã độc khỏi lành tính, và ngưỡng báo động được hiệu chỉnh trên dữ liệu lành tính (mục 1.10), không trên từng họ. Vì
  vậy một họ mới hoặc hiếm vẫn bị phát hiện mà không cần có trong tập huấn luyện: đo được 6/6 (binary) và 5/6 (trực
  tuyến). Vòng lặp "cần mẫu để học họ, cần học họ để phát hiện" không xảy ra với phát hiện.
- Với phân họ, vòng lặp có thật: chưa đủ mẫu thì không học được họ. Cách đi ra: mẫu bị phát hiện là mã độc nhưng không
  khớp họ nào được đưa đi phân tích và lưu lại; khi một họ đủ số mẫu tối thiểu thì thêm làm lớp mới và học lại.
- Nếu một họ hiếm nguy hiểm: rủi ro đo được không phải bỏ sót (mẫu vẫn bị báo động) mà là **gán sai họ** (cả 6 thành
  Mirai). Phản ứng dựa trên họ (vd chặn theo kiểu tấn công của Mirai) có thể sai. Hệ thống hiện chưa có cách nói "không
  thuộc họ nào đã biết"; đây là hạn chế, ghi ở hướng phát triển.

**6. Hướng phát triển (B4.3):** (1) thu thêm mẫu của các họ hiếm; (2) hai tầng: phát hiện trước, phân họ sau, chỉ trả
họ khi đủ tin cậy; (3) nhãn "họ chưa xác định": dùng tỉ lệ vượt r (mục 1.10) tính trên từng họ đã biết, nếu mẫu hiếm
gặp với mọi họ thì từ chối gán họ [9]; (4) đánh giá trên họ không có trong huấn luyện (bỏ cả một họ ra khi học), cách
làm của [9], [17]; nguồn mới cần kiểm: CADE (Yang và cộng sự, USENIX Security 2021).

**7. Đoạn đề xuất cho báo cáo (mục định nghĩa bài toán, Chương 2):**

> Bài toán family gồm 5 lớp: Benign, Mirai, DarkNexus, Gafgyt và Generic. Một họ chỉ được dùng làm lớp khi có ít nhất 10
> Hash trong bảng đã căn chỉnh; ba họ Tsunami (3 Hash), Agent (2) và Rudedevil (1) không đạt điều kiện này nên không
> tham gia bài toán family và malfam, nhưng vẫn mang nhãn mã độc trong bài toán binary và trong đánh giá phát hiện trực
> tuyến. Vì họ nhỏ nhất còn lại (Generic) có 47 Hash, mọi ngưỡng từ 4 đến 47 cho cùng tập lớp. Với 6 Hash này, không
> thể đánh giá một lớp riêng: tập kiểm thử không có Hash nào, tập kiểm định có 1. Thí nghiệm gộp ba họ thành một lớp
> "hiếm" cho thấy mô hình không nhận ra lớp này (0/6 Hash được đoán đúng khi bỏ-một-ra). Ở chiều ngược lại, cả 6 Hash
> đều bị mô hình binary xếp là mã độc và 5/6 bị bộ phát hiện trực tuyến báo động; Hash còn lại bị sót vì bản ghi strace
> quá ngắn, giống các Hash Mirai bị sót (mục 3.2). Như vậy việc loại các họ này chỉ ảnh hưởng đến khả năng gọi đúng tên
> họ, không ảnh hưởng đến khả năng phát hiện; khả năng nhận ra họ chưa biết được để ở hướng phát triển.

**8. Còn mở:** số mục 1.10, 3.2 và [9], [17] theo đánh số cuối; kiểm nguồn CADE.

## Bước 7. Hợp cột 4 kiến trúc: cùng tên có cùng nghĩa, cùng miền giá trị không (20/12) — ✅ đã duyệt, chọn cách A
Góp ý: "căn cứ map cùng tên cột cho 4 kiến trúc"; "xem mỗi tập dữ liệu là một tập hợp, nhất quán về tên cột, về miền
giá trị trên từng cột … đồng bộ lệch hoặc phải chứng minh"; "tên cột phải có thuộc tính tương hợp, miền giá trị phải
chung"; "cài 1 Linux ở tầng trên để tương đồng"; "chiều dài bộ nhớ cơ sở"; "đưa về 1 phần cứng, nghiên cứu khả thi".

**1. Script và đầu ra.** `docs/review/scripts/tamhv14_crossarch_consistency.py` (chạy từ gốc repo, khoảng 10 giây; cần
`outputs/cache/feature_meta.json` và `docs/review/tamhv14_domain/`). Chỉ đọc dữ liệu và kết quả có sẵn, không học mô
hình. Đầu ra `docs/review/tamhv14_crossarch/`: `tamhv14_sets.csv`, `tamhv14_sar_identity.csv`,
`tamhv14_sar_columns.csv`, `tamhv14_domain_cross.csv`, `tamhv14_model_usage.csv`, `tamhv14_summary.json`.

**2. Phát biểu điều kiện ghép (đề xuất cho báo cáo).** Với nguồn s và kiến trúc a, C_a^s là tập tên cột số. Bảng đầu
vào dùng hợp U^s = ∪_a C_a^s; I^s = ∩_a C_a^s là các cột có ở cả bốn kiến trúc. Ghép hai cột cùng tên c của hai kiến
trúc a, b thành một đặc trưng chỉ hợp lệ khi:
- (Đ1) cùng nghĩa: c ở a và c ở b được tính bằng cùng một công thức trên cùng một loại đối tượng (cùng lời gọi, cùng
  bộ đếm của cùng thiết bị, cùng trường của gói tin);
- (Đ2) cùng miền giá trị: cùng kiểu, cùng đơn vị, khoảng giá trị so sánh được.
Cột ∈ U \ C_a được điền 0 (strace: lời gọi không xảy ra) hoặc để trống (sar: bộ đếm không tồn tại), như đã chốt ở 1.3.

| Nguồn | ARM | MIPS | MIPSEL | x86 | Hợp U | Giao I |
|---|---|---|---|---|---|---|
| strace (tên chung) | 109 | 117 | 121 | 115 | 133 | 92 |
| sar (tên gốc) | 443 | 373 | 373 | 374 | 500 | 313 |
| pcap | 39 | 39 | 39 | 39 | 39 | 39 |

**3. Kết quả kiểm theo nguồn.**
- **strace: thỏa Đ1 và Đ2.** Đ1 nhờ chuẩn hóa tên (bước 5). Đ2: mọi cột là số nguyên 0–20 ở cả bốn kiến trúc; 0/139
  cột có khoảng [p01, p99] không giao nhau giữa hai kiến trúc.
- **pcap: thỏa Đ1 và Đ2.** Đ1: 39 cột do cùng bộ chuyển đổi tính trên máy chủ từ gói tin bắt ở card mạng ảo, không
  phụ thuộc kiến trúc của máy ảo. Đ2: 0/39 cột có khoảng không giao nhau. Một khác biệt nhỏ: `SSH` chỉ khác 0 ở x86.
- **sar: chỉ thỏa một phần.** Tên cột do `sadf` sinh theo hai kiểu, và hai kiểu cho kết quả khác nhau:
  - *Cột vô hướng* (193 cột, đều ∈ I), vd `memory.memfree`, `kernel.file-nr`, `queue.runq-sz`: một đại lượng của cả
    máy, do cùng nhân Linux tính, nên **thỏa Đ1**. Nhưng **24 cột không thỏa Đ2**: khoảng giá trị không giao nhau giữa
    kiến trúc vì cấu hình máy ảo khác nhau. Ví dụ bộ nhớ: trung vị memfree + trung vị memused ≈ 141 MiB (ARM), 132 MiB (MIPS),
    511 MiB (MIPSEL), 509 MiB (x86), tức máy ảo ARM, MIPS có khoảng 128 MiB RAM, MIPSEL, x86 khoảng 512 MiB; số socket IPv4 của
    ARM bằng 0 ở trung vị, các kiến trúc khác 2–3.
  - *Cột theo chỉ số* (vd `network.net-dev[1].rxpck`): chỉ số k là thứ tự thiết bị do `sadf` liệt kê, thiết bị nào thì
    do cột định danh cùng nhóm cho biết. Đọc cột định danh ở từng kiến trúc (`tamhv14_sar_identity.csv`):

    | Nhóm, chỉ số | ARM | MIPS | MIPSEL | x86 |
    |---|---|---|---|---|
    | `network.net-dev[1]` | eth1 | eth0 | eth0 | eth0 |
    | `network.net-dev[2]` | br-lan | hwsim0 | hwsim0 | br-lan |
    | `network.net-dev[3]` | eth0 | br-lan | br-lan | — |
    | `disk[0]` | dev254-0 | sda | sda | sda |
    | `interrupts[2]` | ngắt 1 | ngắt 2 | ngắt 2 | ngắt 1 |
    | `interrupts[3]` | ngắt 2 | ngắt 3 | ngắt 3 | ngắt 4 (7 Hash: ngắt 8) |
    | `interrupts[9]` | ngắt 8 | ngắt 20 | ngắt 20 | ngắt 15 (9 Hash: NMI) |

    Khớp ở `cpu-load`, `network.softnet`, `serial`, `filesystems[0]`, `power-management.cpu-frequency`,
    `network.net-dev[0]` (lo), `interrupts[0]` (tổng), `interrupts[1]` (ngắt 0). Lệch ở `network.net-dev[1–3]`,
    `network.net-edev[1–3]`, `disk[0]` và 27 chỉ số của `interrupts`. Trong I (313 cột): **193 vô hướng, 55 theo chỉ số
    khớp, 65 theo chỉ số lệch** (không thỏa Đ1: cùng tên nhưng là thiết bị hoặc đường ngắt khác). Trong U (500 cột):
    193 / 87 / 144, thêm 76 cột chỉ có ở một kiến trúc. Ngoài ra trên x86, 9 Hash (đều Mirai hoặc Unknown, thu ngày
    28/06/2025) có thứ tự ngắt khác các Hash x86 còn lại.
  - *Cột định danh bị dùng làm đặc trưng:* 71 cột định danh có kiểu số (65 cột `interrupts[k].intr` = số hiệu ngắt,
    `serial[k].line`, …) nên lọt vào bảng đặc trưng; giá trị gần như là hằng số theo kiến trúc, chỉ mang thông tin
    "đây là kiến trúc nào".

**4. Ảnh hưởng tới mô hình** (`tamhv14_model_usage.csv`):
- Mô hình gọn K* = 100 (`select/selected_features.json`) có 38 đặc trưng sar: 16 vô hướng, 13 theo chỉ số khớp,
  **9 theo chỉ số lệch** (`disk_0` 3 đặc trưng, trong đó `sar_disk_0_avgqu_sz_mean` hạng 6; `network_net_dev_1` 4;
  `interrupts_6` 2). Không có cột định danh.
- 50 đặc trưng SHAP cao nhất của LightGBM đầy đủ (`explain/global_top.csv`) có 15 đặc trưng sar, **4 theo chỉ số lệch**
  (`disk_0` 3, `network_net_dev_1_txpck_std`).
- Mô hình trực tuyến kết quả cuối `bo100_nosar` **không dùng sar**, nên không bị ảnh hưởng.
- Liên hệ kết quả đã có: khi giữ lại ARM, macro-F1 bộ sar chung chỉ 0,145 (strace chung 0,506; `crossarch`), phù hợp với
  việc sar của ARM khác thiết bị và khác cấu hình bộ nhớ.

**5. "Cài một Linux ở tầng trên" và "chiều dài bộ nhớ cơ sở".**
- Cả bốn máy ảo chạy nhân Linux với OpenWrt [5]. Các lời gọi hệ thống là giao diện của nhân Linux, giống nhau về chức
  năng trên mọi kiến trúc; khác biệt chỉ ở bảng số hiệu và các biến thể ABI (bước 5). Tài liệu QEMU dùng chính lập luận
  này: "Generally the same system calls exist on all versions of the kernel so QEMU includes a generic system call
  translator. The translator takes care of adjusting endianness, 32/64 bit parameter size and then calling the
  equivalent host system call" [Q1]. Lớp Linux chung vì vậy là căn cứ cho Đ1 của **strace** và cho các cột sar vô hướng.
- Lớp Linux chung **không** làm phần cứng ảo giống nhau: card mạng, đĩa, bộ điều khiển ngắt và dung lượng RAM do cấu
  hình QEMU của từng kiến trúc quyết định, nên các cột sar theo chỉ số và các cột dung lượng không đồng bộ được chỉ bằng
  việc cùng chạy Linux (mục 3).
- Chiều dài từ (word size): cả bốn kiến trúc đều 32 bit (mục 1.2), nên cùng có các biến thể lời gọi 64 bit cho máy 32 bit
  (`fcntl64`, `_llseek`, `mmap2`) và cùng giới hạn bộ đếm 32 bit. Dấu vết: `interrupts[3].CPU0` của x86 có giá trị lớn
  nhất 4.294.965.443 ≈ 2³², tức bộ đếm bị tràn vòng; cột này nên coi là giá trị bất thường.

**6. Hướng "đưa về một phần cứng": khả thi đến đâu.**
- Không chạy được trực tiếp: tệp ELF của ARM, MIPS không chạy trên CPU x86 (header ELF ghi kiến trúc đích, mục 1.2).
- (a) Giả lập chế độ người dùng (QEMU user-mode): chạy tệp ARM/MIPS trên một máy Linux x86, QEMU dịch lời gọi sang
  lời gọi của nhân máy chủ [Q1]. Ưu: một nhân, một bảng lời gọi, một phần cứng, nên sar và tên lời gọi đồng nhất ngay từ
  nguồn. Nhược: `strace` thật không theo dõi được chương trình bên trong ("the actual 'strace' program will not work
  because the user space emulator hasn't implemented ptrace"), còn `QEMU_STRACE` "at the moment … is incomplete" [Q1];
  không có hệ thống đầy đủ (init, dịch vụ, cấu hình mạng của thiết bị), nên mã độc dò môi trường có thể chạy khác. Phải
  làm thử nghiệm so sánh với dữ liệu hiện tại trước khi dùng.
- (b) Giữ giả lập toàn hệ thống nhưng thống nhất cấu hình máy ảo: cùng dung lượng RAM, cùng loại card mạng, cùng thứ tự
  giao diện, cùng loại đĩa cho cả bốn kiến trúc. Khả thi hơn (a) và giữ hành vi đầy đủ, nhưng phải thu lại dữ liệu; bộ
  điều khiển ngắt vẫn khác theo bo mạch nên cột `interrupts` vẫn không ghép theo chỉ số được.
- (c) Xử lý ở phía dữ liệu, không thu lại: ghép cột sar theo **tên thiết bị** (iface, tên ngắt) thay vì theo chỉ số;
  bỏ các cột định danh khỏi đặc trưng; quy các cột dung lượng về tỉ lệ (vd `memused-percent` thay cho `memused`). Rẻ
  nhất, nhưng đổi bảng đặc trưng nên phải chạy lại toàn bộ kết quả ngoại tuyến.
- Đề xuất cho báo cáo: (c) là việc gần nhất, (b) là hướng thu dữ liệu, (a) là hướng nghiên cứu cần thử nghiệm.

**7. Việc cần nhóm quyết (đây là chỗ báo cáo ↔ code lệch với điều kiện Đ1):** code hiện ghép sar theo tên cột gốc, kể
cả 65 cột theo chỉ số lệch và 9 cột định danh trong I. Hai cách:
- (A) Giữ code, báo cáo ghi đúng: phát biểu Đ1, Đ2; bảng mục 3; ghi rõ 65/313 cột sar chung không thỏa Đ1, 24 cột vô
  hướng không thỏa Đ2, mô hình gọn K* dùng 9 đặc trưng loại này; mô hình trực tuyến kết quả cuối không dùng sar; đưa
  (c) vào hướng phát triển. Không phải chạy lại.
- (B) Sửa code theo (c) rồi chạy lại toàn bộ kết quả ngoại tuyến (benchmark, chọn đặc trưng, SHAP, LOAO). Đúng hơn về
  phương pháp nhưng đổi mọi con số đã chốt ở báo cáo và slide.
- Claude đề xuất (A) cho bản nộp lại, (B) là việc sau bảo vệ.
- ✅ **Đã chốt (20/12): cách A.** Giữ code; báo cáo ghi Đ1, Đ2, bảng mục 3, số cột lệch, ảnh hưởng tới mô hình gọn K*;
  tách hai chuyện: lối tắt môi trường (lý do bỏ sar ở trực tuyến, sửa câu Bảng 2.4 theo phép thử bổ sung) và ghép sai
  nghĩa (hạn chế của bảng đặc trưng ngoại tuyến); hướng (c), (b), (a) vào hướng phát triển.

**8. Nguồn mới:** [Q1] QEMU documentation, "QEMU User space emulator" (`docs/user/main.rst`, commit `e3245deb`,
https://gitlab.com/qemu-project/qemu/-/blob/e3245deb0de0f44ac2b779cda2ff21fb0f1b0e49/docs/user/main.rst), các mục
"System call translation" và "QEMU_STRACE".

### Bước 7 bổ sung: lệch ý nghĩa có phải lý do bỏ sar không (phép thử, 20/12) — ✅ đã duyệt
Câu hỏi: báo cáo bỏ sar ở phần trực tuyến vì "dấu vết môi trường" (Bảng 2.4, mục 2.2.1; DECISIONS D5, D19). Bước ghép
sar theo tên (`features.py:205`, `pd.concat`) không có kiểm tra nghĩa. Dấu vết kiến trúc / đợt thu có phải do các cột
ghép sai nghĩa gây ra không?

**Script:** `docs/review/scripts/tamhv14_sar_probe.py` (khoảng 1 phút), đầu ra `docs/review/tamhv14_sar_probe/`. Dùng
đúng đầu dò của `exp_audit` (`_fit_eval`: LightGBM cấu hình benchmark, học trên huấn luyện, chấm trên kiểm thử của
split chính, bootstrap 300 lần), chỉ đổi tập cột sar. Tập cột lấy từ phân loại bước 7: `giao` (312 tên sau làm sạch,
do `filesystems[0].Iused` và `%Iused` trùng tên), `D1` (giao, bỏ cột theo chỉ số lệch và cột định danh: 245 cột),
`D1_D2` (D1, bỏ thêm cột có khoảng giá trị không giao nhau giữa kiến trúc: 214 cột), `lech` (chỉ cột theo chỉ số lệch
và cột định danh: 67 cột).

| Đầu dò (macro-F1 kiểm thử) | Toàn bộ sar | Giao | D1 | D1 + D2 | Chỉ cột lệch |
|---|---|---|---|---|---|
| Đoán kiến trúc | 1,000 | 1,000 | 1,000 | 0,957 [0,950–0,963] | 0,904 |
| Lành tính / Mirai, cả lần chạy | 0,998 | 0,999 | 0,998 | 0,994 | 0,978 |
| Lành tính / Mirai, **chỉ 1 giây sar đầu** | 0,996 | 0,996 | 0,995 | **0,991** [0,987–0,994] | 0,898 |
| Tháng thu, mã độc ARM | 0,532 | 0,532 | 0,535 | 0,563 | 0,552 |

Tham chiếu từ `audit/7_arch_probe.csv` và `6_month_probe.csv`: đoán kiến trúc bằng strace 0,686, pcap 0,716; đoán tháng
mã độc ARM bằng lớp đa số 0,428, strace 0,507, pcap 0,502, độ dài 0,523.

**Đọc kết quả:**
1. **Lệch ý nghĩa không phải nguyên nhân của dấu vết.** Bỏ hết 65 cột lệch và các cột định danh (tập D1), sar vẫn đoán
   kiến trúc 1,000 và tách lành tính / Mirai từ giây đầu 0,995. Bỏ thêm các cột lệch miền (D1 + D2) chỉ giảm còn 0,957
   và 0,991. Dấu vết nằm cả trong những cột ghép đúng nghĩa, đúng miền.
2. **Lý do bỏ sar của báo cáo vẫn đứng, và có bằng chứng rõ hơn:** chỉ với **1 giây** sar đầu tiên, khi chương trình gần
   như chưa chạy, sar đã tách lành tính / Mirai với macro-F1 0,991 ngay cả trên các cột thỏa D1, D2. Lành tính và mã
   độc được thu ở hai đợt khác nhau (01/2026 và 2025), nên dấu hiệu này phản ánh trạng thái máy ảo của từng đợt, không
   phải hành vi. Đây là căn cứ của D5 ("2 giây SAR đầu đã đạt TPR 100%") và D19.
3. **Câu "sar đoán được đợt thu thập của mã độc" trong Bảng 2.4 không được số liệu đỡ:** trong cùng kiến trúc ARM, sar
   đoán tháng thu của mã độc chỉ 0,53, ngang strace, pcap, độ dài (khoảng 0,50–0,52). Con số 0,876 ở phạm vi bốn kiến
   trúc chỉ phản ánh kiến trúc (tháng trùng kiến trúc; đoán bằng kiến trúc được 0,894). Đề xuất sửa Bảng 2.4: thay "đoán
   được đợt thu thập của mã độc" bằng "chỉ với 1 giây sar đầu tiên đã tách lành tính / Mirai với macro-F1 0,99, khi
   chương trình gần như chưa chạy".
4. **Lệch ý nghĩa là vấn đề riêng, độc lập:** nó làm sai định nghĩa đặc trưng (bước 7, điều kiện Đ1) chứ không giải thích
   lối tắt. Hai việc nên viết tách nhau trong báo cáo: (a) lối tắt môi trường → lý do bỏ sar ở phần trực tuyến;
   (b) ghép sai nghĩa → hạn chế của bảng đặc trưng ngoại tuyến, hướng sửa (c) ở mục 6 trên.

**Trả lời câu hỏi "có rationale hay làm mù":** quyết định bỏ sar ở phần trực tuyến có căn cứ thực nghiệm từ trước
(D5 20/10, D19 01/11, kèm phép thử sandbox 39/40 → 5/40 báo nhầm). Bước ghép sar theo tên ở bảng đặc trưng thì không có
căn cứ, không được kiểm, cho đến bước 7 này.

## Bước 9. Phát hiện trực tuyến: bỏ 100 lời gọi đầu, p / r / α (20/12) — ✅ đã duyệt (kèm câu sửa về số mô hình)
Script `docs/review/scripts/tamhv14_online.py` (commit `f9470e7`), đầu ra `docs/review/tamhv14_online/`; chạy từ gốc repo
`python docs/review/scripts/tamhv14_online.py` (~30 s khi đã có bảng đặc trưng). Tái lập từ bundle
`outputs/models/shortcut/bo100_nosar/bundle_mirai.pkl` bằng đúng mã máy biên (`stream_features`, `stream_policy`), không học lại.

**Đã kiểm (tamhv14_summary.json):** α bundle = 0,0013404825737265414 = số liền dưới 2/1.492; tính lại theo 3 bước
(τ = 1%, k = ⌊0,01 × 1.491⌋ = 14, r_min thứ 15 = 2/1.492) → trùng α bundle; 35.117 lần chấm của 2.670 Hash kiểm định;
báo nhầm 10/1.491, phát hiện 1.076/1.179 (khớp `shortcut/alarm_val.csv`); "r ≤ α" ⇔ "p > t" ở 35.117/35.117 lần chấm;
103/103 Mirai bị sót không có lần chấm strace nào.

**Nội dung đề xuất cho báo cáo (mục 2.2):**
1. **Chọn cấu hình — thử nghiệm biến thể** (`tamhv14_variants.csv`, lát cắt từ `shortcut/alarm_val.csv`; đồng hồ strace
   giả định U):

| Biến thể (thử nghiệm) | Luật | Báo nhầm (/1.491) | Phát hiện ≤ 1 s | ≤ 10 s | Tổng |
|---|---|---|---|---|---|
| main (có sar, không bỏ lời gọi đầu) | any | 14 | 100% | 100% | 100% |
| main | chỉ sar | 13 | 99,8% | 100% | 100% |
| main | chỉ strace | 14 | 68,9% | 76,1% | 100% |
| bo100 | chỉ strace | 10 | 11,2% | 64,8% | 70,4% |
| main_nosar | any | 8 | 71,8% | 85,1% | 100% |
| **bo100_nosar (chốt)** | any | **10** | **27,0%** | **81,6%** | **91,3%** |

   Đọc: các biến thể còn lối tắt (sar, lời gọi khởi động) bắt gần như mọi Mirai ngay giây đầu — không phản ánh hành vi;
   bỏ hai lối tắt làm phát hiện ≤ 1 s giảm 100% → 27,0%, tổng còn 91,3%: đây là cái giá của việc không dựa vào lối tắt.
2. **Bỏ 100 lời gọi đầu:** `SKIP_ROWS = 100 + 20 − 1 = 119` dòng (`stream_policy.py`); dòng đầu tiên được dùng là cửa sổ
   lời gọi #101–#120.
3. **Mô hình theo mốc:** 16 mô hình (`tamhv14_models.csv`): pcap-1…pcap-50 (117 đặc trưng), strace-1…strace-1000 (399).
4. **Tập hiệu chỉnh:** 1.491 Hash lành tính tập kiểm định (pcap); 1.167 Hash có > 119 dòng strace (strace).
5. **Chọn α (bảng `tamhv14_alpha_steps.csv`):** r_min của 1.491 Hash lành tính sắp tăng: hạng 1–5 = 1/1.492 (b = 0 ở mô
   hình pcap), hạng 6–10 = 1/1.168 (b = 0 ở mô hình strace), hạng 11–15 = 2/1.492, hạng 16 = 2/1.168; k = 14 → α ngay
   dưới hạng 15 = 2/1.492 ≈ 0,00134 → đúng 10 Hash lành tính bị báo (10 Hash có b = 0 ở ít nhất một mô hình).
6. **Hệ quả minh họa:** với α này, r ≤ α ⇔ b = 0 ⇔ p > t (t = xác suất Mirai lớn nhất của tập hiệu chỉnh, bỏ chính
   Hash nếu thuộc tập) → bảng nhóm theo mô hình (`tamhv14_example_groups.csv`, pcap-20 và strace-2: 3 Hash hiệu chỉnh
   cao nhất + 5 Hash ví dụ) + mã giả Thuật toán 2.1 (chọn α), 2.2 (quyết định).
7. **Độ nhạy τ (thử nghiệm, `tamhv14_alpha_by_target.csv`):** 1% → α 0,00134, b ≤ 0 / 0 (pcap / strace), 10/1.491,
   1.076/1.179; 2% → 0,00335, b ≤ 3 / 2, 28/1.491, 1.096/1.179; 5% → 0,00685, b ≤ 9 / 6, 72/1.491, 1.108/1.179.
8. **Hạn chế:** 103 Mirai bị sót đều không có lần chấm strace (bản ghi ≤ 119 dòng; 99/103 ARM) → chỉ còn pcap.
**Làm rõ bước 9 (20/12): bảng biến thể đã huấn luyện những mô hình nào?** `exp_shortcut.py` (E11) dòng 102–113: học trên
tập huấn luyện, LightGBM 150 cây, lr 0,2; tập hiệu chỉnh = Hash lành tính kiểm định. Huấn luyện thật: `main` 24 mô hình
(strace 10 + sar 8 + pcap 6); `bo100` 10 mô hình strace (bỏ 119 dòng); `activity`, `activity_nodisk` 8 + 8 mô hình sar —
tổng 50. Nhóm nosar KHÔNG học thêm (`_parts` dòng 140–147): `main_nosar` = strace main + pcap main; `bo100_nosar` =
strace bo100 (10) + pcap main (6) = 16, bộ duy nhất lưu bundle (`SAVE_FSETS`). Mỗi luật có α riêng chọn theo quy tắc 1%.
Chỉ dòng bo100_nosar được script bước 9 tái lập độc lập; các dòng khác là lát cắt `shortcut/alarm_val.csv`, tái lập bằng
`python -m offline.exp_shortcut` (~5 phút, học lại 50 mô hình). Câu báo cáo sửa: "Thử nghiệm E11 huấn luyện các mô hình
theo mốc cho từng nguồn và một bộ mô hình strace sau khi bỏ 100 lời gọi đầu; các cấu hình được so sánh bằng cách ghép
các bộ mô hình này, mỗi cấu hình dùng α riêng chọn trên tập kiểm định. Cấu hình bo100_nosar gồm 10 mô hình strace (bỏ
100 lời gọi đầu) và 6 mô hình pcap."

## Bước 10. Kết quả trực tuyến: Bảng 3.4–3.6, số chưa có nguồn (20/12) — ✅ đã duyệt mục 1–3; bỏ "~3 ms"; đợt 07/12 đã đưa vào báo cáo 23/12: dữ liệu `emu/sandbox/experiments/set400_20261207/` (commit 09891ee), Bảng 3.5, 3.6, K.1, mục 3.2.2 (b6894c3)
Script `docs/review/scripts/tamhv14_online_results.py`, đầu ra `docs/review/tamhv14_online_results/` (chạy từ gốc repo,
~1 phút). Nguồn: nhật ký chấm `outputs/results/sandbox/20261103/live/live_20261103_111349.jsonl`, luồng NDJSON gốc
`.../live/*/*.edge.ndjson.gz` (80 lượt), `runs.csv`, `hash_list.csv`, `outputs/results/realtime/sandbox_live_*_runs.csv`.

**Đã tái lập (khớp báo cáo):** chạy thật 03/11: báo nhầm 10/40 (ARM 8/10, x86 2/10, MIPS / MIPSEL 0), Mirai 36/37
(ARM 9/10), ≤ 10 s 25/37, trung vị 4,84 s (p90 35,8 s), lành tính bị báo trung vị 17,74 s; 3/3 mẫu họ khác (DarkNexus);
5 báo động sau 120 s đều là lần chấm lúc kết thúc, đều ARM (Mirai 3, lành tính 2); độ trễ xử lý 1 lần chấm trung vị
1,32 ms, p95 6,09 ms (n = 1.162); bộ mô hình 7.880.275 byte. Phát lại sandbox: 29/10 lành tính 5/40, Mirai 37/37;
02/11 9/40, 281/288; 03/11 10/40, 36/37.

**Đề xuất sửa:**
1. **Bảng 3.4 (A4):** đúng "ba kiểu": (1) phát lại tập kiểm định; (2) phát lại sandbox (gộp các đợt 29/10, 02/11
   [+ 07/12 nếu có nguồn]); (3) chạy thật 03/11. Thêm đợt 29/10 (đã có nguồn, đang được nhắc trong văn bản "ba phiên 5, 9,
   10" nhưng thiếu trong bảng).
2. **Bảng 3.6, độ trễ thu thập (C2):** thay số đo thử 23/10 (3,9 s / 5,5 s, chỉ có trong journal) bằng số đo trên 80
   lượt chạy thật 03/11 (giờ Ubuntu, tính từ lúc gửi lệnh chạy mẫu đến khi sự kiện đầu tiên rời bộ thu thập):
   strace trung vị 1,23 s (p90 2,04 s); pcap 3,48 s (p90 16,3 s); sar 2,70 s (p90 38,3 s). Theo kiến trúc: pcap đầu ARM
   11,9 s so với MIPS 1,5 s, MIPSEL 2,0 s, x86 6,4 s; sar đầu ARM 32,4 s — giải thích ARM phát hiện chậm và sót nhiều
   hơn. Truyền dữ liệu: 80/80 lượt verified, 0 hụt số thứ tự, 0 sự kiện bị bỏ (tính lại từ NDJSON).
3. **Truyền tới máy biên ~3 ms:** chỉ có trong `outputs/results/sandbox/20261103/README.md` (đo sau khi trừ lệch
   đồng hồ ~−1,4 s), chưa có script → giữ kèm trích README và ghi "đo của nhóm", hoặc bỏ.
4. **Đợt 07/12 (C1):** không có thư mục thí nghiệm / tệp kết quả trong repo (chỉ `docs/worklog/quang.md`) → Quang đẩy
   dữ liệu + kết quả lên repo, hoặc bỏ dòng 07/12 khỏi Bảng 3.4, 3.5 và đoạn văn.

## Bước 8. Lựa chọn đặc trưng — giao Thuyên sửa (20/12)
Phần này do Thuyên sửa trong báo cáo; sổ này chỉ ghi lại các điểm đã phát hiện để không sót (chưa đề xuất nội dung):
- Góp ý phản biện (Thuyên): "Lựa chọn đặc trưng: không thấy trong quyển báo cáo? Là kết quả thí nghiệm."; "đề nghị
  cung cấp cấu hình thí nghiệm, kết quả, bổ sung dưới dạng phụ lục".
- A2 (`doi_chieu_so_lieu_2026-12-20.md`): câu "mọi lựa chọn chỉ làm trên tập kiểm định, tập kiểm thử chỉ dùng để báo
  cáo" không đúng hoàn toàn: báo cáo đầy đủ mục 2.5 bước 6 ghi K\* từng được sửa từ 200 xuống 100 sau khi đã xem kết
  quả kiểm thử của lần trước. Cần ghi rõ ngoại lệ này.
- B1, B4: ba con số dễ lẫn: **0,803** (kiểm định, LightGBM nhanh 150 cây, đường K), **0,824** (kiểm thử, LightGBM mặc
  định 300 cây sâu 8, bộ A, `final_features/comparison.csv`, `exp_chooseset.py`), **0,840** (kiểm thử, mô hình gọn
  K\* = 100, 50 cây sâu 4, `select/test.csv`). Slide 29 gán nhầm cấu hình cho 0,824; báo cáo không nêu 0,840.
- Lệch báo cáo ↔ code (mục "Nguyên tắc: code là nguồn sự thật" ở trên): `exp_select.py` có 6 bước (lọc; xếp hạng
  đồng thuận + tỉa Spearman; đường K → K\*; độ ổn định; chi phí thu thập + chọn mô hình gọn trên kiểm định; kiểm thử 1
  lần: gọn 0,8399 so với đầy đủ 0,7951), báo cáo 2.1.7 có 4 bước. 3.1.4 ghi 0,824 thay vì 0,840.
- Đã chốt ở bước 0 (mục 1.7): thêm đoạn độ ổn định Jaccard + Nogueira (`select/stability.csv`), nguồn Nogueira cần kiểm.
- Liên quan bước 7 (đã chốt cách A): mô hình gọn K\* = 100 có 38 đặc trưng sar, trong đó 9 thuộc cột sar theo chỉ số
  lệch thiết bị (`docs/review/tamhv14_crossarch/tamhv14_model_usage.csv`); mục chọn đặc trưng nên nhắc hạn chế này.
**Quyết định 20/12 — đợt 07/12:** chờ Quang đẩy lên repo. Cần đẩy (theo `docs/worklog/quang.md` dòng 2026-12-07):
thư mục thí nghiệm `emu/sandbox/experiments/set400_20261207/` (`pick.py`, `run_round.sh`, danh sách hash 400 mã độc +
40 lành tính), dữ liệu đã chuyển đổi của đợt (như `outputs/results/sandbox/20261102/`: `runs/`, `runs.csv`), và kết quả
chấm (`detail.md`, tệp runs dạng `outputs/results/realtime/sandbox_live_20261207_runs.csv`). Khi có, thêm `20261207` vào
`REPLAY` của `tamhv14_online_results.py` và chạy lại. Đến hạn nộp mà chưa có → bỏ dòng 07/12.
Bước 10 các mục 1–3 vẫn chờ duyệt (mục 3: giữ "~3 ms" kèm trích README hay bỏ).
**Đã chốt bước 10 (20/12):** mục 1 (Bảng 3.4 ba kiểu, thêm đợt 29/10) và mục 2 (độ trễ thu thập đo lại trên 80 lượt
03/11) — duyệt; mục 3 — **bỏ** con số "truyền tới máy biên ~3 ms" khỏi Bảng 3.6 và văn bản (không có script tái lập);
dòng "Truyền dữ liệu tới máy biên" giữ phần kiểm được: 80/80 lượt verified, 0 hụt số thứ tự, 0 sự kiện bị bỏ. Đợt 07/12
chờ Quang.

## Bước 11. Phụ lục (20/12, đề xuất danh mục chờ duyệt)
Mỗi phụ lục: nội dung | mã nguồn | tệp kết quả | lệnh tái lập; đường dẫn ghim theo commit bản nộp.
- **A** Mã nguồn, môi trường, tái lập: `src/run_offline.py`, `src/requirements.txt` (Python 3.13; lightgbm 4.7.0,
  xgboost 3.4.1, scikit-learn 1.9.1, shap 0.54.1, duckdb 1.5.6); bảng ánh xạ bảng / hình → script → tệp.
- **B** Sandbox và pipeline trực tuyến (Quang "mở script pipeline setup"): `emu/sandbox/setup/` (`jammy_qemu.sh`,
  `sandbox_env.sh`, `sandbox.conf.example`, `ram_profile.conf`), `net/sandbox_net.sh`, `lab.sh`, `cli/rt_collect.py`,
  `cli/edge_ndjson.py`, `src/realtime/live.py`; tài liệu `docs/sandbox/02_install.md`, `emu/sandbox/README.md` §10.
- **C** Cấu hình thí nghiệm (Thuyên): `config.py`, `zoo.py`, `exp_select.py` dòng 36–39 — siêu tham số 6 mô hình,
  seed 42, split `12c71c5d`, 64/16/20; chọn đặc trưng K ∈ {5,…,200}, TOL 0,01, MI 4.000, SHAP 1.500, Spearman 5.000 /
  top 600 / |ρ| > 0,95; trực tuyến: lưới mốc, bỏ 119 dòng, τ 1%.
- **D** Kết quả lựa chọn đặc trưng (Thuyên): `outputs/results/offline/select/` (k_curve, stability, selected_features,
  compact, test).
- **E** Xử lý thiếu / vô cực (Thuyên "mã nào bỏ NaN"): data.py:51 `aligned` (loại Hash thiếu nguồn); features.py:96
  (inf/NaN → thiếu, sar/pcap); features.py:208 (strace → 0); exp_select.py:46 `_informative` (bỏ cột toàn NaN / hằng
  không NaN, giữ hằng có NaN); exp_select.py:80, 97 (điền trung vị để tính MI / Spearman); zoo.py:40–47 (SimpleImputer
  median cho logistic / cây / RF; LightGBM / XGBoost giữ NaN).
- **F** Miền giá trị, phân bố (`tamhv14_domain`); **G** chuẩn hóa tên (`tamhv14_rename`); **H** họ hiếm
  (`tamhv14_rare_families`); **I** hợp cột 4 kiến trúc (`tamhv14_crossarch`, `tamhv14_sar_probe`, chờ bước 7);
  **J** trực tuyến mô hình theo mốc, chọn α (`tamhv14_online`); **K** kết quả trực tuyến (`tamhv14_online_results`);
  **L** định dạng NDJSON (`cli/edge_ndjson.py`).
- Đề xuất tệp mục lục tái lập `docs/review/tamhv14_phu_luc.md`.

**Đã chốt bước 11 (20/12):** duyệt danh mục A–L; viết `docs/review/tamhv14_phu_luc.md` (mỗi phụ lục: nội dung, mã
nguồn, tệp kết quả, lệnh tái lập từ gốc repo). Kiểm lại khi viết, khác đề xuất:
- PL B: đường dẫn đúng là `emu/sandbox/lab.sh`, `emu/sandbox/net/`, `emu/sandbox/cli/`; `live.py` không đọc tệp gzip,
  chấm lại luồng đã lưu bằng `zcat … | python src/realtime/live.py --task mirai --model-dir …`.
- PL E: thêm chỗ thứ hai strace → 0 ở bảng tiền tố (`features.py` dòng 304–305, dùng cho phát hiện sớm / trực tuyến).
- PL D: theo bước 8 đã duyệt, thêm `validity3/design_2x2.csv` và `final_features/comparison.csv`; lưới K có thêm
  "toàn bộ đặc trưng".
- PL I: bước 7 đã chốt, bỏ ghi chú "chờ bước 7".
Còn mở: điền commit bản nộp vào đầu tệp; đợt 07/12 (PL K) khi Quang đẩy dữ liệu; số bảng / hình trong bảng ánh xạ PL A
điền sau khi đánh số lại báo cáo.

## Bước 12. Rà văn phong, thuật ngữ, cách viết số (20/12, chờ duyệt) — lượt 1: công cụ + rà bản hiện tại
Góp ý: "dò lại dấu vết AI, cách dùng từ, cần common word và common concept"; "đồng bộ báo cáo và slide".

**1. Công cụ.** `docs/review/scripts/tamhv14_style_audit.py <tệp>` (docx đọc bằng pandoc; .md/.txt cho bản xuất của
slide), đầu ra `docs/review/tamhv14_style/`: `tamhv14_style_findings.csv` (mỗi phát hiện: mục, đoạn, quy tắc, đoạn
trích, đề xuất), `tamhv14_style_summary.csv`, `tamhv14_english_tokens.csv`, `tamhv14_summary.json`. Quy tắc lấy từ bảng
thuật ngữ đã chốt (bước 1, GLOSSARY.md) và quy ước số (1.4): gộp/gom (khi nói về tên, cột), tái phân loại, điểm hiếm /
độ hiếm / π, tập tham chiếu, online/offline, phát hiện sống, train/validation/test, syscall, chip/modality, cảnh báo,
tầm, drift, gateway/TTD, "điểm" cho xác suất; dấu chấm thập phân, 1,000, số lớn thiếu dấu hàng nghìn; đại từ "ta",
sáo ngữ, gạch ngang dài. Bỏ qua mã, đường dẫn, mục lục, danh mục bảng hình và tài liệu tham khảo. Mỗi phát hiện là gợi
ý, cần đọc lại câu. Đã lọc các trường hợp bắt nhầm thấy được (số mục 2.1, "lần lượt", mã Hash, "gom giá trị vào khoảng"
của LightGBM).

**2. Kết quả trên bản đang sửa (`DATN_Squad3_IoT_ban_day_du.docx`, 2,1 MB, chưa đưa nội dung đã chốt vào):** 62 phát
hiện.

| Quy tắc | Số | Ở đâu | Cách sửa |
|---|---|---|---|
| điểm hiếm / π | 30 | 2.2.3 (13), 1.8 (7), 3.2.3 (3), 2.2.2, 2.2.5, danh mục ký hiệu (2 mỗi chỗ), 2.2.6 (1) | tỉ lệ vượt r (đã chốt 1.5); sẽ hết khi đưa Chương 1 bản chốt và bước 9 vào |
| 1,000 | 17 | 3.1.2 (11), 3.1.3 (5), 2.1.5 (1) | ghi 4 chữ số (0,9997 / 1,0000) theo tệp kết quả |
| cảnh báo | 12 | 3.2.2 (4), 1.7 (3), Lý do chọn đề tài, 1.8, 2.2.5, 3.2.3, Kết luận (1 mỗi chỗ) | báo động |
| gộp | 2 | 2.1.3, 2.1.4 | chuẩn hóa tên (bước 5) |
| gateway | 1 | Kết luận | máy biên / thiết bị biên |

Không thấy: đại từ "ta", sáo ngữ trong danh sách, gạch ngang dài, dấu chấm thập phân trong văn bản (lỗi số kiểu "0.8" chỉ
có trong hình, đã ghi ở 1.4: vẽ lại hình). In đậm: 145 cụm, cần giảm theo quy ước văn phong (chỉ tiêu đề đoạn).

**3. Từ tiếng Anh cần rà tay** (`tamhv14_english_tokens.csv`, 132 từ khác nhau ngoài tên riêng, tên công cụ). Nhiều
nhất: family (13, tên bài toán: thống nhất viết "bài toán family" hoặc dùng mã `family`), recall (6), precision (3 + 2),
Random Forest (5/4: "rừng ngẫu nhiên"), logistic (5, giữ trong "hồi quy logistic"), botnet (4, giữ, có định nghĩa ở
1.1), Gradient Boosting (3/2: "cây tăng cường gradient" như báo cáo đầy đủ), seed (3), firmware (3), router, camera
(2). Đề xuất: giữ thuật ngữ tiếng Anh khi đã có định nghĩa ở lần đầu (precision, recall, F1, botnet); dịch những từ có
tên Việt thông dụng (rừng ngẫu nhiên, bộ định tuyến); "firmware" giữ nguyên nếu nhóm thấy phổ biến hơn "phần sụn".

**4. Chưa làm được / thứ tự:**
- Bước 12 đúng nghĩa phải chạy **sau** khi đã sửa docx theo các bước 0–11; lượt này là mốc ban đầu, dùng làm danh sách
  kiểm khi sửa. Sau khi sửa, chạy lại cùng lệnh, kỳ vọng 0 phát hiện ở nhóm thuật ngữ và số.
- **Đồng bộ với slide:** slide ở Canva, phiên này không đọc được. Cần nhóm xuất slide ra văn bản (Canva: tải về PDF hoặc
  sao chép chữ vào .txt) và đưa vào repo; chạy `tamhv14_style_audit.py <slide.txt> --tag slide --out
  docs/review/tamhv14_style_slide` để có cùng bảng, rồi so số liệu slide với báo cáo theo danh sách B1–B9 ở
  `doi_chieu_so_lieu_2026-12-20.md`.
- "Dấu vết AI" không đo được hết bằng mẫu chữ: cần một lượt đọc người (câu dài nhiều mệnh đề, liệt kê ba ý đều nhau,
  câu mở/đóng đoạn kiểu tổng kết). Đề xuất làm lượt đọc này trên bản đã đưa nội dung chốt.

### Bước 12 — lượt 2: slide Canva (20/12, chờ duyệt)
Slide: Canva `DAHeHBblBzg` ("Bản sao của A02 - ĐỒ ÁN TỐT NGHIỆP.pptx"), 36 trang. Chữ từng trang đọc qua Canva API, lưu
ở `docs/review/tamhv14_style_slide/tamhv14_slide_canva_20261220.txt` (mỗi trang mở bằng `# Trang N`, N = thứ tự
trang trong Canva). Chạy cùng công cụ lượt 1:
`python docs/review/scripts/tamhv14_style_audit.py docs/review/tamhv14_style_slide/tamhv14_slide_canva_20261220.txt
--tag slide --out docs/review/tamhv14_style_slide`.

**1. Thuật ngữ và cách viết số: 80 phát hiện** (`tamhv14_style_slide/tamhv14_style_findings.csv`).

| Quy tắc | Số | Trang | Sửa thành |
|---|---|---|---|
| π / điểm hiếm | 36 | 4 (2), 24 (19), 25 (9), 28 (4), 35 (2) | tỉ lệ vượt r |
| 1,000 | 19 | 12, 31 (11), 32 (7) | 4 chữ số theo `benchmark/summary.csv`: LightGBM, RF 0,9997; logistic, cây, XGBoost 1,0000; Benign 1,0000 |
| cảnh báo | 10 | 25 (4), 28, 30 (3), 34, 35 | báo động |
| syscall | 6 | 4 (2), 20, 24 (2), 28 | lời gọi hệ thống / loại lời gọi |
| online / offline | 4 | 4 (2), 15, 19 | trực tuyến / ngoại tuyến (2 chỗ ở 15, 19 là đường dẫn `src/offline/`, giữ) |
| gộp tên lời gọi | 2 | 7, 9 | chuẩn hóa tên cột lời gọi hệ thống |
| gateway | 1 | 36 | thiết bị biên |
| test | 1 | 20 | tên tệp `test.csv`, giữ |
| số thiếu dấu nghìn | 1 | 25 | mã Hash `41899346`, giữ |

Ngoài danh sách tự động: "tập kiểm định" chỗ nói về tập dùng tính r (trang 25, 28) → "tập hiệu chỉnh (Hash lành tính của
tập kiểm định)"; "phát hiện thời gian thực" (trang 2) → "phát hiện trực tuyến"; "điểm" cho đầu ra mô hình (trang 4, 28)
→ "xác suất Mirai p"; "lần chạy" giữ (đúng nghĩa đã chốt: lượt chạy sandbox / lần chạy của một Hash).

**2. Số liệu: đối chiếu với tệp kết quả.**

Khớp (giữ nguyên): 20.274 → 17.023; 2.016 đặc trưng; 181 → 133; 23 cột, `Call_wri` 1/29.993.871 dòng MIPS
(`tamhv14_truncated_23.csv`); mẫu ab6c9f36 có 2.161 / 91 / 51 dòng strace / sar / pcap (đếm lại trên parquet); họ
hiếm 3 / 2 / 1; lối tắt: lời gọi thứ 2 là TLS ở 100% Benign, 0,67% Mirai, sar đoán kiến trúc 100%, độ dài 0,981
(`audit/summary.json`); bảng 6 mô hình và CI (`benchmark/summary.csv`); theo lớp (`benchmark/per_class.csv`); đường
strace 0,47 / 0,69 / 0,77, cả lần chạy 0,763 (`early/summary.json`); top-20 SHAP 11 / 6 / 3 (`explain/global_top.csv`);
2.016 → 1.558, 10.889 mẫu huấn luyện; độ ổn định; mô hình gọn 394 / 2.142 KB, 1,05 / 4,42 ms, 0,840 / 0,795
(`select/test.csv`); bảng giữ lại kiến trúc (`final_features/comparison.csv`, dòng "đầy đủ" từ
`loaosets/loao_sets.csv`); ví dụ α ở trang 25 (`tamhv14_online/tamhv14_val_cells.csv`, `tamhv14_val_runs.csv`); 10/1.491,
1.076/1.179; chạy thật 03/11 10/40, 36/37, 25/37, 4,84 s, 1,32 ms, p95 6,09 ms, 7,9 MB; phát lại 02/11 9/40,
281/288 (`tamhv14_online_results/`); XGBoost có cân bằng lớp (`zoo.py` dòng 76, trọng số mẫu), nên câu "mọi mô hình trừ
Đa số đều cân bằng lớp" (trang 13) đúng.

Lệch / chưa có nguồn:

| # | Trang | Trên slide | Đúng theo code / tệp | Nguồn |
|---|---|---|---|---|
| S1 | 5 | strace "130–135 cột" | **khớp** (sửa nhận định 20/12): là tổng số cột của tệp = 127–132 cột `Call_*` + 3 cột chung (Hash, MalwareFamily, Arch); slide nên ghi "127–132 loại lời gọi" cho rõ | `tamhv14_domain/tamhv14_summary.json` |
| S2 | 5 | sar "394–463 cột" | **khớp** (sửa nhận định 20/12): tổng số cột của tệp = 374–444 cột số + 16–33 cột chuỗi + 3 cột chung; slide nên ghi "374–444 bộ đếm (cột số)" | `tamhv14_domain/tamhv14_summary.json` |
| S3 | 7, 9 | 6 bước: thô → làm sạch → gộp tên → mean/std/max → hợp cột → đầu vào; "giữ mẫu đủ 3 nguồn" là bước làm sạch 1 | khung 6 bước đã chốt ở bước 2 (theo thứ tự code): căn chỉnh 3 nguồn nằm SAU khi tổng hợp và ghép bảng (`data.aligned`) | bước 2, bước 3 |
| S4 | 9 | "2.562 mẫu không có strace" | 2.562 là số Hash chỉ thiếu strace; tổng thiếu strace 2.647 (đều Unknown) và 604 Hash có nhãn chỉ thiếu sar → 3.251 bị loại | `audit/summary.json` (`dropped_by_missing`) |
| S5 | 14 | "Bốn bước, chỉ dùng tập huấn luyện và tập kiểm định"; tiêu đề "Lựa chọn đặc trưng bằng SHAP" | 6 bước, ngoại lệ K\* 200 → 100 sau khi xem kiểm thử; xếp hạng đồng thuận MI + gain + SHAP, không chỉ SHAP | bước 8 |
| S6 | 18 | "0,824 = K = 100, LightGBM nhanh (150 cây, tốc độ học 0,2)" | 0,824 = 100 đặc trưng, LightGBM 300 cây sâu 8; mô hình cuối là gọn 50 cây sâu 4: 0,840; dùng bảng 2 × 2 | `validity3/design_2x2.csv`, bước 8 |
| S7 | 33, 36 | "Bộ K\* = 100 đạt 0,824"; "SHAP giữ 100 đặc trưng, macro-F1 0,824" | mô hình gọn K\* = 100: 0,840 (0,824 là thí nghiệm so bộ); bộ F là thí nghiệm, không phải mô hình cuối | bước 8; quy ước "thử nghiệm ≠ mô hình cuối" |
| S8 | 36 | ô tổng kết "0,827 Macro-F1 phân loại họ" | 0,827 là XGBoost trong so sánh; mô hình dùng tiếp là LightGBM (0,795) và mô hình gọn (0,840) — **chốt 20/12: ghi cả hai** | `benchmark/summary.csv` |
| S9 | 26 | "truyền trung vị ~3 ms" | bỏ (bước 10: không có script tái lập); giữ 80/80 verified, 0 hụt số thứ tự, 0 bỏ | bước 10 |
| S10 | 26, 27 | "độ lệch sar giảm khoảng một nửa trở lên"; "hiệu chỉnh bằng \|Δlogit\|" | chưa có trong các tệp đã đối chiếu; có dấu vết ở `emu/sandbox/experiments/dataset_audit_20261029/` — Quang chỉ đúng tệp và con số | Quang |
| S11 | 28 | "Mỗi lần chấm mất khoảng 1 ms"; "Đổi ra π so với điểm lành tính kiểm định" | trung vị 1,32 ms (p95 6,09 ms, n = 1.162); "tính r so với tập hiệu chỉnh" | `tamhv14_live_summary.json` |
| S12 | 28 | "Dựng cửa sổ strace, bỏ 100 lời gọi đầu" | đúng về ý; ghi kèm "= bỏ 119 dòng cửa sổ đầu (100 + 20 − 1)" | `stream_policy.py` dòng 42 |
| S13 | 30 | "Mọi lựa chọn … làm trên tập kiểm định; tập kiểm thử chỉ dùng để báo cáo" | thêm ngoại lệ K\* | bước 8 |
| S14 | 30, 34 | "sandbox 07/12": 7/40, 370/382 | 23/12: dữ liệu đã lên repo, Word đã thêm; slide trang 34 thêm 29/10 ở dòng nguồn; thiếu đợt 29/10 (5/40, 37/37) đã chốt thêm ở bước 10 | bước 10 |
| S15 | 24 | dòng thời gian "một lần chạy thật" không ghi lượt nào | khớp lượt `mipsel-2-20261103052117-001b26c1` (pcap-2 báo động 4,361 s); ghi rõ lượt và lấy t, r từ `live_20261103_111349.jsonl` | `tamhv14_live_runs.csv` |
| S16 | 3, 6 | "Báo cáo BCDK_A03" | nhóm A02; tên tệp trong repo `reports/BCDK_A02_v2.docx` | repo |
| S17 | 33 | dòng "Đầy đủ" giữ ARM 0,298 | đúng theo `loaosets/loao_sets.csv` (0,2978); báo cáo đầy đủ dùng 0,312 (`crossarch/loao.csv`, cấu hình khác) — chọn một nguồn, ghi nguồn dưới bảng | hai tệp |

**3. Cấu trúc slide.**
- Số trang in ở chân trang không khớp thứ tự: Canva trang 14–21 (phần Thuyên) in 27–34, trang 22–36 in 15–29; số 27,
  28, 29 xuất hiện hai lần. Trang 30 trỏ "Slide 24, 25, 18, 27" theo số in, sẽ sai khi đánh lại. Sửa: đánh số tự động
  của Canva, viết lại các chỗ trỏ trang.
- Sơ đồ 2.1, 2.4–2.7 và Hình 3.1–3.5 phải cùng số với báo cáo sau khi đánh số lại.
- Hình trang 23 "các mốc vẽ cách đều" (đã ghi ở 1.4: vẽ lại theo trục log, dấu phẩy thập phân).

**4. Đề xuất.** Slide làm lại toàn bộ (quyết định trước đó: code là nguồn sự thật). Khi làm lại: áp bảng thuật ngữ bước 1,
sửa S1–S17, rồi chạy lại công cụ trên bản mới — kỳ vọng 0 phát hiện ở nhóm thuật ngữ và số (trừ tên tệp, mã Hash).
Cần nhóm quyết: S10 (Quang), S14 (đợt 07/12).

**Đã chốt S8 (20/12):** ô tổng kết trang 36 ghi cả hai mô hình ngoại tuyến dùng trong kết quả cuối, không dùng 0,827:
"0,795 → 0,840 — macro-F1 phân loại họ (LightGBM 2.016 đặc trưng → mô hình gọn K\* = 100, tập kiểm thử)". Dòng tóm tắt
"XGBoost đạt 0,827, LightGBM đạt 0,795" giữ ở trang so sánh 6 mô hình; dòng "SHAP giữ 100 đặc trưng, macro-F1 0,824" thay
bằng "chọn 100 đặc trưng bằng xếp hạng đồng thuận (MI, gain, SHAP); mô hình gọn 0,840 so với 0,795, khoảng tin cậy 95%
chồng nhau (0,740–0,901 và 0,678–0,870)" (`select/test.csv`). Áp cùng cách ghi cho Kết luận của báo cáo.

### Bước 8 (tiếp, 20/12) — ✅ đã duyệt: đề xuất sửa phần lựa chọn đặc trưng
Làm tiếp theo yêu cầu, có đối chiếu nhánh của Thuyên và báo cáo full.

**1. Nhánh `feature/analysis` (Thuyên, commit cuối `322dc39`, 01/12).** Code và kết quả chọn đặc trưng ở nhánh này đã
có nguyên vẹn trong nhánh rà soát: 28/28 tệp của commit `5f1b311` (code: `exp_select.py`, `exp_chooseset.py`,
`exp_validity*.py`, …) và 186/186 tệp của `3085da2` (kết quả `select/`, `final_features/`, `validity3/`, …) trùng
từng byte. Khác nhau chỉ ở tài liệu (README mục 8 đã được sửa tiếp ở `main`; `reports/BCDK_A02.docx` đã thay bằng
`BCDK_A02_v2.docx`). Không có gì cần lấy thêm từ nhánh này.

**2. Báo cáo full đã viết đúng, báo cáo ngắn cắt mất.** Full mục 2.5 có đủ 6 bước như `exp_select.py` và ghi ngoại lệ
K\*; mục 3.3 có Bảng 3.4 và thiết kế 2 × 2; Phụ lục E.3–E.8. Báo cáo ngắn 2.1.7 chỉ còn 4 bước, 3.1.4 chỉ còn một câu
"0,824 so với 0,795". Đây là lý do của góp ý "lựa chọn đặc trưng không thấy trong quyển báo cáo".

**3. Chỗ lệch cần sửa trong báo cáo ngắn:**

| # | Chỗ | Hiện tại | Đúng theo code / kết quả |
|---|---|---|---|
| 8.1 | 2.1.7 | 4 bước, "chỉ dùng tập huấn luyện và tập kiểm định" | 6 bước (`exp_select.py` docstring); ngoại lệ: K\* từng sửa 200 → 100 sau khi đã xem kiểm thử (full 2.5, 3.12) |
| 8.2 | 2.1.7 | tách "bỏ đặc trưng trùng" thành bước riêng | trong code là phần cuối của bước 2 (xếp hạng đồng thuận rồi tỉa \|ρ\| > 0,95 trên 600 đặc trưng đầu, 5.000 dòng) |
| 8.3 | 2.1.7 | không có bước 4–6 | độ ổn định (Nogueira, Jaccard); chi phí thu thập + chọn cấu hình gọn trên kiểm định; kiểm thử một lần |
| 8.4 | 3.1.4 | "bộ K\* = 100 đạt 0,824, so với 0,795 của bộ đầy đủ" | 0,824 là 100 đặc trưng với LightGBM **300 cây, sâu 8**; mô hình gọn kết quả cuối là 100 đặc trưng, **50 cây, sâu 4**: **0,840** (`select/test.csv`) |
| 8.5 | Hình 3.3 | nhãn `dong_thuan_da_tia` | "đồng thuận (đã tỉa)"; vẽ lại theo quy ước 1.4 |
| 8.6 | full 3.3 | Nogueira đồng thuận 0,66 | `select/stability.csv`: 0,6548 → **0,65** |

**4. Ba con số gỡ bằng một bảng 2 × 2** (`validity3/design_2x2.csv`, tập kiểm thử, bài toán family, macro-F1 [CI 95%]):

| | 50 cây, sâu 4 | 300 cây, sâu 8 |
|---|---|---|
| 100 đặc trưng (K\*) | **0,840** [0,740–0,901], 394 KB, p50 1,4 ms | 0,824 [0,702–0,895], 2.207 KB |
| 1.558 đặc trưng (sau lọc) | 0,822 [0,727–0,888], 446 KB, p50 4,5 ms | 0,795 [0,678–0,870], 2.142 KB, p50 4,6 ms |

Còn 0,803 là macro-F1 **kiểm định** của K = 100 trên đường K (LightGBM nhanh 150 cây, tốc độ học 0,2;
`select/k_curve.csv`). Đọc bảng: kích thước giảm chủ yếu nhờ cấu hình (50 cây, sâu 4), độ trễ giảm chủ yếu nhờ số đặc
trưng; chênh macro-F1 năm lớp giữa các ô nằm trong khoảng tin cậy và chỉ đến từ hai lớp nhỏ (macro-F1 ba lớp lớn
0,970–0,975 ở cả bốn ô). So mô hình gọn với mô hình đầy đủ 300 cây một mình sẽ đánh giá quá cao lợi ích của chọn đặc
trưng (full 3.3 đã ghi).

**5. Đoạn đề xuất cho 2.1.7 (thay phần bốn bước):**

> Lựa chọn đặc trưng gồm sáu bước, thực hiện trên bài toán family (`exp_select.py`):
> 1. *Lọc ban đầu* (tập huấn luyện): bỏ cột toàn giá trị thiếu và cột hằng không có giá trị thiếu; giữ cột hằng có giá
>    trị thiếu vì việc thiếu mang thông tin kiến trúc. Còn 1.558/2.016 đặc trưng.
> 2. *Xếp hạng đồng thuận* (tập huấn luyện, 5-fold): ba tiêu chí (mục 1.7): thông tin tương hỗ (4.000 dòng, điền trung
>    vị học trên phần học), gain của LightGBM, mean|SHAP| cân bằng theo lớp (1.500 dòng của phần để lại). Thứ hạng đồng
>    thuận là trung bình 15 bảng xếp hạng (3 tiêu chí × 5 fold). Sau đó, trong 600 đặc trưng đầu, bỏ đặc trưng có
>    |ρ Spearman| > 0,95 với một đặc trưng đã giữ (ρ tính trên 5.000 dòng).
> 3. *Đường K* (tập kiểm định): K ∈ {5, 10, 20, 30, 50, 100, 200, tất cả}, LightGBM 150 cây, tốc độ học 0,2; K\* là K
>    nhỏ nhất có macro-F1 không thấp hơn giá trị lớn nhất quá 0,01. Kết quả K\* = 100 (0,803).
> 4. *Độ ổn định*: chỉ số Nogueira và Jaccard trung bình giữa tập top-K\* của 5 fold.
> 5. *Chi phí và cấu hình gọn* (tập kiểm định): đếm số lời gọi, bộ đếm sar, trường pcap cần thu; thử 6 cấu hình
>    (50/100/300 cây × sâu 4/8), chọn cấu hình nhỏ nhất trong các cấu hình có macro-F1 không thấp hơn tốt nhất quá 0,01:
>    50 cây, sâu 4.
> 6. *Kiểm thử một lần*: so mô hình gọn với mô hình đầy đủ trên tập kiểm thử.
>
> Ngoại lệ: K\* từng được sửa từ 200 xuống 100 sau khi kết quả kiểm thử của lần chạy trước đã được xem, nên bước chọn
> K\* không hoàn toàn độc lập với tập kiểm thử.

**6. Đoạn đề xuất cho 3.1.4 (thay câu "0,824 so với 0,795"):** đường K (Hình 3.3) cho K\* = 100 (kiểm định 0,803); độ
ổn định top-100 qua 5 fold: Nogueira 0,93 (thông tin tương hỗ), 0,44 (gain), 0,55 (SHAP), 0,65 (đồng thuận)
(`select/stability.csv`); tập K\* gồm 40 đặc trưng strace (29 lời gọi), 38 sar, 22 pcap; Bảng 2 × 2 ở mục 4 ở trên kèm
đoạn đọc bảng. Thêm hai hạn chế: (a) 10/100 đặc trưng tương quan mạnh với độ dài bản ghi (full 3.3, `select/
length_flags.csv`); (b) 38 đặc trưng sar của K\* có 9 thuộc cột sar ghép lệch thiết bị (bước 7) và bộ K\* sụp đổ khi
giữ lại ARM (0,276, Bảng 3.3).

**7. Phụ lục (nối bước 11):** bảng đường K đầy đủ (`select/k_curve.csv`), 6 cấu hình gọn (`select/compact.csv`), độ
ổn định (`select/stability.csv`), danh sách 100 đặc trưng (`select/selected_features.json`), bảng 2 × 2
(`validity3/design_2x2.csv`); lệnh chạy `python src/run_offline.py --steps select`. Phần xử lý NaN mà phản biện của
Thuyên hỏi đã có ở bước 11 (PL E, theo dòng code).

## Sửa báo cáo docx (20/12) — đang làm, theo từng chương
Công cụ: `docs/review/scripts/tamhv14_docx_build.py` (đọc báo cáo gốc, ghi bản mới dạng **đánh dấu sửa đổi**, tác giả
"tamhv14 (rà soát)"; nội dung lấy từ các tệp .md đã chốt; Word tự cập nhật mục lục khi mở tệp). Kiểm bằng
`validate.py` của bộ công cụ docx (đạt) và xuất PDF xem từng trang.

| Đợt | Phần | Nguồn nội dung | Trạng thái |
|---|---|---|---|
| 1 | Chương 1 (1.1–1.10), thay toàn bộ | `chuong1_ban_chot.md` | ✅ duyệt 20/12 |
| 2 | Chương 2 (2.1 ✅, 2.2 ✅ duyệt từng mục), đã đưa vào docx; 5 hình vẽ lại bằng `tamhv14_figures.py` | `chuong2_ban_chot.md` | 🟡 chờ nhóm xem bản docx |
| 3 | Chương 3 (3.1 ✅, 3.2 ✅ duyệt từng mục), đã đưa vào docx; Hình 3.1–3.5 vẽ lại | `chuong3_ban_chot.md` | 🟡 chờ nhóm xem bản docx |
| 4 | Mở đầu, Kết luận (4a), danh mục ký hiệu (4b), phụ lục A–L (4c), tài liệu tham khảo đánh số lại (4d); danh mục bảng / hình và mục lục do Word sinh lại | `mo_dau_ket_luan_ban_chot.md`, `danh_muc_ky_hieu_ban_chot.md`, `phu_luc_ban_chot.md`, `tamhv14_tai_lieu/` | ✅ 4a–4d duyệt 21/12, đã đưa vào docx |
| 5 | Chạy lại `tamhv14_style_audit.py` trên bản đã sửa | bước 12 | ✅ 21/12, xem đoạn "Đợt 5" |

Còn mở trong đợt 1: nguồn mới để dạng [Nx] trong docx tới đợt 4 (đánh số lại). 20/12, sau khi mở mạng: kiểm được N1, N2, N3,
N4, N5, N7, N8, N9 từ trang gốc (bảng nguồn ở cuối `chuong1_ban_chot.md`); N6, N10 chưa kiểm được (Springer chặn truy cập
tự động) — nhóm kiểm trong trình duyệt hoặc bỏ hai câu trích, rồi đánh số lại toàn bộ danh mục theo thứ tự tên tác giả ở đợt 4; số trang
[5, tr. 5, 8, 9] chờ bản PDF của nhóm; vị trí trong [19] cho tính chất P(r ≤ α) ≤ α.

**Đợt 2 (20/12): Chương 2.** Duyệt theo từng mục 2.1, 2.2 (nhóm yêu cầu đi từng mục cấp hai, tham khảo bản full). Từ bản
full lấy thêm: cấu hình sandbox (Ubuntu 24.04, 8 vCPU, 12 GB; QEMU 6.2, tshark 3.6; 120 s suy từ số bản ghi sar), bảng
hiệu chỉnh |Δlogit| theo kiến trúc (thay câu "giảm khoảng một nửa trở lên", vốn sai với MIPSEL, x86, ARM; nguồn
`emu/sandbox/experiments/dns_aaaa_20261029`, `ntp_x86_20261030`, `broadcast_20261029` → S10 đóng), kiểm tra khớp đặc
trưng (`outputs/results/realtime/stream_parity.json`). Hình vẽ lại: Sơ đồ 2.1, 2.4, 2.5, 2.7, Hình 2.3 (`docs/review/
tamhv14_figures/`); Hình 2.3 đếm báo động theo cột `alarm` vì r_min trong CSV đã làm tròn 16 chữ số (so trực tiếp với α
cho 15 thay vì 10). Script build: hình dùng lại được chèn dạng bản sao (đánh dấu chèn), bản gốc đánh dấu xóa; hình vẽ lại
dùng tệp ảnh và mã liên kết riêng.

**Đợt 2, rà câu chữ Chương 2 (20/12, theo góp ý "câu từ chưa được"):** Bảng 2.2 bước 4 đổi thành "Ghép bốn kiến trúc
theo hợp cột" (khớp tiêu đề đoạn 2.1.5 và slide); tiêu đề 2.1.5 đổi thành "Tổng hợp theo mẫu và ghép bốn kiến trúc theo
hợp cột". Sửa theo bảng thuật ngữ: "dòng" chỉ dùng cho dòng tệp thô (bước lựa chọn đặc trưng: 4.000 / 1.500 / 5.000
**Hash**); "cột" (thô) và "đặc trưng" (sau tổng hợp) tách đúng (lọc ban đầu bỏ *đặc trưng*, cả trong Sơ đồ 2.4); "lần
chạy" chỉ cho sandbox (2.2.1 đổi "cả lần chạy" → "toàn bộ dữ liệu của mỗi Hash"); "bản ghi" chỉ giữ trong tên lối tắt
"độ dài bản ghi" (có định nghĩa); "hợp cột (∪) / giao cột (∩)" trong Bảng 2.8; "chấm điểm" → "chấm"; "bắt" → "phát
hiện"; macro-F1 bằng 1 ghi 1,0000; "0,07%" → "0,07 điểm phần trăm". Làm rõ câu tối nghĩa: bước 1–4 không rò rỉ (riêng
hợp tên cột không dùng giá trị); giá trị vô cực / NaN xử lý ở bước tổng hợp (đúng chỗ `_aggs`), không ở bước làm sạch
strace; ví dụ bước 3 ghi theo cột `Call_socket`; "tiêu chí loại không phải là hiếm"; "luật một dòng"; "đồng hồ giả định
của E11" (giả định dòng strace trải đều trên thời lượng sar, pcap cộng dồn Number × IAT); "cột lệch thiết bị" được định
nghĩa một lần; "Thử nghiệm của nhóm" dưới Bảng 2.11 thành dòng "Nguồn:". Chạy lại `tamhv14_style_audit.py` trên
`chuong2_ban_chot.md`: còn 19 phát hiện, đều là bắt nhầm (gạch ô trống trong bảng, tên trang man `syscalls(2)`, đường
dẫn `offline`, mã Hash).

### Slide phần Hồ Văn Tâm đã sửa trên Canva (20/12)
Thiết kế "Bản sao của A02 - ĐỒ ÁN TỐT NGHIỆP.pptx" (DAHeHBblBzg), chỉ 10 trang của Tâm: Canva 7–13, 23–25 (số chân
trang 7–13, 16–18). Quy tắc: chỉ gạch đầu dòng, bảng, ảnh; bảng / hình lấy từ báo cáo; câu chữ nguyên văn
`chuong1_ban_chot.md`, `chuong2_ban_chot.md`; giữ đầu trang, tiêu đề, chân trang của mẫu.

| Trang | Nội dung mới | Nguồn |
|---|---|---|
| 7 | Sáu bước tiền xử lý (đánh số), câu mở 2.1.3, 2.1.5 | Bảng 2.2 (bước 4 đổi tên "Ghép bốn kiến trúc theo hợp cột") |
| 8 | Bước 1 – Đọc dữ liệu thô: Sơ đồ 2.2 + 4 gạch đầu dòng | 2.1.1, 1.3; ảnh `tamhv14_so_do_2_2.png` |
| 9 | Bước 2 – Làm sạch cột strace: Bảng 2.4 rút gọn 3 cột (bảng Canva có sẵn 3 cột) + hợp/giao, 23 cột, hai quy tắc | 2.1.4 |
| 10 | Kiểm tra lối tắt: Bảng 2.12 nguyên văn | 2.1.7 |
| 11 | Chia dữ liệu 64/16/20, lý do không dùng 70/10/20, hai mô hình kết quả cuối | 2.1, 2.1.9 |
| 12 | Bốn bài toán: Bảng 2.13 + 3 gạch đầu dòng | 2.1.8 |
| 13 | Tham số sáu mô hình, trọng số lớp, giá trị thiếu (bảng tham số cũ không có trong báo cáo nên thành gạch đầu dòng) | 2.1.10 |
| 23 | Bốn bài học + cấu hình chốt; giữ biểu đồ Canva của Hình 3.4 | 2.2.1 |
| 24 | Sơ đồ 2.5 (bản vẽ lại, r) + Bảng 2.15 (4 cột; "LightGBM 150 cây, tốc độ học 0,2" đưa xuống dòng nguồn) | 2.2.2 |
| 25 | Hình 2.3 (bản vẽ lại) + tập hiệu chỉnh, r, chọn α, 10/1.491, 1.076/1.179, r ≤ α ⇔ b = 0 | 2.2.3 |

Còn lại: biểu đồ trang 23 là biểu đồ Canva (trục "1000", mốc vẽ cách đều), cần thay bằng Hình 3.4 vẽ lại khi có
(quy ước 1.4); Bảng 2.16, 2.17, 2.18 chưa đưa lên slide vì không có bảng Canva đúng cỡ để điền; số chân trang của cả bộ
slide vẫn lệch thứ tự (không thuộc phần này).

**Đợt 3 (20/12): Chương 3.** Duyệt 3.1, 3.2 theo từng mục, tham khảo bản full (3.3, 3.4, 3.6, 3.9). Số khác bản full đã
theo tệp gốc: dao động 8 seed 0,710–0,828 (0,772 ± 0,044; `select_sens/grouped_seed_variance.csv`, bản full ghi 0,746–
0,827); SHAP 16/20 đặc trưng có > 80% độ quan trọng thuộc một lớp. Bỏ câu "luật ba nguồn báo nhầm 39/40 (07/12)" (không
tìm được nguồn), giữ 38/40 (02/11, README của đợt). Đợt 07/12 chưa có dữ liệu → không đưa vào Bảng 3.5, 3.6. Script build
thêm chế độ `--clean` (bản đã áp mọi thay đổi, dựng trực tiếp; bản chấp nhận bằng LibreOffice để lại khoảng trắng ở đầu
chương) và cho phép "\|" trong chú thích hình.

**Đợt 4 (21/12): Mở đầu, Kết luận, danh mục ký hiệu, phụ lục, tài liệu tham khảo.** 4a–4c duyệt từng phần. 4d (đánh số
lại tài liệu): `docs/review/scripts/tamhv14_tai_lieu.py` đọc nguyên văn [1]–[32] từ báo cáo gốc, thêm N1–N10, sắp lại
theo họ tác giả đầu / tên tổ chức (giữ hai nhóm "Tiếng Anh" và "Website" như danh mục cũ) → 42 mục; bảng đối chiếu số cũ
→ số mới ở `docs/review/tamhv14_tai_lieu/tamhv14_map.json`. Các tệp .md giữ số cũ (và mã N1…N10, Q1); script dựng docx
đổi số khi dựng (bỏ qua `mã` và ngoặc dính sau chữ như `net-dev[1]`; giữ "tr. x"). Mục [27] cũ (QEMU) thay bằng tài liệu
QEMU có mục User space emulator (Q1 trỏ cùng số, nay là [37]); thêm trích dẫn OpenWrt [26] cũ (nay [36]) và QEMU ở
mục 1.4 vì hai mục này trước đó không được trích. Kiểm: cả 42 mục đều được trích trong bài, không còn mã [N…]/[Q…].
Phụ lục thêm thành mục cấp 1 "PHỤ LỤC" sau tài liệu tham khảo; bảng phụ lục (Bảng A.1 …) có trong danh mục bảng tự
sinh. Còn mở: N6 (nay [5]) và N10 (nay [17]) nhóm tự kiểm trong trình duyệt (đã thống nhất "Giữ, nhóm tự kiểm"); số
trang trong trích dẫn bài báo bộ dữ liệu (cũ [5], nay [6], "tr. 5, 8, 9") chờ bản PDF; vị trí trong Vovk (cũ [19], nay
[26]) cho tính chất P(r ≤ α) ≤ α.

**Đợt 5 (21/12): rà văn phong bản cuối.** `tamhv14_style_audit.py` trên bản sạch (dừng ở tài liệu tham khảo) → 55 phát
hiện, kết quả ở `docs/review/tamhv14_style_dot5/`; phần Phụ lục rà riêng trên `phu_luc_ban_chot.md` → 5 phát hiện. Một
lỗi thật đã sửa: mục 1.9 "yêu cầu ít nhất hai cảnh báo" → "hai lần báo động" (thuật ngữ quyết định của hệ thống). Còn lại
đều là bắt nhầm: 26 "offline" trong đường dẫn `outputs/results/offline/`, `src/offline/` hoặc ở lần đầu kèm tiếng Việt
(mục 1.8); 23 "—" là ô trống trong bảng; 4 "số lớn" là mã lần chạy (`mipsel-2-20261103052117-…`) và tiền tố Hash
(`01233770`, `15719089`); 2–3 "syscall" là tên trang man `syscalls(2)`. Kiểm thêm: bản đánh dấu sau khi chấp nhận mọi
thay đổi (accept_changes.py) trùng từng đoạn với bản sạch; cả hai đạt `validate.py`.

**Sau đợt 5 (21/12): vẽ lại 5 hình còn giữ từ bản cũ của Chương 2.** Khi đưa hình lên slide, nhóm yêu cầu dùng đúng hình
của báo cáo và sửa luôn chỗ sai. Năm hình trước đây giữ nguyên (`@@giữ_hình`) còn lệch bảng thuật ngữ nên được vẽ lại
bằng `tamhv14_figures.py`, cùng số liệu, cùng bố cục: Hình 2.1 (tiêu đề "sar_t0", "STRACE", số "9,323" → bỏ tiêu đề
trong hình, "strace", "9.323 Hash"; cùng mã vẽ và dữ liệu của `exp_audit.py`), Hình 2.2 (tiêu đề có "syscall", "gộp",
"mô hình tiền tố", trục "2000" → bỏ tiêu đề, cặp ghi theo thứ tự "execve → lời gọi thứ hai", trục "2.000"; số liệu tính lại
từ tệp strace khớp hình cũ: 9.323/49, 2.470/27, 1.513/5, …; lưu ở `tamhv14_figures/tamhv14_hinh_2_2.csv`), Sơ đồ 2.2, 2.3,
2.6 (mã vẽ gốc `reports/build_A03/figs.py` ở commit faea5f8; sửa "hash" → "Hash", "17.023 dòng = 17.023 hash" → "17.023
Hash", "4 kiến trúc xếp chồng theo dòng" → "bốn kiến trúc ghép theo hợp cột", "sar: khoảng 500" → "500"; giá trị ví dụ
ab6c9f36 đã đối chiếu dữ liệu: socket mean 0,1758 / std 0,4620 / max 2, năm dòng đầu 0, 0, 0, 0, 1). Báo cáo dựng lại, đạt
`validate.py`; bản cuối trong `docs/review/tamhv14_bao_cao_cuoi/` đã thay.

### Slide: đưa bảng / hình lát cắt thí nghiệm vào phần của Tâm (21/12)
Bảng xuất thành ảnh từ đúng bảng của báo cáo (`docs/review/scripts/tamhv14_slide_tables.py` → `docs/review/
tamhv14_slide/`), vì công cụ Canva không tạo được bảng mới trên trang slide. Trang 7: Bảng 2.7; trang 9 tách hai (Bảng 2.3;
Bảng 2.4 + 2.6); thêm trang Hình 2.1, 2.2 sau trang lối tắt; trang 11: Bảng 2.10; trang 19: Bảng 2.14 thay biểu đồ Canva;
thêm trang Bảng 2.16 + 2.17 sau trang 21; trang 8: Sơ đồ 2.2 bản vẽ lại.

Đã làm trên Canva (21/12), bộ slide từ 33 lên 36 trang:

| Trang mới | Nội dung |
|---|---|
| 7 | thêm Bảng 2.7 (3 Hash × 6 đặc trưng, tên đầy đủ ở chú thích) |
| 8 | Sơ đồ 2.2 thay bằng bản vẽ lại ("Hash"), dòng nguồn như báo cáo |
| 9 | Bước 2 (1/2): Bảng 2.3 + ba gạch đầu dòng về 23 cột cắt cụt (câu 2.1.4 của báo cáo) |
| 10 (mới) | Bước 2 (2/2): Bảng 2.4 (bảng Canva, thu hẹp) cạnh Bảng 2.6; thêm câu "Thông tin duy nhất bị mất…" của báo cáo |
| 11 | Bảng 2.12: ba ô cập nhật theo báo cáo ("một luật đơn … phát hiện 99,3%", "1,0000", "Độ dài bản ghi (số dòng mỗi nguồn của Hash)") |
| 12 (mới) | Hình 2.1, Hình 2.2 (bản vẽ lại) + chú thích, nguồn |
| 13 | thêm Bảng 2.10; "0,07%" → "0,07 điểm phần trăm" như báo cáo |
| 21 | biểu đồ Canva của Hình 3.4 thay bằng Bảng 2.14 + câu "Bỏ cả hai lối tắt…" |
| 24 (mới) | Bảng 2.16 + Bảng 2.17 + ba câu của mục 2.2.3 |

Số chân trang 10–36 và các ô "Slide N" ở trang Bộ chỉ số (nay 30), trang Demo (nay 35) đã đánh số lại. Ảnh bảng /
hình đưa vào Canva bằng đường dẫn GitHub (raw) ở commit ec5ed07 / e9ce49f vì Canva không nằm trong danh sách mạng
của phiên. Chưa sửa (không thuộc phần Tâm): trang 26 vẽ Sơ đồ 2.6 bằng khối Canva ("hash CIC"); trang 27, 30 còn dùng
"cảnh báo".


### Thử bo100_nosar trên các Hash bị loại ở bước căn chỉnh (21/12)
`docs/review/scripts/tamhv14_excluded_online.py` → `docs/review/tamhv14_excluded_online/`. 604 Hash có nhãn bị loại chỉ vì
thiếu sar (đủ strace, pcap); bo100_nosar không dùng sar nên chấm được, đúng mã máy biên, α của bundle, không bỏ-chính-nó
(các Hash này ngoài tập hiệu chỉnh). 2.647 Hash Unknown không có strace, không dùng.
- 10 Hash mẫu (5 Benign, 5 Mirai, seed 42): Benign 0/5 báo động; Mirai 3/5 (2 Hash sót đều ARM, chỉ 20 và 4 dòng strace,
  nên không có lần chấm strace; pcap cho r_min 0,012 và 0,021 > α).
- Cả 604 Hash: Benign 1/355 báo động (0,28%, Hash 2ddb5d3a ARM, mô hình pcap-10, p = 0,9995); Mirai 213/234 (91,0%);
  DarkNexus 5/6; Gafgyt 9/9. 21 Mirai bị sót đều là ARM có ≤ 119 dòng strace (không có lần chấm strace) — cùng nguyên
  nhân với các Mirai bị sót ở mục 3.2. So với tập kiểm định (báo nhầm 0,67%, phát hiện 91,3%): tương đương.
- Ba họ dưới 10 mẫu (6 Hash trong bảng đã căn chỉnh; không thuộc bài toán mirai nên không dùng để huấn luyện hay hiệu
  chỉnh bo100_nosar): báo động 5/6, đều từ mô hình pcap (pcap-1 ở 4 Hash, pcap-2 ở Tsunami b04de82e), r_min = 1/1.492;
  sót Agent 2e3a8f45 (ARM, 20 dòng strace nên không có lần chấm strace; pcap r_min 0,012). Khớp đúng Bảng 2.11 (tính
  độc lập bằng `tamhv14_rare_families.py`). Đầu ra `tamhv14_rare6_runs.csv`.
Chưa đưa vào báo cáo / slide (chờ nhóm quyết).