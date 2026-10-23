# Đồ án phân loại mã độc IoT — CIC-YNU-IoTMal 2026

Pipeline: 4 mô hình (Random Forest, XGBoost, LightGBM, LSTM) → chọn mô hình
tốt nhất → test riêng với tấn công Mirai → giải thích bằng SHAP → kiểm thử
chéo kiến trúc.

## Cấu trúc project

```
.
├── src/                        # Toàn bộ code (.py)
│   ├── WALKTHROUGH.md          # File này
│   ├── requirements.txt        # Thư viện Python cần cài
│   ├── config.py               # Cấu hình trung tâm - đường dẫn tự tính, KHÔNG cần sửa tay
│   ├── data_loader.py          # Đọc + tổng hợp theo Hash + gộp dữ liệu
│   ├── preprocess.py           # Chia theo Hash (split.json), fit_transform/transform (contract), SMOTE
│   ├── test_preprocess.py      # Kiểm tra: không rò rỉ test, không Hash nào ở cả train lẫn test
│   ├── models.py               # Siêu tham số RF/XGBoost/LightGBM + chọn mô hình tốt nhất
│   ├── evaluate.py             # Bộ chỉ số đánh giá (Accuracy, F1, Kappa, MCC...)
│   ├── train_tree_models.py    # Huấn luyện Random Forest + XGBoost + LightGBM
│   ├── train_lstm.py           # Huấn luyện LSTM
│   ├── select_and_test_attack.py  # Chọn mô hình tốt nhất + test riêng Mirai
│   ├── shap_explain.py         # Giải thích mô hình cây tốt nhất bằng SHAP
│   ├── feature_importance_analysis.py  # So sánh importance có sẵn với permutation importance
│   ├── visualize_results.py    # Vẽ biểu đồ so sánh mô hình
│   ├── export_feature.py       # Xuất danh sách đặc trưng ra feature_list.txt
│   ├── cross_architecture_test.py  # Train 3 kiến trúc, test kiến trúc thứ 4
│   ├── inspect_columns.py      # Công cụ kiểm tra nhanh cấu trúc file .parquet
│   ├── dataset_viewer.py       # Giao diện xem dataset (Streamlit, chạy local)
│   ├── run_offline.py          # Chạy pipeline offline (không cần máy ảo)
│   └── offline/                # Pipeline offline: features, splits, zoo, metrics, exp_*.py
│
├── dataset/                    # Dữ liệu gốc (.parquet) - đã có sẵn trong repo
│   ├── arm/                    # tên thư mục chữ thường
│   │   ├── sar.parquet
│   │   ├── strace.parquet
│   │   └── pcap.parquet
│   ├── mips/...
│   ├── mipsel/...
│   └── x86/...
├── description.xlsx            # Mô tả cột chính thức của dataset - có sẵn trong repo
│
├── outputs/                    # Thư mục con tự tạo khi chạy code
│   ├── models/                 # .joblib, .keras - KHÔNG có trên git
│   ├── results/                # .csv, .parquet, .txt, .md - có trên git
│   └── figures/                # .png - có trên git
│
├── emu/                        # Giả lập: image QEMU của CIC (cic_images/), sandbox/ (4 máy IoT giống CIC), edge_openwrt/ (thiết bị biên demo) - xem emu/README.md
├── docs/                       # research_notes/, 200lab/, WORKLOG.md, JOURNAL.md
├── reports/                    # Báo cáo chính thức
├── CONTRIBUTING.md             # Quy trình làm việc chung
└── README.md                   # Tổng quan dự án
```

## Cài đặt

Làm theo mục 1 của `CONTRIBUTING.md` (tạo venv rồi `pip install -r src/requirements.txt`).

Yêu cầu **Python 3.10–3.13** (TensorFlow chưa hỗ trợ 3.14).

## Đặt dữ liệu vào đúng chỗ

Dataset đã có sẵn trong repo (`dataset/<tên_kiến_trúc_chữ_thường>/`), mỗi
kiến trúc gồm 3 file `sar.parquet`, `strace.parquet`, `pcap.parquet`. Clone
về là chạy được, không cần tải thêm.

Nếu chỉ muốn chạy thử với 1 kiến trúc trước, sửa trong `src/config.py`:
```python
ARCHITECTURES = ["MIPS"]   # thay vì ["ARM", "MIPS", "MIPSEL", "x86"]
```

## Thứ tự chạy (đứng trong thư mục `src/`)

```bash
cd src

# 1. (Tùy chọn) Kiểm tra nhanh cấu trúc file dữ liệu
python inspect_columns.py ../dataset/mips/sar.parquet
python inspect_columns.py ../dataset/mips/strace.parquet --strace

# 1b. Kiểm tra tiền xử lý không rò rỉ dữ liệu test (in "OK")
python test_preprocess.py

# 2. Đọc + tổng hợp dữ liệu (tất cả kiến trúc trong ARCHITECTURES)
#    Có thể bỏ qua: bước 3 tự chạy bước này nếu chưa có cache
python data_loader.py

# 3. Huấn luyện Random Forest + XGBoost + LightGBM (ghi split.json)
python train_tree_models.py

# 4. Huấn luyện LSTM (cần split.json từ bước 3)
python train_lstm.py

# 5. Chọn mô hình tốt nhất + test riêng Mirai
python select_and_test_attack.py

# 6. (Tùy chọn) Giải thích bằng SHAP
python shap_explain.py

# 7. (Tùy chọn) So sánh importance có sẵn với permutation importance
python feature_importance_analysis.py

# 8. (Tùy chọn) Kiểm thử chéo kiến trúc (train 3, test 1, lặp 4 lần)
python cross_architecture_test.py

# 9. (Tùy chọn) Vẽ biểu đồ so sánh (chạy sau bước 8 để có thêm biểu đồ 05)
python visualize_results.py

# 10. (Tùy chọn) Xuất danh sách đặc trưng
python export_feature.py
```

