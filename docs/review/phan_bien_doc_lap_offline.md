# Phản biện độc lập pipeline offline (8 thí nghiệm)

> Người phản biện: Claude (không viết thí nghiệm nào trong 8 thí nghiệm), theo yêu cầu của Tâm, ngày 2026-10-21.
> Phạm vi: 6 thí nghiệm trên `dev` (`exp_audit`, `exp_benchmark`, `exp_modality`, `exp_crossarch`, `exp_early`, `exp_select`)
> và 2 thí nghiệm của PR #1 (`exp_explain`, `exp_response`), đối chiếu với `docs/offline_pipeline_specs.md`.
> Phiên bản: `dev` @ `f298fb2`, PR #1 @ `c417994`, split chính `12c71c5d`.
> Bản đầu không sửa code thí nghiệm. Sau đó Tâm đồng ý làm hết ("try everything"): mọi đề xuất ở mục 6 và các cách xử lý mất cân bằng lớp đã được làm và chạy lại, kết quả ở **mục 6b**.

## 1. Tóm tắt (đọc mục này là đủ)

| # | Mức | Phát hiện | Ảnh hưởng tới |
|---|-----|-----------|---------------|
| G1 | Nghiêm trọng | Bài toán `mirai` / `binary` tách được gần như hoàn hảo ở **bất kỳ đoạn nào** của bản ghi STRACE, kể cả khi bỏ hẳn 100 syscall đầu. Điểm ~1,0 ở hai bài toán này không đo được khả năng phát hiện hành vi, và cũng **không đo được phát hiện sớm**. | E1, E5, mọi con số mirai/binary |
| G2 | Nghiêm trọng | Kiểm chứng riêng: 100% lành tính (9.678 Hash có STRACE) có syscall thứ 2 là `set_thread_area`/`set_tls`; chỉ 0,7% Mirai và 0% họ khác như vậy. "Chặn ở N=2 syscall" của E5 và "TTD trung vị 2 syscall" của E1 là dấu vân tay khởi động. **Xác nhận** cảnh báo của tác giả PR #1, và mở rộng: bỏ dấu vân tay đi thì vẫn tách được (G1). | E1, E5 |
| G3 | Quan trọng | macro-F1 của `family` / `malfam` bị chi phối bởi 2 lớp rất nhỏ (Gafgyt 12, Generic 10 Hash trong test; 10 và 8 trong val). Chỉ cần chia lại train/test là macro-F1 lgbm dao động từ 0,746 đến 0,827 (độ lệch chuẩn 0,026). Nhiều kết luận "A tốt hơn B" (xgb vs lgbm, K* vs đầy đủ, chọn K) nằm trong mức nhiễu này. | T3/T6, T2/E2, E3, T4/T5 |
| G4 | Quan trọng | Ngưỡng `threshold_at_fpr` luôn **dùng hết** ngân sách 1% FPR trên val, kể cả khi mô hình đã tách hoàn hảo. Vì vậy FPR / "chặn nhầm" báo cáo bị đẩy lên do cách chọn ngưỡng, không phải do mô hình. E5 chính sách 1/1: chặn nhầm 51/1.865 lành tính (2,73%); nếu chọn ngưỡng = điểm lành tính cao nhất trên val thì chỉ còn 3/1.865 (0,16%) mà vẫn chặn 100% Mirai. | E1, E3, E4, E5 |
| G5 | Quan trọng | SAR đoán đúng kiến trúc 100% (kể cả `sar:common`) và đoán được tháng thu thập. Đặc trưng SAR có SHAP cao (VD `sar_network_*`) có thể là dấu vết máy ảo / đợt chạy chứ không phải hành vi. | E3, E4, T4/T5 |
| G6 | Nhỏ | Tập test được xem lại qua 8 thí nghiệm và hàng chục cấu hình. Từng thí nghiệm không chọn gì trên test (đúng quy tắc), nhưng ở cấp dự án test đã thành một "tập phát triển". Con số cuối cùng cho báo cáo nên có thêm 1 kiểm chứng chưa từng nhìn (mục 6). | Toàn bộ |

Những điểm **làm đúng** (đã kiểm): chia theo Hash, không Hash nào ở 2 phía; điền thiếu học trên train; chọn K, ngưỡng, cấu hình gọn đều trên validation; tiền tố STRACE đúng nhân quả (đã kiểm trên dữ liệu thô: dòng k là cửa sổ 20 syscall **kết thúc** ở syscall k, tổng dòng k = min(k+1, 20) ở 100% dòng); không dùng `n_*` / `n_avail_*` làm đặc trưng mô hình tiền tố; các thí nghiệm đã tự ghi phần lớn các lối tắt trong `notes` / `caveats`. E5 chạy lại cho kết quả trùng khớp từng dòng.

