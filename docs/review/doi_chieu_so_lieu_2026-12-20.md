# Đối chiếu và kiểm tra số liệu (20/12/2026)

Đối chiếu ba nguồn: **báo cáo ngắn** (`DATN_Squad3_IoT_ban_day_du.docx`), **slide** (Canva "A02 - ĐỒ ÁN TỐT NGHIỆP",
56 trang) và **báo cáo đầy đủ** (`full.docx`), với **mã nguồn và tệp kết quả trong repo** (nhánh hiện tại). Mỗi con số
được kiểm bằng cách đọc lại tệp kết quả hoặc tính lại trực tiếp trên `dataset/*.parquet`.

Ký hiệu mức độ: **[SAI]** số hoặc phát biểu không khớp mã/kết quả, phải sửa; **[LỆCH]** báo cáo và slide nói khác nhau;
**[THIẾU NGUỒN]** con số không có tệp kết quả trong repo; **[MƠ HỒ]** đúng nhưng dễ hiểu sai, cần viết lại.

---

## 1. Tóm tắt

- Phần lớn số liệu của báo cáo ngắn **khớp** với kết quả trong repo (mục 5).
- **3 chỗ sai cần sửa trước khi nộp lại:** ngưỡng α (A1), câu "mọi lựa chọn làm trên tập kiểm định" (A2), nhãn cấu
  hình của giá trị 0,824 trên slide (B1).
- **2 con số không có nguồn trong repo:** đợt phát lại sandbox 07/12 và độ trễ thu thập 3,9 s / 5,5 s (mục 4).
- **Báo cáo không có 6 bước tiền xử lý** như slide (B2) — đúng ý phản biện "trong báo cáo không ghi rõ bước".
- Kiểm tra mới trên dữ liệu gốc cho câu hỏi về **23 cột bị bỏ**: cả 23 cột chỉ khác 0 ở **đúng một dòng của mỗi mẫu bị
  ảnh hưởng, và luôn là dòng cuối cùng** của mẫu đó (mục 6.1).

---

## 2. Sai hoặc mơ hồ trong báo cáo ngắn

