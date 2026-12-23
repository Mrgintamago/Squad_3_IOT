# Mục lục phụ lục và cách tái lập kết quả

Tệp này là danh mục phụ lục của báo cáo (bước 11 trong `ghi_chu_thong_nhat_sua_bao_cao.md`). Mỗi phụ lục ghi: nội
dung, mã nguồn, tệp kết quả có sẵn trong repo, lệnh tái lập. Mọi lệnh chạy từ **gốc repo**, trừ khi ghi khác.

- Repo: `https://github.com/Mrgintamago/Squad_3_IOT`. Đường dẫn và số dòng trong tệp này đúng ở commit bản nộp
  `<điền commit bản nộp>`; khi trích trong báo cáo, ghi kèm commit đó.
- Dữ liệu: 12 tệp parquet của CIC-YNU-IoTMal 2026 nằm sẵn trong `dataset/<kiến trúc>/{strace,sar,pcap}.parquet`
  (257 MB). Không cần tải thêm.
- Phân biệt hai loại mã:
  - pipeline chung của nhóm: `src/offline/` (thí nghiệm `exp_*`), `src/realtime/`, `emu/sandbox/`;
  - phần rà soát báo cáo: `docs/review/scripts/tamhv14_*.py`. Phần này chỉ đọc dữ liệu, bảng đặc trưng, mô hình
    đã lưu và kết quả có sẵn; không đổi dữ liệu, split hay mô hình của pipeline. Đầu ra ở `docs/review/tamhv14_<tên>/`.
- Phân biệt thí nghiệm và mô hình dùng trong kết quả cuối:
  - ngoại tuyến: LightGBM bài toán family trên 2.016 đặc trưng (macro-F1 test 0,795) và mô hình gọn K\* = 100
    (0,840);
  - trực tuyến: cấu hình `bo100_nosar`, tệp `outputs/models/shortcut/bo100_nosar/bundle_mirai.pkl`.
  - Mọi `exp_*` khác là thí nghiệm.

## Danh mục

| PL | Tên | Trả lời góp ý |
|---|---|---|
| A | Mã nguồn, môi trường, cách tái lập | Quang, Thuyên: "thư mục code + script reproduce" |
| B | Sandbox và pipeline trực tuyến | Quang: "mở script pipeline setup" |
| C | Cấu hình thí nghiệm | Thuyên: "cung cấp cấu hình thí nghiệm" |
| D | Kết quả lựa chọn đặc trưng | Thuyên: "lựa chọn đặc trưng không thấy trong báo cáo" |
| E | Xử lý giá trị thiếu và vô cực | Thuyên: "mã nào bỏ NaN" |
| F | Miền giá trị và phân bố của mọi cột | "23 cột", "miền giá trị, phân bố" |
| G | Chuẩn hóa tên cột lời gọi hệ thống | "gom tên", "diff" |
| H | Họ dưới 10 mẫu | "con gà quả trứng", B4.1–B4.3 |
| I | Hợp cột của bốn kiến trúc | "map cùng tên cột giữa 4 kiến trúc" |
| J | Phát hiện trực tuyến: mô hình theo mốc, p, r, α | "cách tính π và α chưa chặt chẽ" |
| K | Kết quả trực tuyến | số liệu Bảng 3.4–3.6 |
| L | Định dạng luồng sự kiện NDJSON | Quang: pipeline trực tuyến |

---

## PL A. Mã nguồn, môi trường, cách tái lập

**Môi trường.** Python 3.13. Phiên bản ghim trong `src/requirements.txt`: pandas 3.0.5, numpy 2.5.3, scikit-learn
1.9.1, xgboost 3.4.1, lightgbm 4.7.0, shap 0.54.1, duckdb 1.5.6 (duckdb 2.x không chạy được `features.py`), pyarrow
26.0.0.

```bash
pip install -r src/requirements.txt
```

**Thư mục mã.**