## 2. Kiểm tra 3 quy tắc của đặc tả

| Quy tắc | Kết quả | Ghi chú |
|---------|---------|---------|
| Test chỉ mở 1 lần, không chọn gì trên test | **Đạt** ở từng thí nghiệm | `select` mở test 1 lần ở bước 6 (3 mô hình + mirai, chỉ báo cáo). `early`/`response`/`modality`/`crossarch` chọn ngưỡng trên val. `explain` tính SHAP/ca cục bộ trên test để báo cáo (đặc tả cho phép), permutation trên val. Xem G6 cho cấp dự án. |
| Chỉ thêm file `exp_*` | **Đạt**, 1 ngoại lệ hợp lý | PR #1 chỉ thêm `exp_explain.py`, `exp_response.py` + docs/outputs. Lịch sử `dev`: module nền chỉ đổi ở `c26ee6e` (`run_offline.py` bỏ qua bước chưa có) - do chủ pipeline, không phải agent thí nghiệm. |
| Kết quả vào `outputs/` | **Đạt** | Mọi thí nghiệm ghi qua `report.*` vào `outputs/results/offline/<tên>/`, `outputs/figures/offline/<tên>/`. |

## 3. Phát hiện chung (chi tiết)

### G1 + G2. Mirai vs Benign: lối tắt ở khắp nơi, không chỉ ở khởi động

Bằng chứng đã có trong repo:
- Ngày thu thập: lành tính toàn bộ 01/2026, mã độc toàn bộ 2025; luật "sar_t0 ≥ 01/2026 → Benign" đúng 100% (`audit/2_date_overlap.csv`).
- Chỉ dùng 3 con số độ dài (`length`): mirai macro-F1 0,981, binary 0,979 (`audit/5_length_baseline.csv`).
- Luật 1 dòng không học máy "2 syscall đầu khác `execve + set_thread_area`": TPR 99,3%, FPR 0% (`early/summary.json`).

Kiểm chứng riêng của người phản biện (đọc thẳng `dataset/<arch>/strace.parquet`, không qua cache của pipeline; `outputs/results/offline/review/`):

| Kiểm tra | Kết quả |
|----------|---------|
| Syscall thứ 2 là `set_thread_area` (MIPS/MIPSEL/x86) / `set_tls` (ARM) | Benign 9.678/9.678 (100%) · Mirai 52/7.602 (0,7%) · DarkNexus, Gafgyt, Generic 0% · syscall 1 luôn là `execve` |
| Có gọi `set_thread_area` ở bất kỳ đâu trong cả lần chạy | Benign 100% mọi kiến trúc · Mirai MIPS 7,4%, MIPSEL 7,3%, x86 4,3%, ARM 61% |
| Bỏ khởi động: đặc trưng chỉ trên cửa sổ từ dòng 21 (không còn chứa syscall 0-1), N = 10/50/200 dòng | TPR@FPR1% = 1,000 / 1,000 / 1,000 (FPR test 1,3% / 0,8% / 1,1%) |
| Bỏ 100 syscall đầu, N = 10/50/200 | TPR = 0,996 / 1,000 / 1,000 (FPR test 0,8% / 1,2% / 0,7%) |
| Như trên và bỏ luôn cột `set_thread_area`/`set_tls` | Không đổi |

(Chỉ chấm Hash còn dữ liệu sau dòng bắt đầu: 1.117 Mirai / 1.499 lành tính test với S=21; 1.037 / 1.474 với S=100. ARM lành tính 16 dòng và Mirai ARM rất ngắn bị loại khỏi phép thử này.)

