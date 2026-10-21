# Plan: phát hiện Mirai thời gian thực bằng Python trên thiết bị biên OpenWrt giả lập - Draft

Spec: `spec.md` (approved 2026-10-20)

2026-10-20 · Trạng thái: **đã duyệt 2026-10-20 (tạm thời)**, chưa build.

## Hiện trạng repo (đọc từ code, chưa chạy lại)

- `src/preprocess.py` đã có `split_by_hash`, `fit_transform` (trả contract dạng dict), `transform`, `save_split`; có
  `src/test_preprocess.py`. `train_tree_models.py` ghi contract của mô hình đầy đủ ra `feature_contract.json`
  (`config.FEATURE_CONTRACT_PATH`) và ghi `split.json`.
- `models.py` có `build_*` và `select_best_model`, cảnh báo khi bảng so sánh có nhiều `split_id`.
- `evaluate.py` đã tính MCC và in báo cáo theo từng lớp.
- `dataset/<arch>/pcap.parquet`: 39 cột đặc trưng mạng + `Hash`, `MalwareFamily`, `Arch`; không có cột thời gian.
- `emu/`: thiết bị biên ARM chạy được Python của OpenWrt (đã chạy thử với mô hình thử).

## Files changed

| File | Change | Yêu cầu |
|---|---|---|
| `src/config.py` | Thêm đường dẫn: thư mục mô hình xuất ra (`EXPORT_DIR`), `EDGE_CONTRACT_PATH`, log demo (`DEMO_LOG_DIR` = `outputs/results/demo/`) | chung |
| `src/preprocess.py` | Thêm `save_contract` / `load_contract` dùng chung (hiện việc ghi nằm trong `train_tree_models.py`) | R1, R9 |
| `src/select_features.py` (mới) | Top-K đặc trưng chỉ trên train, bảng F1 theo K | R2 |
| `src/evaluate.py` | Thêm `--compare` (bảng RF/XGBoost/LightGBM/LSTM cùng `split_id`) và `--compare-pcap-full` | R3, R6, R8 |
| `src/shap_explain.py` | Vẽ SHAP toàn cục cho từng kiến trúc | R5 |
| `src/train_window.py` (mới) | Mô hình Mirai so với lành tính, chấm theo cửa sổ, **chỉ đặc trưng pcap**, cùng `split.json`; chọn (k, m, τ) trên validation; ghi `edge_contract.json` (cột pcap, giá trị điền, nhãn, k, m, τ) | R7, R14, R15 |
| `src/export_model.py` (mới) | Xuất LightGBM sang `model.py` bằng `m2cgen.export_to_python`; `--check` so khớp trên máy chủ; ghi SHA-256 của `model.py` vào `edge_contract.json` | R9, R16 |
| `edge/detector.py` (mới) | Chạy trong máy ảo: mở cổng 9000 sau khi nạp mô hình, đọc khung, kiểm CRC và độ dài, chấm, luật k trong m theo (`sample_id`, `window_idx`), trả kết quả; khung chào có `load_ms`, `rss_peak_kb`, `rejected_total`; in sự kiện ra console bằng `json` + `print` (không ghi file trong máy ảo). Chỉ thư viện chuẩn, chạy được trên Python 3.6 | R7, R11, R16, R17 |
| `edge/frame.py` (mới) | Mã hóa/giải mã khung (`struct` `<IHHQII` + float32), dùng chung cho `detector.py` và feeder | R7 |
| `edge/check_parity.py` (mới) | Chạy trong máy ảo: chấm tập mẫu bằng `model.py`, so với kết quả LightGBM ghi sẵn | R9 |
| `src/replay_feeder.py` (mới) | Đọc cửa sổ pcap của tập test theo thứ tự, gửi qua TCP, nhận kết quả, gửi lại khi hết thời gian chờ; ghi `windows.csv` và `run_meta.json` vào `outputs/results/demo/<run_id>/`; `--speed 1,10`; `--report` tính p50/p95/p99 của thời gian xử lý và thời gian chờ, Mirai recall, TTD, FPR, ghi thêm một dòng vào `outputs/results/demo_summary.csv` | R7, R11–R16 |
| `src/explain_alert.py` (mới) | SHAP cho từng cảnh báo bằng mô hình LightGBM gốc trên máy chủ; LIME cho ít nhất 3 ca nhầm; ghi độ trễ giải thích; in luật `iptables` cho cảnh báo độ tin cậy cao (không áp dụng) | R4, R10 |
| `emu/edge_openwrt/run_vm.sh` (đã có) | `prepare-edge`, `up`, `push`, `restart`, `ssh`, `down`: chép code vào máy ảo đang chạy qua SSH, tự chạy `detector.py` khi bật, console ghi ra máy chủ | R7, R16 |
| `emu/edge_openwrt/fuzz_frames.py` (mới) | Đọc `rejected_total` từ khung chào, gửi 1.000 khung sai tới cổng 9000, kết nối lại và kiểm `rejected_total` tăng đúng 1.000 | R17 |
| `tests/test_frame.py` (mới) | Mã hóa rồi giải mã khung, khung sai bị từ chối | R7, R17 |
| `tests/test_dedupe.py` (mới) | Gửi trùng (`sample_id`, `window_idx`) không làm luật k trong m đếm hai lần | R7 |
| `src/requirements.txt` | Thêm `m2cgen`, `lime`; ghim phiên bản các gói | Security |
| `src/WALKTHROUGH.md`, `emu/edge_openwrt/README.md` | Thêm lệnh chạy demo | chung |

