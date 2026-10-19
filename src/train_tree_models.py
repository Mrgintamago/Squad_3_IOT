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

import json
import os
import joblib
import pandas as pd
from sklearn.utils.class_weight import compute_sample_weight

import config as cfg
from data_loader import load_tabular_dataset
from preprocess import (
    split_by_hash, save_split, apply_split, fit_transform, transform,
    label_encoder, get_class_weights, apply_smote,
)
from models import build_random_forest, build_xgboost, build_lightgbm
from evaluate import evaluate_model, print_full_report, results_to_dataframe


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
    joblib.dump(rf, f"{cfg.MODELS_DIR}/{cfg.TREE_MODEL_FILES['RandomForest_CW']}")
    models["RandomForest_CW"] = rf

    # --- XGBoost (dùng sample_weight vì scale_pos_weight không hợp lệ với đa lớp) ---
    xgb = build_xgboost()
    sample_weights = compute_sample_weight(class_weight="balanced", y=y_train)
    xgb.fit(X_train, y_train, sample_weight=sample_weights)
    y_pred = xgb.predict(X_test)
    results.append(evaluate_model(y_test, y_pred, "XGBoost_CW"))
    print_full_report(y_test, y_pred, le, "XGBoost_CW")
    joblib.dump(xgb, f"{cfg.MODELS_DIR}/{cfg.TREE_MODEL_FILES['XGBoost_CW']}")
    models["XGBoost_CW"] = xgb

    # --- LightGBM (class_weight='balanced' dùng trực tiếp) ---
    lgbm = build_lightgbm(class_weight_balanced=True)
    lgbm.fit(X_train, y_train)
    y_pred = lgbm.predict(X_test)
    results.append(evaluate_model(y_test, y_pred, "LightGBM_CW"))
    print_full_report(y_test, y_pred, le, "LightGBM_CW")
    joblib.dump(lgbm, f"{cfg.MODELS_DIR}/{cfg.TREE_MODEL_FILES['LightGBM_CW']}")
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
    joblib.dump(rf, f"{cfg.MODELS_DIR}/{cfg.TREE_MODEL_FILES['RandomForest_SM']}")

    xgb = build_xgboost()
    xgb.fit(X_res, y_res)
    y_pred = xgb.predict(X_test)
    results.append(evaluate_model(y_test, y_pred, "XGBoost_SM"))
    joblib.dump(xgb, f"{cfg.MODELS_DIR}/{cfg.TREE_MODEL_FILES['XGBoost_SM']}")

    lgbm = build_lightgbm(class_weight_balanced=False)
    lgbm.fit(X_res, y_res)
    y_pred = lgbm.predict(X_test)
    results.append(evaluate_model(y_test, y_pred, "LightGBM_SM"))
    joblib.dump(lgbm, f"{cfg.MODELS_DIR}/{cfg.TREE_MODEL_FILES['LightGBM_SM']}")

    return results


if __name__ == "__main__":
    cached_path = cfg.TABULAR_CACHE_PATH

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

    # Chia theo Hash TRƯỚC, rồi mới fit tiền xử lý (mean điền NaN, lọc NZV)
    # trên train. split.json được train_lstm.py đọc lại để chấm cùng tập test.
    split = split_by_hash(df)
    save_split(split)
    train_df, test_df = apply_split(df, split)
    X_train, y_train, contract = fit_transform(train_df)
    X_test, y_test = transform(test_df, contract)
    le = label_encoder(contract)
    print(f"[train_tree_models] X_train: {X_train.shape}, số lớp: {len(le.classes_)}")

    cw_results, cw_models = run_cw_strategy(X_train, y_train, X_test, y_test, le)
    sm_results = run_sm_strategy(X_train, y_train, X_test, y_test, le)

    all_results = results_to_dataframe(cw_results + sm_results)
    all_results["split_id"] = split["split_id"]
    all_results["n_test"] = len(y_test)
    print("\n=== BẢNG SO SÁNH TỔNG HỢP (Random Forest / XGBoost / LightGBM x CW/SM) ===")
    print(all_results.to_string(index=False))
    all_results.to_csv(cfg.COMPARISON_CSV_PATH, index=False)

    joblib.dump(le, cfg.LABEL_ENCODER_PATH)
    with open(cfg.FEATURE_CONTRACT_PATH, "w", encoding="utf-8") as f:
        json.dump(contract, f, ensure_ascii=False, indent=1)

    # Lưu X_test/y_test để select_and_test_attack.py dùng lại trực tiếp,
    # không cần chạy lại toàn bộ pipeline (đặc biệt là đọc lại STRACE)
    X_test.to_parquet(cfg.X_TEST_PATH)
    pd.Series(y_test, name="y_test").to_frame().to_parquet(cfg.Y_TEST_PATH)
    print(f"\n[train_tree_models] Đã lưu X_test/y_test + {cfg.FEATURE_CONTRACT_PATH} "
          f"để dùng lại ở bước chọn mô hình và test Mirai (select_and_test_attack.py).")