Diễn giải:
- Tập lành tính có vẻ là chương trình liên kết động (trình nạp `ld.so` gọi TLS ngay sau `execve`), còn Mirai là nhị phân tĩnh. Đó là khác biệt **cách biên dịch** của 2 tập, không phải hành vi độc hại.
- Bỏ dấu vân tay này thì hai lớp vẫn khác nhau hoàn toàn ở mọi đoạn bản ghi, cộng thêm lối tắt đợt thu thập (G5) và độ dài. Nên **không thể** dùng dataset này để chứng minh "phát hiện sớm" cho Mirai vs Benign: TPR ~1 ở mọi tầm N là chuyện tất yếu, không phải năng lực của mô hình.
- Cảnh báo của tác giả PR #1 là **đúng nhưng chưa đủ**. Câu "mốc chặn rất sớm kế thừa lối tắt 2 syscall" đúng về thời điểm. Nhưng không được hiểu ngược lại là "bỏ 2 syscall đó đi thì kết quả sẽ phản ánh hành vi".
- Bài toán còn đo được điều gì đó: `malfam` (chỉ mã độc) và `family` (phần phân họ), như D5 trong `DECISIONS.md` đã ghi. Với phát hiện sớm, nên báo cáo đường macro-F1 `malfam` theo tầm N thay cho TPR Mirai.

### G3. macro-F1 family/malfam rất nhiễu

- Test có 1.865 Benign, 1.474 Mirai, 44 DarkNexus, **12 Gafgyt, 10 Generic**; val có 10 Gafgyt, 8 Generic. Một Hash Generic đoán đúng/sai làm F1 lớp đó đổi ~0,1, tức macro-F1 đổi ~0,02.
- CI bootstrap của lgbm family: [0,684; 0,870], rộng 0,19 (`benchmark/summary.json`).
- Chia lại train/val/test với 8 seed (cùng cách phân tầng, lgbm mặc định, `all`): 

  | Seed chia | 42 (split chính) | 1 | 2 | 3 | 4 | 5 | 6 | 7 | TB ± độ lệch |
  |-----------|-----|-----|-----|-----|-----|-----|-----|-----|-----|
  | macro-F1 family | 0,795 | 0,775 | 0,746 | 0,827 | 0,755 | 0,773 | 0,798 | 0,794 | 0,783 ± 0,026 |
  | F1 Generic | 0,40 | 0,14 | 0,00 | 0,33 | 0,17 | 0,29 | 0,40 | 0,24 | 0,25 ± 0,14 |
  | F1 Gafgyt | 0,67 | 0,82 | 0,80 | 0,91 | 0,74 | 0,70 | 0,67 | 0,83 | 0,77 ± 0,09 |

  MCC gần như không đổi (0,987 ± 0,002), và trung bình F1 của 3 lớp lớn (Benign, Mirai, DarkNexus) là 0,967 ± 0,007. Gần như toàn bộ dao động của macro-F1 đến từ Generic/Gafgyt. (`outputs/results/offline/review/split_variance.csv`)
- Hệ quả:
  - Benchmark: "xgb 0,827 > lgbm 0,795" không có ý nghĩa thống kê (CI chồng nhau).
  - Select: test "gọn K*=200: 0,834 vs đầy đủ: 0,758" không cho thấy mô hình gọn tốt hơn. Bản thân "đầy đủ" ở đây (0,758) khác lgbm đầy đủ của benchmark (0,795) chỉ vì bước 1 bỏ 935 cột, trong đó 477 cột SAR là hằng-số-có-NaN (mang thông tin "thiếu theo kiến trúc").
  - Đường K trên val không đơn điệu (gain: K=10 → 0,769; K=20 → 0,724; K=30 → 0,797). K*=200 được chọn chỉ vì 0,7787 ≥ 0,7871 − 0,01 (dư 0,0016). Chọn K là nhiễu.
  - Độ ổn định: Nogueira cho gain 0,46, SHAP 0,60, đồng thuận 0,71; MI cao (0,95) nhưng MI cho đường K kém nhất.
- Nên báo cáo thêm **macro-F1 không tính Gafgyt/Generic** (hoặc F1 từng lớp kèm support), và dùng CV lặp/nhiều split khi so mô hình.

### G4. Ngưỡng "dùng hết ngân sách FPR"

`metrics.threshold_at_fpr` trả về ngưỡng **thấp nhất** sao cho FPR val ≤ 1%. Khi lành tính và Mirai tách hoàn hảo trên val, ngưỡng rơi xuống đuôi điểm lành tính (τ ≈ 1e-7…1e-6 từ N ≥ 5, `response/thresholds.csv`), nên test có ~1% lành tính vượt ngưỡng mà TPR không tăng thêm.
- E5, kiểm chứng lại bằng ngưỡng nghiêm = điểm lành tính cao nhất trên val (FPR val = 0):

  | Chính sách | Chặn Mirai (gốc → nghiêm) | Chặn nhầm lành tính (gốc → nghiêm) |
  |-----------|---------------------------|------------------------------------|
  | 1/1 | 100% → 100% | 51 (2,73%) → 3 (0,16%) |
  | 2/3 | 100% → 100% | 14 (0,75%) → 0 |
  | 3/5 | 92,1% → 92,1% | 3 (0,16%) → 0 |