| Thư mục | Vai trò |
|---|---|
| `src/offline/features.py` | dựng bảng đặc trưng 1 dòng / Hash (6 bước tiền xử lý) |
| `src/offline/data.py`, `splits.py` | căn chỉnh 3 nguồn, lọc bài toán, chia train / val / test |
| `src/offline/zoo.py`, `metrics.py` | 6 mô hình, chỉ số và khoảng tin cậy |
| `src/offline/exp_*.py` | các thí nghiệm ngoại tuyến (mỗi tệp có `run()`) |
| `src/run_offline.py` | chạy các thí nghiệm theo thứ tự |
| `src/realtime/` | máy biên: tính đặc trưng theo luồng, luật báo động, phát lại |
| `emu/sandbox/` | sandbox 4 kiến trúc giả lập (PL B) |
| `docs/review/scripts/` | script rà soát báo cáo (PL F–K) |

**Lệnh chung.**

```bash
python src/run_offline.py                       # các bước mặc định: features, audit, benchmark, modality, crossarch, early, select, explain, response, robust
```

```bash
python src/run_offline.py --steps select        # chỉ một bước
```

```bash
cd src && python -m offline.exp_shortcut        # thí nghiệm biến thể trực tuyến, lưu bundle bo100_nosar
```

Bảng đặc trưng ghi vào `outputs/cache/` (không đưa lên git, dựng lại khoảng 5 phút). Kết quả ghi vào
`outputs/results/offline/<bước>/`, tóm tắt mọi bước ở `outputs/results/offline/summary.json`.

**Bảng ánh xạ số liệu trong báo cáo → script → tệp.** Số bảng/hình điền theo bản báo cáo sau khi đánh số lại.

| Nội dung trong báo cáo | Script | Tệp kết quả |
|---|---|---|
| 20.274 → 17.023 Hash, 2.016 đặc trưng, split 64/16/20 | `src/offline/features.py`, `data.py`, `splits.py` | `outputs/results/offline/split_offline.json`, `outputs/results/offline/audit/` |
| So sánh 6 mô hình × 4 bài toán | `src/offline/exp_benchmark.py` | `outputs/results/offline/benchmark/summary.csv`, `per_class.csv`, `confusion_lgbm_family.csv` |
| Lựa chọn đặc trưng, K\* = 100, mô hình gọn | `src/offline/exp_select.py` | `outputs/results/offline/select/` (PL D) |
| Bộ đặc trưng khuyến nghị (0,824) | `src/offline/exp_chooseset.py` | `outputs/results/offline/final_features/` |
| 23 cột bị cắt cụt, miền giá trị | `tamhv14_domain.py` | `docs/review/tamhv14_domain/` (PL F) |
| 181 → 158 → 133 tên lời gọi | `tamhv14_rename_table.py` | `docs/review/tamhv14_rename/` (PL G) |
| Họ dưới 10 mẫu | `tamhv14_rare_families.py` | `docs/review/tamhv14_rare_families/` (PL H) |
| Hợp / giao cột 4 kiến trúc | `tamhv14_crossarch_consistency.py`, `tamhv14_sar_probe.py` | `docs/review/tamhv14_crossarch/`, `tamhv14_sar_probe/` (PL I) |
| Biến thể trực tuyến, lý do chọn `bo100_nosar` | `src/offline/exp_shortcut.py` | `outputs/results/offline/shortcut/alarm_val.csv` |
| p, r, α, ví dụ theo mô hình | `tamhv14_online.py` | `docs/review/tamhv14_online/` (PL J) |
| Bảng 3.4–3.6: chạy thật 03/11, phát lại | `tamhv14_online_results.py` | `docs/review/tamhv14_online_results/` (PL K) |

---

## PL B. Sandbox và pipeline trực tuyến

Sandbox dựng lại môi trường thu dữ liệu của tác giả bộ dữ liệu: 4 máy IoT giả lập (QEMU + OpenWrt) cho ARM, MIPS,
MIPSEL, x86 và 1 máy biên chấm điểm. Mã worker chép nguyên từ repo sandbox của tác giả (`UNBCIC/CIC-YNU-IoTMal-Sandbox`,
commit `0ce8796`); thay đổi ghi trong `emu/sandbox/worker/CHANGES.md`.