## Pipeline offline đầy đủ (không cần máy ảo)

```bash
# đứng ở thư mục gốc repo
python src/run_offline.py                       # mọi bước (lần đầu dựng bảng đặc trưng ~10-15 phút)
python src/run_offline.py --steps audit early   # chỉ chạy vài bước
cd src && python -m offline.test_offline        # kiểm tra phần nền (in "OK")
```

| Bước | File | Nội dung |
|---|---|---|
| features | `offline/features.py` | Bảng 1 dòng / Hash (DuckDB): cả lần chạy + tiền tố N syscall / T giây / N bản ghi PCAP. Tên syscall gộp giữa kiến trúc, bỏ 23 cột bị cắt. Lưu ở `outputs/cache/` (không đưa lên git) |
| audit | `offline/exp_audit.py` | E0: ngày thu thập, bản ghi trùng, baseline "lối tắt" độ dài, đầu dò kiến trúc / đợt thu thập |
| benchmark | `offline/exp_benchmark.py` | T3/T6: 6 mô hình × 4 bài toán, CI 95%, tách báo nhầm Mirai |
| modality | `offline/exp_modality.py` | E3: từng nguồn / cặp nguồn / cả 3 nguồn |
| crossarch | `offline/exp_crossarch.py` | E4: giữ lại từng kiến trúc, đặc trưng chung, học thêm ít mẫu |
| early | `offline/exp_early.py` | E1: phát hiện sớm nhân quả, thời gian đến khi phát hiện |
| select | `offline/exp_select.py` | T2/E2: chọn đặc trưng không rò rỉ, đường K, độ ổn định, mô hình gọn |
| explain | `offline/exp_explain.py` | T4/T5: SHAP toàn cục / theo họ / từng ca, ổn định giữa kiến trúc |
| response | `offline/exp_response.py` | E5: mô phỏng log → cảnh báo → chặn → cô lập |

Phần nền dùng chung: `offline/data.py` (bài toán, nhóm đặc trưng), `offline/splits.py`
(train/val/test 64/16/20 theo Hash, giữ lại kiến trúc), `offline/zoo.py` (mô hình),
`offline/metrics.py` (chỉ số, CI), `offline/report.py` (ghi kết quả). Kết quả:
`outputs/results/offline/<bước>/`, hình: `outputs/figures/offline/<bước>/`.

## Xem dữ liệu bằng giao diện (chạy local)

```bash
# đứng ở thư mục GỐC repo (để đọc được .streamlit/config.toml)
streamlit run src/dataset_viewer.py
```

Mở <http://localhost:8501>. Trang chỉ nghe trên `localhost`, chỉ đọc file
trong `dataset/`, không ghi gì. Gồm 4 tab: tổng quan file (số Hash, số dòng
theo họ), dữ liệu theo từng Hash (phân trang, ẩn cột toàn 0, mô tả cột từ
`description.xlsx`), diễn biến theo Hash (biểu đồ), so sánh 4 kiến trúc.

Mọi đường dẫn trong `config.py` được tính TỰ ĐỘNG dựa trên vị trí file
`config.py` (qua `__file__`), nên các lệnh trên chạy đúng dù bạn đứng ở
`src/` hay gọi `python src/data_loader.py` từ thư mục gốc.

## Kết quả xuất ra

| Thư mục | Nội dung |
|---|---|
| `outputs/results/` | `tabular_raw_ALL4ARCH.parquet` (cache, chưa điền NaN), `split.json` (Hash train/test dùng chung), `tree_models_comparison.csv`, `X_test_tabular.parquet`, `y_test_tabular.parquet`, `cross_architecture_overall.csv`, `cross_architecture_mirai.csv`, `feature_list.txt`, `phan_tich_shap.md` |
| `outputs/models/` | `rf_cw_model.joblib`, `xgboost_cw_model.joblib`, `lightgbm_cw_model.joblib`, `rf_sm_model.joblib`, `xgboost_sm_model.joblib`, `lightgbm_sm_model.joblib`, `lstm_model.keras`, `lightgbm_cw_holdout_<ARCH>.joblib`, `label_encoder.joblib`, `feature_contract.json` (thứ tự cột + giá trị điền NaN + nhãn, cho chương trình C) |
| `outputs/figures/` | `01_metrics_comparison.png` … `04_heatmap.png`, `05_cross_arch_mirai_fnr.png` (nếu đã chạy bước 8), `importance_comparison.png`, `shap_01_global_importance.png` … `shap_04_dependence_*.png` |

> **Lưu ý:** file đang có trong `outputs/results/` và `outputs/figures/` là
> kết quả của pipeline **cũ** (trước khi sửa rò rỉ dữ liệu và dùng chung
> `split.json`), chưa train lại. Vì vậy repo đang có `tabular_merged_ALL4ARCH.parquet`
> thay vì `tabular_raw_ALL4ARCH.parquet`, chưa có `split.json`, và bảng so
> sánh chưa có cột `split_id`, `n_test`. Chạy lại bước 3–10 để có số liệu đúng.

## Lưu ý khi viết báo cáo

- Mô hình tốt nhất được chọn theo **F1-macro** (`models.select_best_model`),
  không theo Accuracy vì dữ liệu mất cân bằng nặng. MCC và Cohen's Kappa
  được ghi kèm trong bảng so sánh để đối chiếu.
- Khi test riêng lớp Mirai, **Recall / False Negative Rate** là chỉ số quan
  trọng nhất.
- So sánh kết quả với Table 8 trong bài báo gốc
  (Dadkhah et al., *Information Systems* 140, 2026, DOI: 10.1016/j.is.2026.102722).