- Mọi lần chặn nhầm của E5 xảy ra ở N ≥ 20, đúng những mốc mà ngưỡng bắt đầu "tiêu" ngân sách (val FPR cảnh báo = 0 ở N ≤ 10, ≈0,9% ở N ≥ 20). Precision ở tỉ lệ cơ sở 1% (0,27 / 0,57 / 0,85) vì vậy chủ yếu phản ánh quy tắc ngưỡng.
- `crossarch` đã nhận ra chuyện này (`thrmin_*` vs `thr_*` điểm giữa). `modality` có ghi chú. `early`/`response` thì chưa.

### G5. SAR mang dấu kiến trúc và đợt chạy

`audit/7_arch_probe.csv`: SAR → kiến trúc 100% (cả `sar:common`); chỉ riêng cờ NaN của SAR → 77%. `audit/6_month_probe.csv`: SAR đoán tháng thu thập của mã độc 0,876 macro-F1. Nhưng baseline `arch` cũng đạt 0,894, nên phần lớn là lẫn kiến trúc; riêng ARM: 0,53 vs majority 0,43. Top-10 SHAP toàn cục có 2 đặc trưng SAR mạng. Khi viết "mô hình dựa vào X", nên ghi X có thể là dấu vết môi trường.

### G6. Tái sử dụng test ở cấp dự án

Các thí nghiệm sau được viết khi đã biết kết quả test của thí nghiệm trước (VD tham chiếu "lgbm test macro-F1 0,795" nằm ngay trong đặc tả giao cho agent). Không phải rò rỉ trực tiếp, nhưng nên ghi rõ trong báo cáo cuối. Nếu cần một con số "sạch", dùng CV lặp trên toàn bộ dữ liệu cho bảng chính, hoặc giữ riêng 1 kiến trúc / 1 đợt chưa xem.

## 4. Từng thí nghiệm

### E0 - `exp_audit` (dữ liệu)
- Đúng: đếm, ngày, trùng bản ghi, đầu dò tháng/kiến trúc, baseline độ dài. Khớp các "sự thật dữ liệu" trong đặc tả.
- Lưu ý: đầu dò tháng "cả 4 kiến trúc" lẫn kiến trúc (baseline `arch` 0,894 ≥ mọi nguồn); chỉ phạm vi "Chỉ ARM" là đáng tin để nói về đợt chạy.
- Thiếu (đề xuất): mục "syscall thứ 2 / liên kết động vs tĩnh" (G2) nên nằm ở audit vì nó ảnh hưởng mọi thí nghiệm STRACE.

### T3/T6 - `exp_benchmark` (so sánh mô hình)
- Đúng: cùng split, siêu tham số cố định, chọn tốt nhất theo val (`best_val`), dedup theo `strace_sig`, chi phí ghi rõ "máy trạm".
- Vấn đề: G3 (xgb vs lgbm không phân biệt được); mirai/binary = 1,000 vô nghĩa (G1). Đối chiếu pipeline cũ khác tập test và khác số lớp, nên chỉ mang tính định tính (đã ghi).
- Dedup family thay đổi rất ít (0,795 → 0,796): bản ghi trùng chủ yếu là ARM lành tính/Mirai, vốn đã dễ.

### E3 - `exp_modality` (nguồn dữ liệu)
- Đúng: CI ghép cặp cho hiệu macro-F1, bảng chi phí thu thập, logreg đối chứng.
- Kết luận đứng vững: gateway chỉ PCAP mất nhiều ở family (−0,36 [−0,43; −0,26]) và malfam (−0,42).
- Kết luận **không** đứng vững: đóng góp biên STRACE ở malfam (+0,14, CI chứa 0); đóng góp biên SAR/PCAP (CI chứa 0). "pcap+sar" (0,654) thấp hơn "sar" (0,677) là nhiễu G3.
- `mirai` "pcap 0,959" vẫn có thể là đợt thu thập (lưu lượng nền sandbox), như `early` đã ghi.