| Thành phần | Tệp |
|---|---|
| Cài môi trường trong Ubuntu (1 lệnh) | `emu/sandbox/lab.sh install` |
| QEMU, tshark ghim theo Ubuntu 22.04 (kiểm sha256) | `emu/sandbox/setup/jammy_qemu.sh`, `jammy_packages.txt`, `jammy_qemu_sha256.txt` |
| Biến môi trường, cấu hình | `emu/sandbox/setup/sandbox_env.sh`, `sandbox.conf.example`, `ram_profile.conf` |
| Mạng cô lập của máy ảo | `emu/sandbox/net/sandbox_net.sh`, `responder.conf` |
| Chạy mẫu, thu strace / sar / pcap | `emu/sandbox/cli/sandbox.py`, `sandbox_worker.sh`, `rt_collect.py`, `realtime.py` |
| Chuyển log thô → bảng như parquet | `emu/sandbox/convert/strace_windows.py`, `pcap_windows.py`, `sar_table.py` |
| Gửi sự kiện tới máy biên | `emu/sandbox/cli/edge_ndjson.py` (PL L) |
| Máy biên: nhận sự kiện, chấm, báo động | `src/realtime/live.py`, `stream_features.py`, `stream_policy.py` |

Tài liệu cài đặt: `docs/sandbox/02_install.md` (ngắn), `emu/sandbox/README.md` mục 10 (từ đầu: VMware, Ubuntu, nối
laptop), mục 10.11 (những gì được ghim để tái lập và những gì không: tốc độ CPU giả lập không tái lập tuyệt đối).

```bash
bash emu/sandbox/lab.sh install
```

```bash
python src/realtime/live.py --task mirai --model-dir outputs/models/shortcut/bo100_nosar --listen 127.0.0.1:9900
```

Máy biên nghe ở cổng 9900; sandbox đặt `RT_EDGE=127.0.0.1:9900` trong `sandbox.conf`. Chấm lại một lượt từ luồng đã
lưu (tệp gzip, `live.py` đọc từ đầu vào chuẩn):

```bash
zcat outputs/results/sandbox/20261103/live/arm_malware/<lượt>.edge.ndjson.gz | python src/realtime/live.py --task mirai --model-dir outputs/models/shortcut/bo100_nosar
```

Mỗi lượt chạy ghi `run.json` (commit code, sha256 image, phiên bản QEMU/tshark, cấu hình); bản lưu trong repo ở
`outputs/results/sandbox/<đợt>/run_json/`.

---

## PL C. Cấu hình thí nghiệm

**Chia dữ liệu** (`src/config.py` dòng 95, 214–216; `src/offline/splits.py` dòng 68–78): seed 42; tách test 20% theo
Hash, phân tầng theo nhãn; tách validation 20% phần còn lại → 64/16/20; `split_id` `12c71c5d`; lưu ở
`outputs/results/offline/split_offline.json`. Họ có ít hơn 10 Hash không là lớp của bài toán family / malfam
(`MIN_CLASS_HASHES = 10`, dòng 216).

**Mô hình** (`src/offline/zoo.py` dòng 36–60, 76). Mọi mô hình trừ majority đều cân bằng lớp: `class_weight="balanced"`;
riêng XGBoost dùng trọng số mẫu tương đương `compute_sample_weight("balanced")` khi học (dòng 76). `random_state = 42`.

| Mô hình | Siêu tham số mặc định | Giá trị thiếu |
|---|---|---|
| majority | lớp nhiều nhất | — |
| hồi quy logistic | `max_iter` 2000, chuẩn hóa StandardScaler | điền trung vị |
| cây quyết định | `max_depth` 6 | điền trung vị |
| rừng ngẫu nhiên | 300 cây, không giới hạn độ sâu | điền trung vị |
| XGBoost | 300 cây, `max_depth` 8, `learning_rate` 0,1, `tree_method` hist | giữ NaN |
| LightGBM | 300 cây, `max_depth` 8, `num_leaves` 31, `learning_rate` 0,1, `deterministic` | giữ NaN |