## Order of work

| Bước | Việc | Xong khi |
|---|---|---|
| 0 | **Kiểm dữ liệu và rủi ro trước khi build.** (a) Thứ tự dòng pcap trong mỗi Hash có theo thời gian không (pcap không có cột thời gian; tham khảo `IAT`, `Rate` và mô tả dataset). (b) Tốc độ cửa sổ đến (Bước 0 của spec). (c) Train nhanh mô hình chỉ pcap cho Mirai so với lành tính, đo F1 và Mirai recall | Có 3 con số ghi vào `docs/JOURNAL.md`. Nếu Mirai recall quá thấp hoặc thứ tự dòng không theo thời gian thì dừng lại để quyết định lại |
| 1 | Chạy `src/test_preprocess.py` và một lần `train_tree_models.py` để xác nhận R1, R3 hiện tại | Test xanh; bảng so sánh có một `split_id` |
| 2 | `save_contract` / `load_contract` trong `preprocess.py`, `train_tree_models.py` gọi lại hàm này | `feature_contract.json` ghi ra giống trước; test đọc lại khớp |
| 3 | `select_features.py`, `evaluate.py --compare`, SHAP theo kiến trúc | R2, R3, R5, R6 đạt |
| 4 | `train_window.py` (chỉ pcap), chọn (k, m, τ) trên validation; `evaluate.py --compare-pcap-full` | R8, R14, R15 có số liệu trên máy chủ |
| 5 | `export_model.py --check` trên máy chủ | R9 đạt trên máy chủ |
| 6 | `edge/frame.py`, `edge/detector.py`, `tests/test_frame.py`, `tests/test_dedupe.py`; chạy `detector.py` trên máy chủ trước | Test xanh; kiểm cú pháp Python 3.6 cho `edge/` |
| 7 | `replay_feeder.py`; chạy với `detector.py` trên máy chủ, rồi trong máy ảo ARM (`run_vm.sh ARM prepare-edge`, `up`, `push`, `restart`) | R7, R11–R13, R16 có số đo, ghi "số đo trên giả lập" |
| 8 | `explain_alert.py` (SHAP, LIME, luật `iptables` in ra) | R4, R10 đạt |
| 9 | `emu/edge_openwrt/fuzz_frames.py` | R17 đạt |
| 10 | Cập nhật `WALKTHROUGH.md`, `README.md` mục 6, báo cáo tổng hợp, `REVIEW.md` | Tài liệu khớp code |

Mỗi bước một commit. Bước 0 là điểm dừng: chưa có số của bước 0 thì không làm bước 4 trở đi.

## Tests that prove it