### E4 - `exp_crossarch` (giữ lại kiến trúc)
- Đúng: lớp chỉ có ở kiến trúc test bị bỏ và ghi lại; tham chiếu cùng phân phối; cột chết + tỉ lệ gain; `thr_*` vs `thrmin_*`.
- Kết luận đứng vững: giữ ARM thì family sụp (0,29), gần như toàn bộ Benign ARM bị đoán Mirai (FPR 99%); `strace:common` đỡ hơn (0,51).
- Lưu ý: family-ARM sụp còn mirai-ARM thì không (FPR 0) - hai bài toán cùng dữ liệu mà ra 2 kết luận ngược nhau. Nên ghi chú, vì có thể do trọng số lớp/softmax 5 lớp chứ không phải "ARM khác hẳn".
- Few-shot ARM +0,5% → 0,48: 69% Hash ARM có bản ghi trùng, nên vài Hash chuyển sang train có thể "dạy thuộc" cả nhóm 1.687 lành tính chung 1 bản ghi. `uniq_macro_f1` (0,45) mới là con số nên trích. Đối chiếu Zhang (0,995) chỉ định tính (đã ghi).

### E1 - `exp_early` (phát hiện sớm)
- Đúng: nhân quả, đối chứng mô hình cả-lần-chạy áp lên tiền tố, TTD có biến thể `tich_luy_1pct`, có luật `rule_startup`, phân nhóm ngắn/dài và ARM.
- Vấn đề: G1 - TPR 1,0 ở mọi tầm STRACE/SAR không đo được phát hiện sớm hành vi (tự ghi một phần ở `notes.khoi_dong`, `notes.shortcut`). G4 - FPR test theo mốc dính quy tắc ngưỡng.
- Đề xuất: đường `malfam` / `family` theo tầm là kết quả có giá trị hơn (family N=10 → 0,55, N=1000 → 0,77).

### T2/E2 - `exp_select` (chọn đặc trưng)
- Đúng: xếp hạng chỉ trên train (5-fold), MI điền trung vị trong fold, tỉa tương quan trên train, K và cấu hình gọn chọn trên val, test 1 lần.
- Vấn đề: G3 (K* và "gọn tốt hơn đầy đủ" là nhiễu). Bước 1 bỏ cả cột hằng-có-NaN, nên "đầy đủ" ≠ benchmark. 19/200 đặc trưng K* bị cờ lối tắt độ dài (|ρ| > 0,8). Mirai K*=5 vô nghĩa (G1).
- Kết luận đứng vững: mô hình nhỏ hơn ~5 lần (400 KB vs 2,1 MB) mà không mất chất lượng đo được; tập K* cần 40 syscall.

### T4/T5 - `exp_explain` (SHAP) - PR #1
- Đúng: SHAP cân bằng theo lớp, permutation trên val chỉ cho cột có gain > 0 (đúng, không phải xấp xỉ), ca cục bộ, chi phí, cảnh báo nhân quả và LIME.
- Vấn đề:
  1. Jaccard giữa phương pháp (0,21-0,29) thấp **một phần do thiết kế**: gain là tổng đa lớp (Mirai/Benign chi phối), SHAP là cân bằng theo lớp, permutation đo trên val bằng macro-F1 (nhạy với ~8 Generic). Ba thứ đo 3 mục tiêu khác nhau trên 2 tập khác nhau.
  2. Jaccard giữa kiến trúc (TB 0,11) không có **đường nền nhiễu**: mô hình mỗi kiến trúc có tập lớp khác nhau (ARM không có Gafgyt; MIPS/MIPSEL không có Generic), lớp hiếm trong test kiến trúc chỉ 1-6 Hash. Chưa biết 2 lần chạy cùng kiến trúc (khác seed/mẫu) cho Jaccard bao nhiêu. Chưa đủ để kết luận "các kiến trúc dựa vào đặc trưng khác nhau".
  3. Ca "Benign bị đoán Mirai" không có (0 ca), đúng với benchmark (fp_benign = 0).
  4. Top-1 `strace_sem_mmap_max`, top-2 `strace_sem_set_tid_address_mean` (audit: ρ = 0,61 với 1/n_strace khi có mặt); 2 đặc trưng SAR mạng trong top-10 (G5).
- Tái lập: chạy lại khớp mọi CSV kết quả (top-20, Jaccard, ca cục bộ, theo kiến trúc); chỉ `cost.csv` (thời gian đo) và ảnh beeswarm khác.