| # | Mức | Vị trí | Báo cáo ghi | Thực tế (nguồn) | Đề xuất |
|---|---|---|---|---|---|
| A1 | **SAI** | 2.2.3, Bảng 2.9, Bảng 3.5 | "α = 2/1.492 ≈ 0,00134", báo động khi π ≤ α | Mã chọn α = **số thực liền dưới** 2/1.492 (`np.nextafter(m[k], -inf)`, `stream_policy.alpha_for_rate`); bundle lưu `0.0013404825737265414` < 2/1.492 = `0.0013404825737265416`. Hệ quả: π ≤ α **chỉ xảy ra khi b = 0**, tức điểm p của lần chấm **cao hơn mọi** điểm lành tính hiệu chỉnh của cùng mô hình (π = 1/1.492 với pcap, 1/1.168 với strace). Slide 37 ghi đúng ("ngay dưới 2/1.492"). | Viết: k = ⌊0,01 × 1.491⌋ = 14; sắp π nhỏ nhất của 1.491 lần chạy lành tính tăng dần, giá trị thứ 15 là 2/1.492; α lấy ngay dưới giá trị này. Nêu hệ quả "b = 0". |
| A2 | **SAI** | 1.7 (iii), Mở đầu 4, 2.1.7 | "mọi lựa chọn … chỉ được làm trên tập kiểm định; tập kiểm thử chỉ dùng để báo cáo" | Báo cáo đầy đủ mục 2.5 bước 6 tự ghi: *K\* từng được sửa từ 200 xuống 100 sau khi kết quả kiểm thử của lần trước được xem*. | Thêm một câu thừa nhận ngoại lệ này ở 2.1.7 và 3.2.4 Hạn chế. |
| A3 | MƠ HỒ | 2.2.1, Bảng 2.8 | "bỏ 100 lời gọi đầu tiên" | Mã bỏ **119 dòng** (`SKIP_ROWS = 100 + 20 − 1`): dòng đầu tiên được dùng là cửa sổ chứa lời gọi #101–#120, không còn lời gọi nào trong 100 lời gọi đầu. Slide 35 ghi "120 → …" (khớp). | Ghi rõ 119 dòng / lời gọi #101–#120. |
| A4 | SAI nhỏ | 3.2.1, Bảng 3.4 | "ba kiểu thực nghiệm" | Bảng có 4 dòng (thêm phát lại sandbox 07/12). | Sửa thành 4, hoặc gộp 2 đợt phát lại sandbox thành 1 kiểu. |
| A5 | MƠ HỒ | Bảng 3.1, 2.1.5, 3.1.2, slide 19, 45 | "1,000" cho mirai, binary | Giá trị thật: LogReg / Cây / XGBoost 1,0000; RF và LightGBM **0,9997** (`benchmark/summary.csv`). "1,000" dễ bị đọc là một nghìn (đúng ý phản biện "chú ý giá trị 1,000"). | Ghi 4 chữ số (0,9997 / 1,0000) và thêm quy ước "dấu phẩy là dấu thập phân" ở Danh mục ký hiệu. |
| A6 | MƠ HỒ | 2.1.3 gạch 1 | "20.274 → 17.023; phần lớn bị loại do thiếu strace (2.562)" | 3.251 Hash bị loại = **2.647 nhãn Unknown** (tất cả đều không có strace: 2.562 chỉ thiếu strace, 84 thiếu sar + strace, 1 thiếu pcap + strace) + **604 Hash có nhãn nhưng thiếu sar** (Benign 355, Mirai 234, Gafgyt 9, DarkNexus 6). Không Hash có nhãn nào thiếu strace. (`audit/1_dropped_by_missing.csv`, `1_unknown_vs_strace.csv`) | Thay bằng bảng phân rã này. |
| A7 | MƠ HỒ | 2.1.3 | Thứ tự: gộp tên → bỏ 23 cột | Mã bỏ 23 cột **trước** rồi mới gộp (`_sem_groups` bỏ qua cột bị cắt). Slide 12 đúng thứ tự. | Đổi thứ tự cho khớp mã và slide. |
| A8 | THIẾU | 2.1.4 | Không nói cách gộp hai cột thành một tên | Hai cột cùng tên sau chuẩn hóa được **cộng theo từng dòng** (`coalesce(c,0) + …`) rồi mới tính mean/std/max. Slide 13 có. | Thêm một câu. |
| A9 | THIẾU | 2.1.4 | Không nói cột sar kiểu chuỗi | Chỉ cột **kiểu số** được tổng hợp. Mỗi tệp sar có 15–32 cột kiểu chuỗi (tên card mạng, số hiệu ngắt `interrupts[k].intr`, tên thiết bị đĩa…; ARM 15, MIPS 16, MIPSEL 16, x86 32) cùng `timestamp`, `interval` không được dùng. Ví dụ ARM: 463 cột = 443 số + `interval` + 15 chuỗi + `timestamp` + 3 cột định danh. | Thêm vào bước làm sạch, kèm lý do (là nhãn định danh, không phải số đo). |
| A10 | LỆCH | 2.1.4 | sar "500 cột (hợp của bốn kiến trúc)" | Theo tên gốc: hợp **500**, giao **313** (slide 16 đúng). Báo cáo đầy đủ ghi 499 / 312 vì đếm sau khi làm sạch tên, khi `filesystems[0].Iused` và `filesystems[0].%Iused` trùng thành `filesystems_0_Iused` (bảng đặc trưng giữ cả hai, cột thứ hai có hậu tố `_1`). | Thống nhất 500 / 313 và ghi chú vụ trùng tên. |
| A11 | MƠ HỒ | 2.1.1 | "dòng 22.095.819 đến 22.097.979" | Đúng nếu đếm từ 1 (DuckDB `file_row_number` đếm từ 0: 22.095.818–22.097.978). | Thêm "(đếm từ 1)". |
| A12 | MƠ HỒ | Bảng 2.9 | π của các mốc sau ghi "–" | Nhật ký có π: strace 50–1.000 = 0,00086; pcap 5–50 = 0,00067. | Điền số. |
| A13 | MƠ HỒ | 1.8, 2.2.3 | p và π | p là xác suất lớp Mirai của LightGBM; π là giá trị p thực nghiệm (conformal), **không** phải xác suất là mã độc (slide 36 có câu này, báo cáo không). Người phản biện đã hỏi "p và π". | Thêm câu phân biệt và bảng ký hiệu p, π, α, b, n. |

