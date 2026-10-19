"""
Kịch bản kiểm thử NÂNG CAO: Cross-Architecture Generalization.

Thay vì chia train/test ngẫu nhiên trên dữ liệu đã gộp cả 4 kiến trúc (hold-out
20% - cách làm ở train_tree_models.py/select_and_test_attack.py), script này
đánh giá khả năng TỔNG QUÁT HÓA của mô hình sang một kiến trúc HOÀN TOÀN CHƯA
TỪNG THẤY trong lúc huấn luyện:

    - Huấn luyện trên 3 kiến trúc (VD ARM + MIPS + MIPSEL)
    - Kiểm thử (đặc biệt là phát hiện Mirai) trên kiến trúc còn lại (x86)

Đây là hướng "future work" mà chính bài báo gốc công bố dataset (Dadkhah và
cộng sự, 2026) đề xuất ở phần kết luận, và là một đóng góp có giá trị học
thuật cao hơn so với hold-out ngẫu nhiên thông thường.

QUAN TRỌNG - TRÁNH RÒ RỈ THÔNG TIN (data leakage):
Mọi bước "học" từ dữ liệu (giá trị trung bình để điền NaN, cột nào bị loại
vì phương sai gần 0, LabelEncoder biết những lớp nào) đều được TÍNH TRÊN TẬP
TRAIN, sau đó áp dụng lại y hệt cho tập test - KHÔNG được tính riêng cho tập
test hoặc tính trên dữ liệu đã gộp cả train+test.
"""

import os
import joblib
import numpy as np
import pandas as pd
from sklearn.preprocessing import LabelEncoder
from sklearn.utils.class_weight import compute_sample_weight
from lightgbm import LGBMClassifier

import config as cfg
from data_loader import load_tabular_dataset_single_arch, drop_near_zero_variance
from preprocess import sanitize_column_names
from evaluate import evaluate_model, print_full_report, evaluate_target_attack, results_to_dataframe


def fill_missing_using_reference_mean(df: pd.DataFrame, feature_cols: list,
                                        reference_means: pd.Series) -> pd.DataFrame:
    """
    Điền NaN/Inf bằng giá trị trung bình đã tính SẴN từ tập khác (thường là
    tập train) - dùng cho tập test để tránh rò rỉ thông tin (test không được
    phép "biết" phân phối của chính nó).
    """
    df = df.copy()
    values = df[feature_cols].to_numpy(dtype="float64", copy=True)
    values[np.isinf(values)] = np.nan
    df[feature_cols] = values
    df[feature_cols] = df[feature_cols].fillna(reference_means)
    # Nếu vẫn còn NaN (cột hoàn toàn thiếu ở cả train lẫn test), điền 0
    df[feature_cols] = df[feature_cols].fillna(0)
    return df