**Lựa chọn đặc trưng** (`src/offline/exp_select.py` dòng 36–40): lưới K ∈ {5, 10, 20, 30, 50, 100, 200} và toàn bộ đặc trưng (dòng 151–155); LightGBM
nhanh 150 cây, `learning_rate` 0,2 cho các vòng lặp; dung sai TOL = 0,01 macro-F1; MI trên 4.000 dòng mẫu, SHAP trên
1.500 dòng, tương quan Spearman trên 5.000 dòng cho 600 đặc trưng đầu, bỏ một trong hai đặc trưng khi |ρ| > 0,95;
khoảng tin cậy 500 lần bootstrap; cấu hình gọn thử 50 / 100 / 300 cây × sâu 4 / 8 (dòng 272–273), chọn 50 cây, sâu 4.

**Khoảng tin cậy** (`src/config.py` dòng 218): 1.000 lần bootstrap theo Hash, 95%.

**Trực tuyến** (`src/offline/exp_stream.py` dòng 83, `exp_shortcut.py` dòng 54–62, `src/realtime/stream_policy.py`
dòng 42, 148; `src/config.py` dòng 225):

| Tham số | Giá trị |
|---|---|
| Mô hình mỗi mốc | LightGBM 150 cây, `learning_rate` 0,2 |
| Mốc strace | 10 mốc, 1–1.000 dòng cửa sổ; bỏ `SKIP_ROWS` = 100 + 20 − 1 = 119 dòng đầu |
| Mốc pcap | 6 mốc, 1–50 cửa sổ 10 gói |
| Tập hiệu chỉnh | Hash lành tính của tập kiểm định (1.491; 1.167 cho mô hình strace) |
| Mức báo nhầm mục tiêu τ | 1% (`TARGET_FPR = 0.01`) |
| Luật quyết định | `any`: báo động khi một mô hình bất kỳ có r ≤ α |

---

## PL D. Kết quả lựa chọn đặc trưng

Thí nghiệm `exp_select` (`src/offline/exp_select.py`), 6 bước: lọc cột → xếp hạng đồng thuận 5 fold + tỉa tương quan →
đường K → độ ổn định → chi phí và cấu hình gọn → kiểm thử một lần. Nội dung viết trong báo cáo theo bước 8 của ghi chú
(đã duyệt); phụ lục đưa các bảng đầy đủ.

| Tệp (`outputs/results/offline/`) | Nội dung |
|---|---|
| `select/rankings.csv` | thứ hạng đặc trưng theo MI, gain, mean\|SHAP\| và thứ hạng đồng thuận |
| `select/k_curve.csv`, `select/mirai_k_curve.csv` | đường K trên tập kiểm định (K\* = 100, macro-F1 0,803) |
| `select/stability.csv`, `select/stability_freq.csv` | Nogueira, Jaccard giữa top-K\* của 5 fold (đồng thuận 0,6548); tần suất chọn từng đặc trưng |
| `select/selected_features.json` | 100 đặc trưng của K\* (40 strace, 38 sar, 22 pcap) |
| `select/compact.csv` | 6 cấu hình gọn (50 / 100 / 300 cây × sâu 4 / 8) trên tập kiểm định |
| `select/test.csv`, `select/mirai_test.csv` | kiểm thử một lần: mô hình gọn 0,8399 so với đầy đủ 0,7951 |
| `select/length_flags.csv` | 10/100 đặc trưng tương quan mạnh với độ dài bản ghi |
| `validity3/design_2x2.csv` | bảng 2 × 2 (100 / tất cả đặc trưng × 50 cây sâu 4 / 300 cây sâu 8) trên tập kiểm thử: 0,8399 / 0,8239 / 0,8216 / 0,7951, kèm CI 95% |
| `final_features/comparison.csv` | so sánh các bộ ứng viên (`exp_chooseset.py`), nguồn của 0,824 |

```bash
python src/run_offline.py --steps select
```

```bash
python src/run_offline.py --steps validity3 chooseset
```

Ngoại lệ cần ghi: K\* từng được sửa từ 200 xuống 100 sau khi đã xem kết quả kiểm thử của lần chạy trước.

---

## PL E. Xử lý giá trị thiếu và vô cực