| Requirement | Check | Command |
|---|---|---|
| R1 | Không Hash nào ở cả train lẫn test; tham số tiền xử lý chỉ từ train; contract đọc lại khớp | `cd src && python test_preprocess.py` |
| R2 | Bảng F1 theo K, chọn đặc trưng chỉ dùng train | `python src/select_features.py --k 20,50,100,200,all` |
| R3 | Mọi dòng bảng so sánh cùng `split_id` và `n_test` | `python src/evaluate.py --compare` |
| R4 | Mỗi cảnh báo có top đặc trưng SHAP; LIME cho ít nhất 3 ca nhầm; có độ trễ giải thích | `python src/explain_alert.py --log outputs/results/demo/<run_id>/windows.csv` |
| R5 | Biểu đồ SHAP cho ARM, MIPS, MIPSEL, x86 | `python src/shap_explain.py --per-arch` |
| R6 | Acc/P/R/F1 theo lớp, macro-F1, MCC, ma trận nhầm lẫn | `python src/evaluate.py` |
| R7 | Log cảnh báo từ `detector.py` trong máy ảo ARM; khung gửi trùng không đếm hai lần | `pytest tests/test_frame.py tests/test_dedupe.py`; `python src/replay_feeder.py --host 127.0.0.1 --port 9000` |
| R8 | Bảng F1, Mirai recall của mô hình chỉ pcap và mô hình đầy đủ | `python src/evaluate.py --compare-pcap-full` |
| R9 | 100% nhãn trùng, chênh xác suất ≤ 1e-6, trên máy chủ và trong máy ảo | `python src/export_model.py --check`; trong máy ảo: `python3 /root/check_parity.py` |
| R10 | In luật `iptables` cho cảnh báo độ tin cậy cao, không áp dụng thật | `python src/explain_alert.py --log outputs/results/demo/<run_id>/windows.csv --respond` |
| R11 | p99 `service_us` dưới ngưỡng Bước 0 | `python src/replay_feeder.py --speed 1` |
| R12 | Tải ×1 dưới 60–70% capacity đo được | `python src/replay_feeder.py --speed 1,10` |
| R13 | Báo cáo p50/p95/p99, tách thời gian chờ và thời gian xử lý | Đọc bảng do `replay_feeder.py` in ra |
| R14 | Mirai recall, TTD trung vị và p90 trên các mẫu Mirai | `python src/replay_feeder.py --report` |
| R15 | FPR trên mẫu lành tính ≤ 1% | `python src/replay_feeder.py --report` |
| R16 | Số đặc trưng, KB `model.py`, thời gian nạp, RAM đỉnh trong máy ảo, F1 | `run_meta.json`: khung chào lúc đầu và lúc cuối (`load_ms`, `rss_peak_kb`) |
| R17 | Sau 1.000 khung sai vẫn kết nối được, `rejected_total` tăng đúng 1.000 | `python emu/edge_openwrt/fuzz_frames.py --count 1000` |

Một kiểm tra không chạy được thì ghi `blocked` kèm lý do; yêu cầu đó báo là chưa kiểm chứng.

## Rollback

- Mỗi bước là một commit riêng; quay lại bằng `git revert <commit>`.
- File trong `outputs/` sinh lại được từ code (`train_tree_models.py`, `train_window.py`, `export_model.py`).
- Máy ảo: `bash emu/edge_openwrt/run_vm.sh ARM prepare-edge` tạo lại bản sao ổ đĩa từ image gốc chỉ đọc.
- Bước 2 chạm vào `preprocess.py` và `train_tree_models.py`: nếu số liệu F1/MCC đổi, ghi số trước và sau vào
  `docs/JOURNAL.md` trước khi commit.

## Điểm lệch so với spec đã xử lý

- Log và số đo ghi ở máy chủ (`outputs/results/demo/`), lấy RAM đỉnh, thời gian nạp và số khung từ chối qua khung
  chào thay vì đọc file trong máy ảo; Linux và Windows (WSL2) làm giống nhau (đã đồng ý 2026-10-20, đã sửa trong spec).

- R8 so sánh ở mức mẫu (Hash), TTD chỉ cho mô hình chỉ pcap, vì `strace.parquet` không có cột thời gian (đã đồng ý
  2026-10-20, đã sửa trong spec).