def build_train_test_by_architecture(held_out_arch: str, nzv_threshold: float = 1e-6):
    """
    Xây dựng tập train (mọi kiến trúc TRỪ held_out_arch) và tập test (CHỈ
    held_out_arch), với mọi bước tiền xử lý "học" (mean điền NaN, cột NZV,
    LabelEncoder) đều được tính TRÊN TẬP TRAIN rồi áp dụng cho test.
    """
    train_archs = [a for a in cfg.ARCHITECTURES if a != held_out_arch]
    print(f"\n{'='*70}\nKiến trúc TEST (giữ lại, chưa từng thấy khi train): {held_out_arch}")
    print(f"Kiến trúc TRAIN: {train_archs}\n{'='*70}")

    # --- Xây tập train: gộp các kiến trúc còn lại ---
    train_tables = [load_tabular_dataset_single_arch(a) for a in train_archs]
    train_df = pd.concat(train_tables, ignore_index=True, sort=False)
    print(f"[build_train_test_by_architecture] Tập TRAIN (gộp {len(train_archs)} "
          f"kiến trúc): {train_df.shape}")

    # --- Xây tập test: chỉ kiến trúc bị giữ lại ---
    test_df = load_tabular_dataset_single_arch(held_out_arch)
    print(f"[build_train_test_by_architecture] Tập TEST (kiến trúc {held_out_arch}): "
          f"{test_df.shape}")

    # --- Đồng bộ tập cột giữa train/test (outer join qua reindex) ---
    meta_cols = [c for c in [cfg.COL_HASH, cfg.COL_LABEL, cfg.COL_ARCH] if c in train_df.columns]
    all_feature_cols = sorted(
        set(c for c in train_df.columns if c not in meta_cols) |
        set(c for c in test_df.columns if c not in meta_cols)
    )
    train_df = train_df.reindex(columns=all_feature_cols + meta_cols)
    test_df = test_df.reindex(columns=all_feature_cols + meta_cols)

    # --- Điền NaN: TÍNH MEAN TRÊN TRAIN, áp dụng cho cả train và test ---
    train_values = train_df[all_feature_cols].replace([np.inf, -np.inf], np.nan)
    train_means = train_values.mean(numeric_only=True)
    train_df[all_feature_cols] = train_values.fillna(train_means)
    test_df = fill_missing_using_reference_mean(test_df, all_feature_cols, train_means)

    # --- Loại cột NZV: QUYẾT ĐỊNH DỰA TRÊN TRAIN, áp dụng cho cả 2 ---
    keep_cols = drop_near_zero_variance(train_df, all_feature_cols, threshold=nzv_threshold)
    train_df = train_df[keep_cols + meta_cols]
    test_df = test_df[keep_cols + meta_cols]

    # --- Loại lớp quá hiếm TRONG TẬP TRAIN (mô hình không thể học nếu <2 mẫu) ---
    train_counts = train_df[cfg.COL_LABEL].value_counts()
    rare_in_train = train_counts[train_counts < 2].index.tolist()
    if rare_in_train:
        print(f"[build_train_test_by_architecture] Loại {len(rare_in_train)} lớp "
              f"quá hiếm trong TRAIN: {rare_in_train}")
        train_df = train_df[~train_df[cfg.COL_LABEL].isin(rare_in_train)]

    # --- LabelEncoder CHỈ fit trên các lớp xuất hiện trong TRAIN ---
    le = LabelEncoder()
    le.fit(train_df[cfg.COL_LABEL])
    known_classes = set(le.classes_)

    # Test có thể chứa lớp mà TRAIN chưa từng thấy (VD 1 họ mã độc chỉ xuất
    # hiện trên kiến trúc bị giữ lại) - mô hình KHÔNG THỂ dự đoán đúng lớp
    # này vì chưa bao giờ học, nên loại khỏi đánh giá và CẢNH BÁO rõ ràng.
    test_labels_unseen = set(test_df[cfg.COL_LABEL].unique()) - known_classes
    if test_labels_unseen:
        print(f"[build_train_test_by_architecture] CẢNH BÁO: {len(test_labels_unseen)} "
              f"lớp chỉ xuất hiện ở kiến trúc test, TRAIN chưa từng thấy, loại khỏi "
              f"đánh giá: {test_labels_unseen}")
        test_df = test_df[test_df[cfg.COL_LABEL].isin(known_classes)]

    X_train = train_df.drop(columns=meta_cols)
    X_train.columns = sanitize_column_names(X_train.columns)
    y_train = le.transform(train_df[cfg.COL_LABEL])

    X_test = test_df.drop(columns=meta_cols)
    X_test.columns = sanitize_column_names(X_test.columns)
    y_test = le.transform(test_df[cfg.COL_LABEL])

    return X_train, y_train, X_test, y_test, le


def run_cross_architecture_test(held_out_arch: str):
    """Huấn luyện LightGBM (CW) trên các kiến trúc còn lại, test trên
    kiến trúc bị giữ lại, đánh giá tổng thể + riêng lớp Mirai."""
    X_train, y_train, X_test, y_test, le = build_train_test_by_architecture(held_out_arch)

    model = LGBMClassifier(
        n_estimators=300, learning_rate=0.1, max_depth=8,
        class_weight="balanced", random_state=cfg.RANDOM_STATE,
        n_jobs=-1, verbose=-1,
    )
    model.fit(X_train, y_train)
    y_pred = model.predict(X_test)

    model_name = f"LightGBM_CW_test_on_{held_out_arch}"
    overall_result = evaluate_model(y_test, y_pred, model_name)
    print_full_report(y_test, y_pred, le, model_name)

    mirai_result = None
    if cfg.TARGET_ATTACK in le.classes_:
        mirai_result = evaluate_target_attack(y_test, y_pred, le, cfg.TARGET_ATTACK, model_name)
    else:
        print(f"[run_cross_architecture_test] Lớp {cfg.TARGET_ATTACK} không xuất hiện "
              f"trong tập train sau khi loại lớp hiếm - bỏ qua đánh giá riêng.")

    joblib.dump(model, f"{cfg.MODELS_DIR}/lightgbm_cw_holdout_{held_out_arch}.joblib")

    return overall_result, mirai_result


if __name__ == "__main__":
    overall_results = []
    mirai_results = []

    for held_out_arch in cfg.ARCHITECTURES:
        overall, mirai = run_cross_architecture_test(held_out_arch)
        overall_results.append(overall)
        if mirai is not None:
            mirai_results.append(mirai)

    print(f"\n{'='*70}\n=== TỔNG HỢP KẾT QUẢ CROSS-ARCHITECTURE (tổng thể) ===\n{'='*70}")
    overall_df = results_to_dataframe(overall_results)
    print(overall_df.to_string(index=False))
    overall_df.to_csv(f"{cfg.RESULTS_DIR}/cross_architecture_overall.csv", index=False)

    print(f"\n{'='*70}\n=== TỔNG HỢP KẾT QUẢ CROSS-ARCHITECTURE (riêng Mirai) ===\n{'='*70}")
    mirai_df = pd.DataFrame(mirai_results)
    print(mirai_df.to_string(index=False))
    mirai_df.to_csv(f"{cfg.RESULTS_DIR}/cross_architecture_mirai.csv", index=False)

    print(f"\nĐã lưu kết quả vào {cfg.RESULTS_DIR}/cross_architecture_overall.csv "
          f"và cross_architecture_mirai.csv")