## 3. Lệch giữa báo cáo ngắn và slide

| # | Slide | Báo cáo / thực tế | Đề xuất |
|---|---|---|---|
| B1 | **SAI:** Slide 29: "0,824 = K = 100, LightGBM nhanh (150 cây, tốc độ học 0,2)" | 0,824 (`final_features/comparison.csv`, bộ A, split chính) được tính bằng `zoo.build("lgbm")` mặc định: **300 cây, sâu 8, tốc độ học 0,1** (`exp_chooseset.py:90`). Có ba con số dễ lẫn: **0,803** (kiểm định, LightGBM nhanh, đường K), **0,824** (kiểm thử, 300 cây), **0,840** (kiểm thử, mô hình gọn 50 cây sâu 4, `select/test.csv`). | Sửa slide 29; báo cáo ghi rõ cấu hình cạnh mỗi số. |
| B2 | Tiền xử lý gồm **6 bước** (slide 10–17: dữ liệu thô → làm sạch → gộp tên → mean/std/max → hợp cột → đầu vào) | Báo cáo không đánh số bước; 4 gạch đầu dòng ở 2.1.3 và các mục 2.1.4 rời rạc. | Viết lại 2.1.3–2.1.4 theo đúng 6 bước của slide. |
| B3 | Slide 37: α "ngay dưới 2/1.492" | Báo cáo: α = 2/1.492 | Theo slide (xem A1). |
| B4 | Slide 31 và 50 dùng 0,840 | Báo cáo không nêu 0,840 | Thêm vào 3.1.4 hoặc bỏ khỏi slide. |
| B5 | Slide 21: N = 10.889 | Bảng 2.7: 10.894 | Không sai: 10.894 gồm 5 mẫu họ hiếm (Agent 2, Tsunami 2, Rudedevil 1), bài toán family dùng 10.889. Ghi chú một dòng. |
| B6 | Nguồn ghi "báo cáo BCDK_A03" (slide 9, 17, 23) | Nhóm A02, tệp `reports/BCDK_A02_v2.docx` | Sửa thành A02. |
| B7 | Slide 6: "2.2 Mô hình online"; các slide khác "trực tuyến" | Báo cáo chỉ dùng "ngoại tuyến / trực tuyến", không ghi tiếng Anh | Thống nhất "ngoại tuyến (offline)", "trực tuyến (online)" ở lần xuất hiện đầu, rồi dùng một từ. |
| B8 | Slide 16: "48 cột strace nhận 0, 381 cột sar để trống" | Đây là số **đặc trưng** (16 tên × 3, 127 bộ đếm × 3) | Đổi "cột" thành "đặc trưng". |
| B9 | Slide 2: "Slide 51, phụ lục 52–57" | Bộ slide có 56 trang, trang kết luận đánh số 50 | Sửa mục lục slide. |

## 4. Con số không có nguồn trong repo

