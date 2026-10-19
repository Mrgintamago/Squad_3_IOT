"""
Bước "đề xuất mô hình test" + "test với 1 loại tấn công" theo yêu cầu đồ án.

Chạy SAU KHI đã có kết quả từ train_tree_models.py và train_lstm.py (cả 2
script đều ghi kết quả vào chung file outputs/tree_models_comparison.csv).

Script này:
  1. Đọc bảng so sánh kết quả cả 7 biến thể (3 mô hình cây x 2 chiến lược + LSTM).
  2. Chọn mô hình tốt nhất theo F1-macro (khuyến nghị hơn Accuracy vì
     dữ liệu mất cân bằng nặng).
  3. Tự động load đúng mô hình đó (xử lý cả trường hợp là mô hình cây
     .joblib lẫn trường hợp là LSTM .keras - hai loại có định dạng dữ
     liệu test khác nhau).
  4. Đánh giá riêng mô hình đó trên lớp tấn công mục tiêu (Mirai).
"""

import joblib
import numpy as np
import pandas as pd

import config as cfg
from evaluate import evaluate_target_attack, print_full_report

# Ánh xạ tên biến thể (ghi trong bảng so sánh) -> tên file .joblib tương ứng
# (phải khớp CHÍNH XÁC với tên file train_tree_models.py đã lưu)
TREE_MODEL_FILES = {
    "RandomForest_CW": "rf_cw_model.joblib",
    "XGBoost_CW": "xgboost_cw_model.joblib",
    "LightGBM_CW": "lightgbm_cw_model.joblib",
    "RandomForest_SM": "rf_sm_model.joblib",
    "XGBoost_SM": "xgboost_sm_model.joblib",
    "LightGBM_SM": "lightgbm_sm_model.joblib",
}
LSTM_MODEL_NAME = "LSTM_call_window_sequence"


def select_best_model(comparison_csv_path: str, metric: str = "f1_macro") -> str:
    df = pd.read_csv(comparison_csv_path)
    best_row = df.loc[df[metric].idxmax()]
    print(f"\n=== MÔ HÌNH ĐƯỢC ĐỀ XUẤT ĐỂ TEST ===")
    print(f"Tiêu chí lựa chọn: {metric} cao nhất")
    print(best_row.to_string())
    return best_row["model"]


def test_tree_model(model_name: str):
    """Load lại 1 mô hình cây (.joblib) + X_test/y_test dạng bảng đã lưu sẵn,
    chạy đánh giá riêng lớp Mirai."""
    model_path = f"{cfg.MODELS_DIR}/{TREE_MODEL_FILES[model_name]}"
    model = joblib.load(model_path)
    le = joblib.load(f"{cfg.MODELS_DIR}/label_encoder.joblib")

    X_test = pd.read_parquet(f"{cfg.RESULTS_DIR}/X_test_tabular.parquet")
    y_test = pd.read_parquet(f"{cfg.RESULTS_DIR}/y_test_tabular.parquet")["y_test"].to_numpy()

    y_pred = model.predict(X_test)
    print_full_report(y_test, y_pred, le, model_name)
    return evaluate_target_attack(y_test, y_pred, le, cfg.TARGET_ATTACK, model_name)


def test_lstm_model():
    """
    LSTM dùng định dạng dữ liệu test HOÀN TOÀN KHÁC (chuỗi thời gian, không
    phải bảng đặc trưng) - vì vậy không thể tái sử dụng X_test_tabular.parquet.
    Cách đơn giản nhất là chạy lại toàn bộ train_lstm.py (đã tự in kết quả
    test Mirai ở cuối script đó). Hàm này chỉ nhắc người dùng làm việc đó,
    tránh phải viết trùng lặp toàn bộ pipeline xây dựng chuỗi/scaler/model.
    """
    print("\n=== MÔ HÌNH ĐƯỢC CHỌN LÀ LSTM ===")
    print("LSTM dùng định dạng dữ liệu test khác hẳn 3 mô hình cây (chuỗi thời gian, "
          "không phải bảng đặc trưng đã tổng hợp), nên không thể tái sử dụng trực tiếp "
          "X_test_tabular.parquet đã lưu.")
    print("Kết quả test riêng lớp Mirai của LSTM đã được in ra và lưu sẵn ngay khi "
          "chạy 'python train_lstm.py' (xem lại log của bước đó, mục "
          "'Đánh giá riêng lớp Mirai - LSTM_call_window_sequence').")
    print("Nếu cần chạy lại để lấy số liệu mới, chạy lại: python train_lstm.py")


if __name__ == "__main__":
    best_model_name = select_best_model(
        f"{cfg.RESULTS_DIR}/tree_models_comparison.csv", metric="f1_macro"
    )

    if best_model_name == LSTM_MODEL_NAME:
        test_lstm_model()
    elif best_model_name in TREE_MODEL_FILES:
        test_tree_model(best_model_name)
    else:
        print(f"[select_and_test_attack] CẢNH BÁO: không nhận diện được mô hình "
              f"'{best_model_name}' trong danh sách đã biết. Kiểm tra lại tên "
              f"biến thể trong tree_models_comparison.csv.")