### E5 - `exp_response` (mô phỏng chặn) - PR #1
- Đúng: phát lại theo mốc, chỉ chấm khi có dữ liệu mới (chặt hơn `early` một chút: `n_strace > N_{i-1}`), 3 chính sách k/m, cô lập sau 2 cảnh báo liên tiếp, lệnh iptables chỉ in ra kèm lệnh gỡ, tỉ lệ cơ sở. Chạy lại khớp từng dòng `policy.csv`, `hash_levels.csv`; `thresholds.csv` chỉ khác cột thời gian fit.
- Vấn đề:
  1. G2: chặn ở N=2 (1/1), N=5 (2/3), N=10 (3/5) là do dấu vân tay + số lần chấm tối thiểu, không phải phát hiện hành vi sớm. Mức N chặn chỉ phản ánh **k** của chính sách.
  2. G4: chặn nhầm lành tính và precision ở tỉ lệ cơ sở chủ yếu do quy tắc ngưỡng (bảng ở G4).
  3. "Bỏ lọt 7,9%" của chính sách 3/5 = 116 Mirai ARM + 1 MIPSEL có bản ghi 3-4 syscall: chỉ được chấm 3 lần (N=1, 2, 5), N=1 không bao giờ cảnh báo (τ=0,5), nên không thể đạt 3 cảnh báo. Đây là giới hạn độ dài bản ghi, không phải mô hình bỏ sót.
  4. Precision ở tỉ lệ cơ sở dùng FPR điểm. Khi FPR đo được nhỏ (VD 3/1.865), nên dùng cận trên Wilson, nếu không precision bị lạc quan.
  5. Mức "cô lập" chỉ cần 2 cảnh báo liên tiếp sau chặn. Với Mirai (p ≈ 1 ở mọi mốc) gần như luôn đạt, nên tỉ lệ cô lập cũng không mang thông tin.

## 5. Tái lập

- Cache đặc trưng dựng lại từ đầu trong môi trường sạch (`features.build_all()`); `python -m offline.test_offline` → OK (17.023 Hash).
- `exp_response.run()` chạy lại: trùng khớp kết quả đã commit ở PR #1.
- `exp_explain.run()` chạy lại (~10 phút): mọi CSV kết quả trùng khớp, chỉ thời gian đo (`cost.csv`, `runtime_s`) khác.
- Không chạy lại audit/benchmark/modality/crossarch/early/select đầy đủ (mỗi cái 4-10 phút). Lgbm family seed 42 trong phép chia lại (G3) cho 0,7951, khớp benchmark 0,7951.
- Thư viện: lightgbm 4.7.0, xgboost 3.4.1, shap 0.54.1, duckdb 1.5.6, scikit-learn 1.9.1, Python 3.13. `requirements.txt` không ghim phiên bản; nên ghim để tái lập.

## 6. Đề xuất (đã làm hết ngày 2026-10-21, xem mục 6b)

Ưu tiên cao (thay đổi cách diễn giải, ít code):
1. Trong báo cáo/đặc tả: ghi rõ mirai/binary và các con số TPR "phát hiện sớm" / "chặn sớm" là **giới hạn trên do lối tắt dataset**, kèm bảng G1/G2. Chuyển kết quả phát hiện sớm chính sang `malfam`/`family` theo tầm.
2. `exp_early`, `exp_response`: thêm biến thể ngưỡng "nghiêm" (FPR val = 0 hoặc điểm giữa như `crossarch.thr_*`) bên cạnh ngưỡng 1%; dùng cận trên Wilson của FPR khi tính precision ở tỉ lệ cơ sở.
3. `exp_audit`: thêm mục "syscall thứ 2 / có gọi TLS" (G2) và phép thử "bỏ S syscall đầu" (script ở `outputs/results/offline/review/`).

Ưu tiên trung bình:
4. Benchmark/select/modality: báo cáo macro-F1 không tính Gafgyt/Generic, và lặp nhiều split (hoặc CV lặp 5×5) cho bảng so sánh chính. Không viết "A tốt hơn B" khi CI ghép cặp chứa 0.
5. `exp_select` bước 1: chỉ bỏ cột toàn NaN / toàn hằng **kể cả NaN**, hoặc ghi rõ việc bỏ 477 cột SAR hằng-có-NaN.
6. `exp_explain`: thêm đường nền Jaccard (cùng kiến trúc, 2 seed hoặc 2 nửa mẫu test) và so 3 phương pháp trên cùng 1 tập, cùng 1 mục tiêu (cân bằng theo lớp).
7. Ghim phiên bản thư viện trong `src/requirements.txt`.