| # | Con số | Nơi dùng | Tình trạng | Đề xuất |
|---|---|---|---|---|
| C1 | Phát lại sandbox 07/12: báo nhầm 7/40, phát hiện 370/382; luật ba nguồn 39/40 | Bảng 3.4, 3.5, mục 3.2.2; slide 48 | Chỉ có trong `docs/worklog/quang.md` (dòng 2026-12-07). Thư mục `emu/sandbox/experiments/set400_20261207/` và tệp kết quả **chưa có trong repo**. | Quang đẩy thư mục thí nghiệm + `detail.md` lên repo, hoặc bỏ dòng này khỏi báo cáo/slide. 23/12: đã đưa vào báo cáo 23/12: dữ liệu `emu/sandbox/experiments/set400_20261207/` (commit 09891ee), Bảng 3.5, 3.6, K.1, mục 3.2.2 (b6894c3). |
| C2 | Độ trễ thu thập: dòng strace đầu 3,9 s, sar 5,5 s (3 máy x86) | Bảng 3.6 | Chỉ có trong `docs/journal/quang.md` và `DECISIONS.md` D13 (đo thử 23/10, giai đoạn phát triển), không có tệp đo. Lần chạy thật 03/11 có số khác: dòng strace đầu tới máy biên sau **trung vị 1,2 s** (`docs/sandbox/06_handoff_thuyen.md`). | Dùng số của 03/11 (có nhật ký) hoặc ghi rõ là số đo thử. |
| C3 | Ví dụ xuyên suốt tính π (Mirai `0a12a110`, p = 0,8057) | Slide 36–37 | Đã tính lại từ bundle: b = 11, π = 12/1.492 = 0,0080 — **khớp**. Nhưng chưa có script trong repo in ra ví dụ này. | Đưa vào script phụ lục. |

## 5. Đã khớp

| Nội dung | Giá trị | Nguồn kiểm |
|---|---|---|
| Số cột / số dòng 12 tệp (Bảng 2.1) | strace 130–135 cột, 21,99–29,99 triệu dòng; sar 394–463; pcap 42 | schema parquet |
| Tên lời gọi: hợp 181 → bỏ 23 cột cắt cụt → 158 → chuẩn hóa → **133**, giao 4 kiến trúc **92** | ARM 131→119→109; MIPS 127→124→117; MIPSEL 129→129→121; x86 132→123→115 | tính lại từ schema + `features.semantic_name` |
| Số cột cắt cụt theo kiến trúc | ARM 12, MIPS 3, MIPSEL 0, x86 9 (`Call_g` có ở ARM và x86 → 23 tên) | `description.xlsx` + schema |
| Bảng 2.3 phân bố nhãn | 9.323 / 7.368 / 219 / 60 / 47 / 6 | `audit/1_counts_aligned.csv` |
| Lối tắt thời gian thu thập | không giao nhau, luật "≥ 01/2026 → Benign" đúng 100% ở cả 4 kiến trúc | `audit/2_date_overlap.csv` |
| Dấu vân tay khởi động | lời gọi thứ 2 là TLS ở 100% Benign, 49/7.368 = 0,67% Mirai; luật một dòng TPR 0,9932, FPR 0 (tập kiểm thử) | `audit/10_startup_tls.csv`, `early/horizon_mirai.csv` |
| sar đoán kiến trúc | macro-F1 1,000 | `audit/7_arch_probe.csv` |
| Chỉ ba số độ dài | mirai LightGBM 0,9806 (≈ 0,981) | `audit/5_length_baseline.csv` |
| Mẫu ab6c9f36 (MIPS) | 2.161 dòng strace, 91 sar, 51 pcap; socket: 0×1.855, 1×232, 2×74 → mean 0,1758, std 0,4620, max 2 | parquet gốc |
| 2.016 đặc trưng | 399 strace + 1.500 sar + 117 pcap | bảng đặc trưng dựng lại |
| Bảng 2.5 (3 mẫu × 6 cột) | khớp tới 2 chữ số | bảng đặc trưng dựng lại |
| Bảng 2.7 chia dữ liệu | 10.894 / 2.724 / 3.405; "Khác" 5 / 1 / 0 | `split_offline.json` + nhãn |
| Bước 1 lọc cột | sar 1.500 − 440 = 1.060; strace 399 − 9 = 390; pcap 117 − 9 = 108; tổng 1.558; 477 cột sar hằng có NaN được giữ | tính lại trên tập huấn luyện family (10.889) |
| Chỉ báo thiếu đoán họ | 561 cột, macro-F1 0,004 | `validity/summary.json` |
| Đường K, K\* = 100 | đồng thuận 0,8033 ở K = 100; toàn bộ 1.558 cột 0,7658 | `select/k_curve.csv` |
| Độ ổn định top-100 | Nogueira/Jaccard: MI 0,93/0,87; gain 0,44/0,31; SHAP 0,55/0,41; đồng thuận 0,65/0,51 | `select/stability.csv` |
| Bảng 3.1 (family, malfam) và CI | XGBoost 0,8274 [0,7352–0,8963]; LightGBM 0,7951 [0,6844–0,8699]; thời gian 87,7 s và 34,6 s | `benchmark/summary.csv` |
| Bảng 3.2, Hình 3.1 | Gafgyt 6/12 và Generic 7/10 bị đoán thành Mirai | `benchmark/per_class.csv`, `confusion_lgbm_family.csv` |
| Bảng 3.3 | mọi ô khớp (A, C, F, đầy đủ) | `loaosets/loao_sets.csv`, `final_features/comparison.csv` |
| Hình 3.4 | 0,0014 / 0,4689 / 0,6891 / 0,7681; cả lần chạy 0,7630 | `early/horizon_family.csv` |
| Mô hình cả lần chạy áp lên 10 lời gọi đầu | FPR 1,0 | `early/summary.json` |
| n và π nhỏ nhất | pcap n = 1.491, strace n = 1.167; 1/1.492, 1/1.168 | bundle `bo100_nosar` |
| Kiểm định bo100_nosar | báo nhầm 10/1.491, phát hiện 0,9126 = 1.076/1.179 | `shortcut/alarm_val.csv` |
| Phát lại sandbox 02/11 | 9/40; 281/288 (ARM 4/10); luật ba nguồn 38/40 | `realtime/sandbox_live_20261102*.{json,csv}`, `set300_d18_20261102/README.md` |
| Ba phiên cùng 40 chương trình | 5 (29/10), 9 (02/11), 10 (03/11) | `sandbox_live_*.json` |
| Chạy thật 03/11 | báo nhầm 10/40 (ARM 8); Mirai 36/37; ≤ 10 s 25/37; trung vị 4,8 s; lành tính trung vị 17,7 s; 5 cảnh báo sau 120 s (đều là lần chấm khi kết thúc, ARM) | `live_20261103_111349.jsonl`, `live_nosar_20261103/live_summary.md` |
| Bảng 2.9 | t và π của mọi mốc khớp | nhật ký sống, lượt `mipsel-2-20261103052117-001b26c1` |
| Độ trễ xử lý | 1.162 lần chấm, trung vị 1,32 ms, p95 6,09 ms | nhật ký sống |
| Kích thước bộ mô hình | 7.880.275 byte ≈ 7,9 MB | `outputs/models/shortcut/bo100_nosar/bundle_mirai.pkl` |
| Phát lại khớp chạy sống | 80/80 | `outputs/results/sandbox/20261103/README.md` |
| Trọng số lớp (slide 21) | 0,365 / 0,462 / 15,56 / 57,31 / 75,10 | tính lại |