Không có bước nào "bỏ NaN" theo dòng. Giá trị thiếu được xử lý ở 6 loại chỗ, theo thứ tự trong pipeline:

| # | Vị trí | Việc làm | Lý do |
|---|---|---|---|
| 1 | `src/offline/features.py` dòng 91–96 (`_aggs`, `guard=True`) | sar, pcap: ô vô cực hoặc NaN coi là thiếu trước khi tính mean / std / max | vd cột pcap `Rate` = vô cực khi chia cho 0 |
| 2 | `src/offline/features.py` dòng 206–208 (bảng cả lần chạy), dòng 304–305 (bảng tiền tố cho phát hiện sớm / trực tuyến) | strace: lời gọi không có cột ở một kiến trúc → 0 (chỉ cho Hash có strace) | không có cột nghĩa là không có lời gọi đó |
| 3 | `src/offline/data.py` dòng 51–56 (`aligned`) | bỏ **Hash** thiếu một trong 3 nguồn hoặc nhãn Unknown (20.274 → 17.023) | so sánh 3 nguồn trên cùng tập mẫu |
| 4 | `src/offline/exp_select.py` dòng 43–46 (`_informative`) | bỏ **cột** toàn NaN hoặc hằng không có NaN trên train; giữ cột hằng có NaN | cây vẫn tách được theo "thiếu / không thiếu" |
| 5 | `src/offline/exp_select.py` dòng 80 và 97 | điền trung vị (rồi 0) chỉ để tính MI và Spearman | hai phép đo này không nhận NaN; không đổi dữ liệu huấn luyện |
| 6 | `src/offline/zoo.py` dòng 39–50 | logistic, cây, rừng ngẫu nhiên: `SimpleImputer(strategy="median")` học trên train; LightGBM, XGBoost giữ NaN | hai thư viện tăng cường gradient xử lý thiếu trong thuật toán |

Sar thiếu ở một kiến trúc **không** điền 0 (khác strace): cột không có ở kiến trúc đó nghĩa là bộ đếm không tồn tại
trên phần cứng giả lập, không phải giá trị 0 (PL I).

---

## PL F. Miền giá trị và phân bố của mọi cột

Script: `docs/review/scripts/tamhv14_domain.py`. Đọc 12 tệp parquet, không học mô hình.

```bash
python docs/review/scripts/tamhv14_domain.py
```

| Tệp (`docs/review/tamhv14_domain/`) | Nội dung |
|---|---|
| `tamhv14_columns.csv` | 2.325 dòng, mỗi (nguồn, kiến trúc, cột): kiểu, số ô thiếu / NaN / vô cực, min, max, phân vị 1/50/99, tỉ lệ 0, số Hash khác 0, mô tả của tác giả |
| `tamhv14_cross_arch.csv` | cột số có ở ≥ 2 kiến trúc: min / trung vị / max đặt cạnh nhau |
| `tamhv14_distribution.csv` | phân bố theo nhóm nhãn (Benign, Mirai, mã độc khác, Unknown) |
| `tamhv14_truncated_23.csv` | lát cắt 23 cột bị cắt cụt tên: giá trị {0, 1}, 28 dòng / 28 Hash, 100% ở dòng cuối bản ghi |
| `tamhv14_sparse_columns.csv` | cột chỉ khác 0 ở 1–70 Hash (328 cặp); 23 cột cắt cụt 100% ở dòng cuối, 304 cột còn lại 11,2% |
| `tamhv14_summary.json` | số cột theo nguồn × kiến trúc |

---

## PL G. Chuẩn hóa tên cột lời gọi hệ thống

Script: `docs/review/scripts/tamhv14_rename_table.py`. Đọc lại đúng các hàm của `features.py` (`truncated_calls`,
`semantic_name`, `_ALIASES`, `_sem_groups`).

```bash
python docs/review/scripts/tamhv14_rename_table.py
```