## 6b. Kết quả sau khi sửa (2026-10-21)

Tất cả chạy lại trên split chính `12c71c5d`, không chọn gì trên test. Thí nghiệm mới `exp_robust` chỉ dùng train+val (CV 5 fold).

| # | Đã làm | Kết quả chính |
|---|--------|---------------|
| 1 | Đặc tả/báo cáo ghi mirai/binary là giới hạn trên; `exp_early` thêm tầm phát hiện cho `malfam` (`horizon_malfam.csv`, hình `malfam_macro_f1`) | malfam macro-F1 theo tầm STRACE: N=10: 0,433; N=50: 0,619; N=200: 0,639; N=1000: 0,684; cả bản ghi 0,688. Đây mới là đường "phát hiện sớm" có ý nghĩa: cần vài trăm syscall chứ không phải 2. |
| 2 | Ngưỡng nghiêm (FPR val = 0) trong `exp_early` và `exp_response`, cận trên Wilson 95% của FPR, precision bi quan | E5 mirai, ngưỡng nghiêm: chặn 100% Mirai ở 1/1 và 2/3, 92,1% ở 3/5; chặn nhầm 0,16% (1/1), 0% (2/3, 3/5) so với 2,73% / 0,75% / 0,16% ở ngưỡng 1%. Precision 2/3 ở tỉ lệ cơ sở 1%: 1,00 (bi quan theo Wilson 0,83), so với 0,57 (bi quan 0,45) ở ngưỡng 1%. E1 ngưỡng nghiêm: TPR STRACE N=10..1000 vẫn 0,999-1,0, FPR test 0-0,05%. |
| 3 | `exp_audit` mục 10: `10_startup_tls.csv`, `10_skip_startup.csv` | Lặp lại được G2: 100% Benign có TLS ở syscall 2, Mirai 0,67%, họ khác 0%. Bỏ 21 hoặc 100 syscall đầu, kể cả bỏ luôn mọi syscall TLS: TPR mirai 0,996-1,0, FPR 0,8-1,3%. Lối tắt không nằm riêng ở khởi động. |
| 4 | Cột `test_macro_f1_lop_lon` (macro-F1 3 lớp lớn Benign/DarkNexus/Mirai: bỏ Gafgyt/Generic khỏi danh sách lớp VÀ bỏ các Hash có nhãn thật Gafgyt/Generic; một hàm chung `metrics.major_f1` cho mọi thí nghiệm) trong benchmark, modality, select; `exp_robust` (CV 5 fold) | Benchmark family: xgb 0,827 / lgbm 0,795 nhưng lớp lớn 0,978 / 0,971. CV: xgb hơn lgbm +0,004 ± 0,008 (3/5 fold) -> **không khác nhau**. Modality lớp lớn: strace 0,970, sar+strace 0,974, all 0,971 -> khác biệt giữa nhóm nguồn có STRACE là nhiễu. |
| 5 | `exp_select` bước 1 giữ cột hằng-có-NaN | Còn 1.558/2.016 cột (trước là 1.081). K* đổi từ 200 thành 100. Mô hình gọn: test macro-F1 0,840 (lớp lớn 0,970) so với đầy đủ 0,795 (lớp lớn 0,971, bằng lgbm của benchmark) -> lợi thế của mô hình gọn chỉ nằm ở 2 lớp nhỏ, lớp lớn bằng nhau. |
| 6 | `exp_explain`: nền nhiễu Jaccard (2 nửa train cùng kiến trúc), SHAP trên validation | Jaccard top-20 giữa kiến trúc TB 0,113 (min 0,053); nền nhiễu cùng kiến trúc chỉ 0,14-0,21. Nghĩa là **top-20 SHAP không ổn định ngay cả trong 1 kiến trúc**, nên con số 0,11 không chứng minh "mỗi kiến trúc dùng đặc trưng khác nhau". SHAP test ~ SHAP val 0,74; SHAP val ~ permutation (cùng tập) 0,33, gain ~ permutation 0,21 -> các phương pháp vẫn bất đồng thật, không chỉ do khác tập. |
| 7 | Ghim phiên bản trong `src/requirements.txt` | pandas 3.0.5, numpy 2.5.3, scikit-learn 1.9.1, xgboost 3.4.1, lightgbm 4.7.0, shap 0.54.1, matplotlib 3.11.2, duckdb 1.5.6, pyarrow 26.0.0. |

