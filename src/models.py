"""
Nơi DUY NHẤT khai báo siêu tham số mô hình cây và cách chọn mô hình tốt nhất.
train_tree_models.py, cross_architecture_test.py (và export sang C sau này)
cùng gọi build_* ở đây, để mọi kết quả ứng với cùng 1 bộ siêu tham số.
"""

import pandas as pd
from sklearn.ensemble import RandomForestClassifier
from xgboost import XGBClassifier
from lightgbm import LGBMClassifier

import config as cfg


def build_random_forest(class_weight=None):
    return RandomForestClassifier(
        n_estimators=300,
        max_depth=None,
        class_weight=class_weight,
        random_state=cfg.RANDOM_STATE,
        n_jobs=-1,
    )


def build_xgboost():
    """
    LƯU Ý: scale_pos_weight của XGBoost chỉ có tác dụng với bài toán NHỊ
    PHÂN (objective binary:logistic) - KHÔNG có tác dụng với bài toán đa
    lớp (multi:softprob) mà đồ án đang giải quyết (nhiều họ mã độc). Vì vậy,
    với XGBoost đa lớp, việc xử lý mất cân bằng lớp theo chiến lược Class
    Weighting được thực hiện bằng cách tính trọng số CHO TỪNG MẪU qua
    compute_sample_weight(class_weight='balanced', y=y_train) rồi truyền
    vào qua tham số sample_weight khi gọi .fit() - xem run_cw_strategy().
    """
    return XGBClassifier(
        n_estimators=300, learning_rate=0.1, max_depth=8,
        random_state=cfg.RANDOM_STATE, n_jobs=-1,
        eval_metric="mlogloss",
    )


def build_lightgbm(class_weight_balanced=False):
    """
    Khác với XGBoost, LightGBM hỗ trợ class_weight='balanced' TRỰC TIẾP
    cho bài toán đa lớp, không cần sample_weight thủ công.
    """
    return LGBMClassifier(
        n_estimators=300, learning_rate=0.1, max_depth=8,
        class_weight="balanced" if class_weight_balanced else None,
        random_state=cfg.RANDOM_STATE, n_jobs=-1, verbose=-1,
    )


def select_best_model(comparison_csv_path: str, metric: str = "f1_macro",
                      candidates=None) -> str:
    """
    Chọn dòng có metric cao nhất trong bảng so sánh.
    candidates: chỉ xét các tên này (VD cfg.TREE_MODEL_FILES để luôn lấy mô
    hình cây tốt nhất cho SHAP). None = xét mọi mô hình.
    """
    df = pd.read_csv(comparison_csv_path)
    if candidates is not None:
        df = df[df["model"].isin(list(candidates))]
        if df.empty:
            raise ValueError(f"Không có mô hình nào trong {list(candidates)} ở {comparison_csv_path}")
    # Các dòng chấm trên tập test khác nhau thì F1 không so được với nhau
    if "split_id" not in df.columns or df["split_id"].nunique(dropna=False) > 1:
        print(f"[select_best_model] CẢNH BÁO: các mô hình KHÔNG cùng split_id "
              f"(chấm trên tập test khác nhau) - chạy lại train_tree_models.py rồi "
              f"train_lstm.py để cùng dùng {cfg.SPLIT_PATH}")
    best_row = df.loc[df[metric].idxmax()]
    print(f"\n=== MÔ HÌNH ĐƯỢC ĐỀ XUẤT ===")
    print(f"Tiêu chí lựa chọn: {metric} cao nhất")
    print(best_row.to_string())
    return best_row["model"]