## 6. Kết quả kiểm tra mới phục vụ trả lời phản biện

### 6.1 23 cột bị bỏ (câu hỏi của thầy về "23 cột", "Incomplete output", "xác nhận dòng đã bỏ")

Tính trực tiếp trên `dataset/*/strace.parquet` (77,8 triệu dòng của ARM, MIPS, x86; MIPSEL không có cột nào):

- **Miền giá trị** của cả 23 cột là {0, 1}; không có giá trị thiếu.
- **Mỗi cột chỉ khác 0 ở 1–2 dòng trong toàn tệp**; tổng cộng **28 dòng thuộc 28 mẫu** (24 Mirai, 2 DarkNexus, 2 Benign).
- Ở **cả 28 mẫu**, dòng khác 0 là **dòng cuối cùng** của mẫu đó. Lời gọi bị cắt tên là lời gọi cuối cùng mà strace ghi
  được trước khi chương trình bị dừng, khớp với mô tả "Incomplete output due to program termination" của
  `description.xlsx`.
- Sau khi tổng hợp, một giá trị 1 trên n dòng làm mean của cột đó bằng 1/n; mẫu ngắn nhất trong 28 mẫu có 157 dòng nên
  mean lớn nhất chỉ 1/157 ≈ 0,0064, các mẫu còn lại nhỏ hơn nhiều. Gần như không mang thông tin.