### Mất cân bằng lớp (`exp_robust`, CV 5 fold trên train+val, family)

| Cấu hình | macro-F1 | macro-F1 lớp lớn | F1 Gafgyt | F1 Generic | Hơn `can_bang` |
|----------|----------|------------------|-----------|------------|----------------|
| `can_bang` (trọng số balanced, mặc định zoo) | 0,792 ± 0,029 | 0,970 | 0,82 | 0,24 | - |
| `khong_trong_so` | 0,760 ± 0,036 | 0,969 | 0,68 | 0,23 | -0,031 (1/5 fold hơn) |
| `can_bang_sqrt` (trọng số căn bậc 2) | 0,768 ± 0,026 | 0,969 | 0,77 | 0,17 | -0,024 (2/5) |
| `lap_mau` (lặp mẫu lớp nhỏ lên 500) | 0,774 ± 0,029 | 0,969 | 0,77 | 0,20 | -0,017 (1/5) |
| `nguong_lop` (hệ số xác suất theo lớp, chọn trên 20% tách từ train) | **0,811 ± 0,025** | 0,971 | 0,84 | 0,31 | **+0,019 ± 0,017 (4/5)** |
| `xgb` | 0,796 ± 0,031 | 0,967 | 0,80 | 0,28 | +0,004 (3/5) |
| `k_sao` (K*=100 của select) | 0,776 ± 0,032 | 0,968 | 0,81 | 0,18 | -0,015 (2/5) |
| `gop_khac` (Gafgyt+Generic -> "Khác", 4 lớp) | 0,870 ± 0,019 | 0,971 | - | - | bài toán khác; F1 "Khác" 0,58 |

malfam: `can_bang` 0,734 ± 0,043 so với `khong_trong_so` 0,699 ± 0,034.

Kết luận về mất cân bằng:
- Lưu ý cấu hình: mọi biến thể lgbm ở đây (kể cả gốc `can_bang`) dùng 200 cây và `min_child_samples=5`, khác lgbm mặc định của zoo mà các thí nghiệm khác dùng (300 cây, `min_child_samples=20` mặc định của LightGBM; learning rate 0,1 như nhau). Lý do: giữ cấu hình không trọng số ổn định và chạy CV trong < 30 phút. Các kết luận dưới đây là cho cấu hình này.
- Trọng số balanced hiện tại đã là lựa chọn tốt; các cách cân bằng khác (sqrt, lặp mẫu) không hơn. Mọi cách đều **không đổi** 3 lớp lớn (0,967-0,971).
- Cái duy nhất giúp thật là **ngưỡng theo lớp** (+0,019, hơn ở 4/5 fold), chủ yếu nhờ Generic (0,24 -> 0,31). Mức tăng nhỏ và hệ số chọn trên rất ít mẫu (~6 Generic), nên coi là gợi ý, chưa đưa vào mô hình chính.
- Generic vẫn ~0,2-0,3 với mọi cách: vấn đề là lớp này không tách được (nhãn "Generic" có thể là tập hợp nhiều họ), không phải do mất cân bằng. Gộp vào "Khác" cho macro-F1 0,87 nhưng F1 "Khác" chỉ 0,58.
- Đề xuất cho báo cáo cuối: báo cả macro-F1 5 lớp và macro-F1 3 lớp lớn, kèm độ lệch qua fold; không xếp hạng mô hình khi chênh lệch < ~0,03.

Còn lại chưa làm: G6 (một kiểm chứng chưa từng nhìn cho con số cuối) cần dữ liệu mới hoặc một tập giữ lại do nhóm quyết định; CV mới lặp 1 lần (5 fold), chưa lặp nhiều seed.

## 7. File của người phản biện

- `outputs/results/offline/review/first_two_syscalls.csv` - syscall 1, 2 và độ dài của từng Hash (đọc từ parquet thô).
- `outputs/results/offline/review/ablation_startup_S21.csv`, `ablation_startup_S100.csv` - phép thử bỏ khởi động.
- `outputs/results/offline/review/e5_strict_threshold.csv` - E5 với ngưỡng nghiêm.
- `outputs/results/offline/review/split_variance.csv` - macro-F1 family qua 8 lần chia.
- `src/offline/review/*.py` - script tạo các file trên (chuyển từ `outputs/` vào `src/` theo CONTRIBUTING; chạy từ thư mục bất kỳ, cần dataset + `src/`; không sửa file nào của pipeline, không ghi đè `split_offline.json`).