| Tệp (`docs/review/tamhv14_rename/`) | Nội dung |
|---|---|
| `tamhv14_names.csv` | 181 tên gốc: kiến trúc, xử lý (bỏ / giữ / đổi), quy tắc áp dụng, tên chung, căn cứ |
| `tamhv14_per_arch.csv` | theo kiến trúc: gốc → bỏ 23 cột → sau chuẩn hóa |
| `tamhv14_merged_within_arch.csv` | 32 nhóm trong cùng kiến trúc, số Hash dùng ≥ 2 biến thể |
| `tamhv14_rename_diff.txt` | dạng diff: `-` tên gốc, `+` tên chung |
| `tamhv14_sources.csv` | nguồn căn cứ (man-pages, glibc) và câu trích |
| `tamhv14_summary.json` | 181 → 158 → 133; 92 tên có ở cả 4 kiến trúc |

---

## PL H. Họ dưới 10 mẫu

Script: `docs/review/scripts/tamhv14_rare_families.py`. Học thêm vài mô hình LightGBM cùng cấu hình benchmark để đo;
không đổi pipeline.

```bash
python docs/review/scripts/tamhv14_rare_families.py
```

| Tệp (`docs/review/tamhv14_rare_families/`) | Nội dung |
|---|---|
| `tamhv14_label_counts.csv` | số Hash theo nhãn: 20.274 → 17.023 → train / val / test |
| `tamhv14_rare_hash.csv` | 6 Hash họ hiếm: dự đoán của mô hình family, binary, bộ trực tuyến |
| `tamhv14_rare_class.csv`, `tamhv14_rare_class_changed.csv` | thử gộp thành lớp "Hiếm": macro-F1, Hash đổi dự đoán |
| `tamhv14_online_checks.csv` | 6 Hash qua `bo100_nosar`: r nhỏ nhất, có báo động không |
| `tamhv14_summary.json` | độ nhạy theo ngưỡng 4–47 |

---

## PL I. Hợp cột của bốn kiến trúc

Script: `docs/review/scripts/tamhv14_crossarch_consistency.py` (cần `outputs/cache/feature_meta.json` và PL F chạy
trước), `docs/review/scripts/tamhv14_sar_probe.py` (cần `outputs/cache`).

```bash
python docs/review/scripts/tamhv14_crossarch_consistency.py
```

```bash
python docs/review/scripts/tamhv14_sar_probe.py
```

| Tệp | Nội dung |
|---|---|
| `tamhv14_crossarch/tamhv14_sets.csv` | \|C_a^s\| từng kiến trúc, hợp \|U^s\|, giao \|I^s\| cho 3 nguồn |
| `tamhv14_crossarch/tamhv14_sar_identity.csv` | cột sar theo chỉ số: cùng chỉ số có cùng thiết bị giữa các kiến trúc không |
| `tamhv14_crossarch/tamhv14_sar_columns.csv` | mỗi cột sar: vô hướng / chỉ số khớp / chỉ số lệch / định danh |
| `tamhv14_crossarch/tamhv14_domain_cross.csv` | khoảng [p01, p99] giữa hai kiến trúc có giao nhau không |
| `tamhv14_crossarch/tamhv14_model_usage.csv` | đặc trưng sar trong K\* và trong 50 SHAP cao nhất thuộc loại nào |
| `tamhv14_sar_probe/tamhv14_probe.csv` | đầu dò kiến trúc / Mirai / tháng theo từng tập cột sar |

---

## PL J. Phát hiện trực tuyến: mô hình theo mốc, p, r, α

Script: `docs/review/scripts/tamhv14_online.py`. Nạp bundle đã lưu, tính lại p cho mọi lần chấm của tập kiểm định
bằng đúng mã máy biên; không huấn luyện lại. Khoảng 1 phút.

```bash
python docs/review/scripts/tamhv14_online.py
```

