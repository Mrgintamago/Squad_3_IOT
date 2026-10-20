# Đồ án phân loại mã độc IoT — CIC-YNU-IoTMal 2026

Pipeline: 4 mô hình (Random Forest, XGBoost, LightGBM, LSTM) → chọn mô hình
tốt nhất → test riêng với tấn công Mirai → đánh giá.

## Cấu trúc project

```
.
├── src/                        # Toàn bộ code (.py)
│   ├── config.py               # Cấu hình trung tâm - đường dẫn tự tính, KHÔNG cần sửa tay
│   ├── data_loader.py          # Đọc + tiền xử lý + gộp dữ liệu
│   ├── preprocess.py           # Chia theo Hash (split.json), fit_transform/transform (contract), SMOTE
│   ├── test_preprocess.py      # Kiểm tra: không rò rỉ test, không Hash nào ở cả train lẫn test
│   ├── models.py               # Siêu tham số RF/XGBoost/LightGBM + chọn mô hình tốt nhất
│   ├── evaluate.py             # Bộ chỉ số đánh giá (Accuracy, F1, Kappa, MCC...)
│   ├── train_tree_models.py    # Huấn luyện Random Forest + XGBoost + LightGBM
│   ├── train_lstm.py           # Huấn luyện LSTM
│   ├── select_and_test_attack.py  # Chọn mô hình tốt nhất + test riêng Mirai
│   ├── shap_explain.py         # Giải thích mô hình bằng SHAP
│   ├── inspect_columns.py      # Công cụ kiểm tra nhanh cấu trúc file .parquet
│   └── dataset_viewer.py       # Giao diện xem dataset (Streamlit, chạy local)
│
├── dataset/                    # Dữ liệu gốc (.parquet) - đã có sẵn trong repo
│   ├── arm/                    # tên thư mục chữ thường
│   │   ├── sar.parquet
│   │   ├── strace.parquet
│   │   └── pcap.parquet
│   ├── mips/...
│   ├── mipsel/...
│   └── x86/...
│
├── outputs/                    # TỰ ĐỘNG được tạo ra khi chạy code, không cần tạo tay
│   ├── models/                 # .joblib, .keras
│   ├── results/                # .csv, .parquet (bảng kết quả, cache, tập test)
│   └── figures/                # .png (biểu đồ SHAP...)
│
├── .gitignore
└── README.md
```

## Cài đặt

```bash
cd src
pip install -r requirements.txt
```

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

# 1. (Tùy chọn) Kiểm tra nhanh cấu trúc file đã tải
python inspect_columns.py ../dataset/mips/sar.parquet
python inspect_columns.py ../dataset/mips/strace.parquet --strace

# 1b. Kiểm tra tiền xử lý không rò rỉ dữ liệu test (in "OK")
python test_preprocess.py

# 2. Đọc + tổng hợp dữ liệu (tất cả kiến trúc trong ARCHITECTURES)
python data_loader.py

# 3. Huấn luyện Random Forest + XGBoost + LightGBM
python train_tree_models.py

# 4. Huấn luyện LSTM
python train_lstm.py

# 5. Chọn mô hình tốt nhất + test riêng Mirai
python select_and_test_attack.py

# 6. (Tùy chọn) Giải thích bằng SHAP
python shap_explain.py
```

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
| `outputs/results/` | `tabular_raw_ALL4ARCH.parquet` (cache, chưa điền NaN), `split.json` (Hash train/test dùng chung), `tree_models_comparison.csv`, `X_test_tabular.parquet`, `y_test_tabular.parquet` |
| `outputs/models/` | `rf_cw_model.joblib`, `xgboost_cw_model.joblib`, `lightgbm_cw_model.joblib`, `rf_sm_model.joblib`, `xgboost_sm_model.joblib`, `lightgbm_sm_model.joblib`, `lstm_model.keras`, `label_encoder.joblib`, `feature_contract.json` (thứ tự cột + giá trị điền NaN + nhãn, cho chương trình C) |
| `outputs/figures/` | `shap_summary_*.png` |

## Lưu ý khi viết báo cáo

- Dùng **F1-macro và MCC** làm tiêu chí chính khi so sánh/chọn mô hình
  (không chỉ Accuracy) vì dữ liệu mất cân bằng nặng.
- Khi test riêng lớp Mirai, **Recall / False Negative Rate** là chỉ số quan
  trọng nhất.
- So sánh kết quả với Table 8 trong bài báo gốc
  (Dadkhah et al., *Information Systems* 140, 2026, DOI: 10.1016/j.is.2026.102722).
