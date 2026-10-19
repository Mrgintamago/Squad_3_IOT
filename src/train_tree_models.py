"""
Mô hình 1: Random Forest
Mô hình 2: XGBoost
Mô hình 3: LightGBM

Cả 3 mô hình được huấn luyện TRONG CÙNG 1 LẦN CHẠY (không còn chọn 1 trong
2 qua flag như trước), với cả 2 chiến lược cân bằng lớp: CW (class
weighting) và SM (SMOTE), giống thiết kế thực nghiệm của bài báo gốc
dataset (Table 8) để có thể so sánh trực tiếp.

Mô hình 4 (LSTM) được huấn luyện riêng trong train_lstm.py vì cần định
dạng đầu vào khác (chuỗi thời gian thô, không phải bảng đặc trưng đã
tổng hợp) và dùng TensorFlow/Keras thay vì scikit-learn.
"""

import os
import joblib
import pandas as pd
from sklearn.ensemble import RandomForestClassifier
from sklearn.utils.class_weight import compute_sample_weight
from xgboost import XGBClassifier
from lightgbm import LGBMClassifier

import config as cfg
from data_loader import load_tabular_dataset
from preprocess import (
    prepare_features_labels, train_test_split_stratified,
    get_class_weights, apply_smote,
)
from evaluate import evaluate_model, print_full_report, results_to_dataframe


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
    lớp (multi:softprob) mà đồ án đang giải quyết (5 lớp mã độc). Vì vậy,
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


def run_cw_strategy(X_train, y_train, X_test, y_test, le):
    """Chiến lược CW: class weighting, không SMOTE."""
    results = []
    models = {}

    # --- Random Forest ---
    cw = get_class_weights(y_train)
    rf = build_random_forest(class_weight=cw)
    rf.fit(X_train, y_train)
    y_pred = rf.predict(X_test)
    results.append(evaluate_model(y_test, y_pred, "RandomForest_CW"))
    print_full_report(y_test, y_pred, le, "RandomForest_CW")
    joblib.dump(rf, f"{cfg.MODELS_DIR}/rf_cw_model.joblib")
    models["RandomForest_CW"] = rf

    # --- XGBoost (dùng sample_weight vì scale_pos_weight không hợp lệ với đa lớp) ---
    xgb = build_xgboost()
    sample_weights = compute_sample_weight(class_weight="balanced", y=y_train)
    xgb.fit(X_train, y_train, sample_weight=sample_weights)
    y_pred = xgb.predict(X_test)
    results.append(evaluate_model(y_test, y_pred, "XGBoost_CW"))
    print_full_report(y_test, y_pred, le, "XGBoost_CW")
    joblib.dump(xgb, f"{cfg.MODELS_DIR}/xgboost_cw_model.joblib")
    models["XGBoost_CW"] = xgb

    # --- LightGBM (class_weight='balanced' dùng trực tiếp) ---
    lgbm = build_lightgbm(class_weight_balanced=True)
    lgbm.fit(X_train, y_train)
    y_pred = lgbm.predict(X_test)
    results.append(evaluate_model(y_test, y_pred, "LightGBM_CW"))
    print_full_report(y_test, y_pred, le, "LightGBM_CW")
    joblib.dump(lgbm, f"{cfg.MODELS_DIR}/lightgbm_cw_model.joblib")
    models["LightGBM_CW"] = lgbm

    return results, models


def run_sm_strategy(X_train, y_train, X_test, y_test, le):
    """Chiến lược SM: SMOTE trên train, model mặc định không weighting."""
    results = []
    X_res, y_res = apply_smote(X_train, y_train)

    rf = build_random_forest(class_weight=None)
    rf.fit(X_res, y_res)
    y_pred = rf.predict(X_test)
    results.append(evaluate_model(y_test, y_pred, "RandomForest_SM"))
    joblib.dump(rf, f"{cfg.MODELS_DIR}/rf_sm_model.joblib")

    xgb = build_xgboost()
    xgb.fit(X_res, y_res)
    y_pred = xgb.predict(X_test)
    results.append(evaluate_model(y_test, y_pred, "XGBoost_SM"))
    joblib.dump(xgb, f"{cfg.MODELS_DIR}/xgboost_sm_model.joblib")

    lgbm = build_lightgbm(class_weight_balanced=False)
    lgbm.fit(X_res, y_res)
    y_pred = lgbm.predict(X_test)
    results.append(evaluate_model(y_test, y_pred, "LightGBM_SM"))
    joblib.dump(lgbm, f"{cfg.MODELS_DIR}/lightgbm_sm_model.joblib")

    return results


if __name__ == "__main__":
    cached_path = f"{cfg.RESULTS_DIR}/tabular_merged_{cfg.ARCHITECTURE_TAG}.parquet"

    if os.path.exists(cached_path):
        print(f"[train_tree_models] Tìm thấy file đã tổng hợp sẵn: {cached_path}")
        print("[train_tree_models] Dùng lại file này thay vì chạy lại toàn bộ "
              "pipeline đọc STRACE 30 triệu dòng (tiết kiệm thời gian đáng kể).")
        df = pd.read_parquet(cached_path)
    else:
        print("[train_tree_models] Chưa có file tổng hợp sẵn - chạy lại từ đầu "
              "(sẽ mất thời gian vì phải đọc lại STRACE)...")
        df = load_tabular_dataset()
        df.to_parquet(cached_path)

    X, y, le = prepare_features_labels(df)
    X_train, X_test, y_train, y_test = train_test_split_stratified(X, y)

    cw_results, cw_models = run_cw_strategy(X_train, y_train, X_test, y_test, le)
    sm_results = run_sm_strategy(X_train, y_train, X_test, y_test, le)

    all_results = results_to_dataframe(cw_results + sm_results)
    print("\n=== BẢNG SO SÁNH TỔNG HỢP (Random Forest / XGBoost / LightGBM x CW/SM) ===")
    print(all_results.to_string(index=False))
    all_results.to_csv(f"{cfg.RESULTS_DIR}/tree_models_comparison.csv", index=False)

    joblib.dump(le, f"{cfg.MODELS_DIR}/label_encoder.joblib")

    # Lưu X_test/y_test để select_and_test_attack.py dùng lại trực tiếp,
    # không cần chạy lại toàn bộ pipeline (đặc biệt là đọc lại STRACE)
    X_test.to_parquet(f"{cfg.RESULTS_DIR}/X_test_tabular.parquet")
    pd.Series(y_test, name="y_test").to_frame().to_parquet(f"{cfg.RESULTS_DIR}/y_test_tabular.parquet")
    print(f"\n[train_tree_models] Đã lưu X_test/y_test để dùng lại ở bước chọn "
          f"mô hình và test Mirai (select_and_test_attack.py).")