| Tệp (`docs/review/tamhv14_online/`) | Nội dung |
|---|---|
| `tamhv14_models.csv` | 16 mô hình: nguồn, mốc, n, t_h, α |
| `tamhv14_val_cells.csv` | mỗi (Hash, mô hình): p, b, r |
| `tamhv14_val_runs.csv` | mỗi Hash: r_min, báo động |
| `tamhv14_alpha_steps.csv` | tính α theo 3 bước: k = ⌊0,01 × 1.491⌋ = 14, α ngay dưới r_min thứ 15 = 2/1.492 |
| `tamhv14_alpha_by_target.csv` | τ = 1%, 2%, 5%: báo nhầm, phát hiện |
| `tamhv14_example_groups.csv` | bảng minh họa (pcap-20, strace-2) |
| `tamhv14_variants.csv` | các biến thể main / bo100 / main_nosar / bo100_nosar |
| `tamhv14_summary.json` | 10 / 1.491 báo nhầm, 1.076 / 1.179 phát hiện; r ≤ α ⇔ p > t_h đúng trên 35.117 / 35.117 lần chấm |

Mã gốc: `src/realtime/stream_policy.py` (`SKIP_ROWS` dòng 42, `Tail` dòng 87, `pi_loo` dòng 100, `alpha_for_rate`
dòng 148); thí nghiệm tạo bundle: `src/offline/exp_shortcut.py`.

---

## PL K. Kết quả trực tuyến

Script: `docs/review/scripts/tamhv14_online_results.py`. Đọc tệp gốc của lần chạy thật 03/11 và các đợt phát lại.
Khoảng 1 phút.

```bash
python docs/review/scripts/tamhv14_online_results.py
```

Dữ liệu vào: `outputs/results/sandbox/20261103/live/` (log máy biên `live_20261103_111349.jsonl`, 80 luồng
`*.edge.ndjson.gz`), `outputs/results/sandbox/20261103/runs.csv`, `outputs/results/hash_list.csv`,
`outputs/results/realtime/sandbox_live_{20261029,20261102,20261103}_runs.csv`.

| Tệp (`docs/review/tamhv14_online_results/`) | Nội dung |
|---|---|
| `tamhv14_live_runs.csv` | 80 lượt chạy thật: kiến trúc, loại, họ, báo động, thời điểm báo đầu tiên |
| `tamhv14_live_summary.json` | báo nhầm 10/40, phát hiện 36/37, trung vị 4,84 s, độ trễ xử lý 1,32 / 6,09 ms |
| `tamhv14_collect_runs.csv`, `tamhv14_collect_summary.json` | thời điểm sự kiện đầu tiên của từng nguồn; 80/80 verified, 0 hụt số thứ tự |
| `tamhv14_replay.csv` | phát lại 29/10, 02/11, 03/11 |
| `tamhv14_summary.json` | các số của Bảng 3.5, 3.6 |

Các tệp phát lại sinh bằng:

```bash
python src/realtime/exp_sandbox_live.py --batch outputs/results/sandbox/20261103/runs --model-dir outputs/models/shortcut/bo100_nosar
```

Đợt 07/12 chưa có trong repo; khi có, thêm vào danh sách đợt phát lại của script và chạy lại. (23/12: dữ liệu đã lên repo ở `emu/sandbox/experiments/set400_20261207/`, số trong báo cáo lấy từ `detail.md` của đợt; script này chưa thêm đợt 07/12.)

---

## PL L. Định dạng luồng sự kiện NDJSON

Định nghĩa: `emu/sandbox/cli/edge_ndjson.py` (đầu tệp). Mỗi sự kiện một dòng JSON, có `v`, `type`, `chip`, `slot`,
`run_id`, `t_host` (giờ Ubuntu).

| `type` | Trường riêng |
|---|---|
| `run_start` | `sha256`, `run_kind`, `cfg`, `t_exec_host` = mốc 0 của thời gian phát hiện |
| `strace` | `seq`, `line` (nguyên văn `strace -f -tt -T -y -yy`), `t_guest` |
| `sar` | `seq`, `t_guest`, `row` (1 bản ghi đã giải mã, đúng tên cột của bộ dữ liệu) |
| `pcap_window` | `seq`, `row` (39 đặc trưng của cửa sổ 10 gói), `t_pkt_last` |
| `heartbeat` | số sự kiện đã phát, `dropped` |
| `run_end` | `reason`, tổng số, `verified` |

Thời gian phát hiện tính bằng `t_host − t_exec_host`, không dùng giờ máy IoT (đồng hồ máy giả lập trôi −3 … +14 s
trong một lượt khi chạy nhiều máy cùng lúc).