- **Chỉ bỏ cột, không bỏ dòng hay mẫu nào.** 28 dòng trên vẫn được dùng với các cột còn lại. Vì vậy câu "xác nhận những
  dòng đã bỏ là benign" không áp dụng; điều xác nhận được là: giá trị bị bỏ chỉ là một lần đếm ở cửa sổ cuối, thuộc
  phần lớn mẫu Mirai, không đủ để mô hình học được gì.
- Lưu ý: `audit/9_truncated_summary.csv` ghi `Call_readlin` có 0 Hash vì bảng đó chỉ tính 17.023 Hash đã căn chỉnh;
  mẫu Mirai duy nhất có `Call_readlin` khác 0 nằm ngoài tập căn chỉnh.
- Tham khảo: bộ đặc trưng "repo" (tên gốc, **không** chuẩn hóa và **giữ** 23 cột) cho macro-F1 family 0,7535 so với
  0,7951 của bộ đang dùng (`benchmark/summary.csv`). Đây là tác động gộp của cả hai bước, chưa tách riêng.

### 6.2 Họ dưới 10 mẫu

- 6 mẫu: Tsunami 3, Agent 2, Rudedevil 1; nằm ở tập huấn luyện 5 (Agent 2, Tsunami 2, Rudedevil 1), kiểm định 1
  (Tsunami), kiểm thử 0.
- Không bị xóa khỏi dữ liệu: vẫn nằm trong bài toán binary (lớp mã độc). Chỉ không làm lớp riêng trong family/malfam vì
  không chia phân tầng 64/16/20 được (họ 1 mẫu không thể có mặt ở cả ba phần).
- **Chưa kiểm:** mô hình family dự đoán 6 mẫu này thành lớp nào (để trả lời "nếu họ hiếm nguy hiểm thì sao"). Đề xuất
  thêm vào script phụ lục.

### 6.3 Căn cứ dùng chung tên cột cho 4 kiến trúc

- Tên cột do **công cụ** sinh ra, không do kiến trúc: strace ghi tên lời gọi; sar xuất bằng `sadf` của sysstat với tên
  trường cố định; pcap qua cùng mã pcap2csv. `description.xlsx` mô tả mỗi cột **một lần** kèm danh sách kiến trúc có cột đó.
- strace: mỗi ô là số lần một loại lời gọi trong cửa sổ 20 lời gọi, nên miền giá trị chung là số nguyên 0–20 ở mọi
  kiến trúc; tham số của lời gọi không được dùng, nên gộp `mmap2`/`mmap` chỉ cần cùng chức năng, không cần cùng đối số.
- pcap: 39 cột giống hệt ở cả 4 kiến trúc (hợp = giao = 39).
- sar: hợp 500, giao 313 bộ đếm; 187 bộ đếm chỉ có ở một số kiến trúc (ví dụ ngắt riêng của ARM) được để NaN, không
  điền 0.
- **Chưa kiểm:** miền giá trị của từng cột chung giữa 4 kiến trúc (min/max theo kiến trúc). Đề xuất thêm vào script
  phụ lục.

### 6.4 Các phép gộp tên đáng xem lại (đã có trong báo cáo đầy đủ, chưa có trong báo cáo ngắn)

- `fstatat → fstat`: về nghĩa, fstatat gần stat hơn.
- `syscall_0x193` (ARM, số 403, nhiều khả năng clock_gettime64) chưa được gộp.
- `time` / `gettimeofday` / `clock_gettime`, `tkill` / `tgkill` cố ý **không** gộp (là lời gọi khác nhau).

## 7. Việc tiếp theo (chờ duyệt)

1. Sửa báo cáo ngắn theo A1–A13, B2–B5, B7 và viết lại 2.1.3–2.1.4 theo 6 bước của slide.
2. Sửa slide theo B1, B6, B8, B9 và A5 (danh sách để nhóm tự sửa trên Canva).
3. Quang bổ sung kết quả 07/12 vào repo (C1); chọn số độ trễ thu thập (C2).
4. Viết thư mục script phụ lục tái lập các bảng ở mục 5–6 (kể cả 6.2 và 6.3 chưa kiểm).
