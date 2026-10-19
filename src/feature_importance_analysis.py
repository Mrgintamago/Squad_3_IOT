"""
Tính Permutation Importance và đối chiếu với Feature Importance có sẵn của
mô hình cây - dùng làm phương pháp KIỂM CHỨNG CHÉO cho kết quả SHAP
(shap_explain.py). Nếu nhiều phương pháp cùng đồng ý 1 đặc trưng quan
trọng, kết luận đáng tin cậy hơn nhiều so với chỉ dựa vào 1 phương pháp.

Chạy SAU KHI đã có train_tree_models.py và select_and_test_attack.py:
    python feature_importance_analysis.py
"""

import joblib
import numpy as np
import pandas as pd
import matplotlib.pyplot as plt
from sklearn.inspection import permutation_importance

import config as cfg
from select_and_test_attack import TREE_MODEL_FILES, LSTM_MODEL_NAME, select_best_model


def get_builtin_importance(model, feature_names, max_display: int = 15):
    """Feature importance có sẵn (Gini/split importance) - nhanh nhưng có
    thể thiên vị đặc trưng nhiều giá trị khác nhau."""
    if not hasattr(model, "feature_importances_"):
        print("[get_builtin_importance] Mô hình không có feature_importances_ - bỏ qua.")
        return None

    importance = model.feature_importances_
    order = np.argsort(importance)[::-1][:max_display]
    return [(feature_names[i], importance[i]) for i in order]


def get_permutation_importance(model, X_test, y_test, feature_names,
                                  max_display: int = 15, n_repeats: int = 5):
    """
    Permutation importance - xáo trộn từng cột, đo mức giảm hiệu năng
    (dùng F1-macro làm thước đo, khớp với tiêu chí chọn mô hình chính của
    đồ án). KHÔNG thiên vị như feature_importances_ có sẵn.
    """
    print(f"[get_permutation_importance] Đang tính (n_repeats={n_repeats}, "
          f"có thể mất vài phút)...")
    result = permutation_importance(
        model, X_test, y_test, n_repeats=n_repeats,
        random_state=cfg.RANDOM_STATE, scoring="f1_macro", n_jobs=-1,
    )
    order = np.argsort(result.importances_mean)[::-1][:max_display]
    return [(feature_names[i], result.importances_mean[i], result.importances_std[i])
            for i in order]


def plot_comparison(builtin_top, permutation_top, model_name: str):
    """Vẽ 2 biểu đồ cạnh nhau để dễ đối chiếu trực quan."""
    fig, axes = plt.subplots(1, 2, figsize=(16, 6))

    if builtin_top:
        names = [f[0] for f in builtin_top][::-1]
        values = [f[1] for f in builtin_top][::-1]
        axes[0].barh(names, values, color="#4C72B0")
        axes[0].set_title(f"Feature Importance có sẵn\n({model_name})", fontsize=11)
        axes[0].set_xlabel("Importance (Gini/split)")

    names2 = [f[0] for f in permutation_top][::-1]
    values2 = [f[1] for f in permutation_top][::-1]
    errors2 = [f[2] for f in permutation_top][::-1]
    axes[1].barh(names2, values2, xerr=errors2, color="#C44E52", capsize=3)
    axes[1].set_title(f"Permutation Importance\n(đo bằng F1-macro, {model_name})", fontsize=11)
    axes[1].set_xlabel("Mức giảm F1-macro khi xáo trộn cột")

    plt.tight_layout()
    out = f"{cfg.FIGURES_DIR}/importance_comparison.png"
    plt.savefig(out, dpi=150)
    plt.close()
    print(f"[plot_comparison] Đã lưu: {out}")


def cross_check_with_shap(builtin_top, permutation_top):
    """So sánh xem TOP 10 của 2 phương pháp có bao nhiêu đặc trưng trùng nhau -
    càng nhiều trùng, kết luận càng đáng tin cậy."""
    builtin_names = set(f[0] for f in builtin_top[:10]) if builtin_top else set()
    perm_names = set(f[0] for f in permutation_top[:10])
    overlap = builtin_names & perm_names

    print(f"\n=== ĐỐI CHIẾU TOP 10 GIỮA 2 PHƯƠNG PHÁP ===")
    print(f"Số đặc trưng TRÙNG trong top 10 của cả 2 phương pháp: {len(overlap)}/10")
    if overlap:
        print("Các đặc trưng được CẢ 2 phương pháp đồng ý là quan trọng:")
        for f in overlap:
            print(f"  - {f}")
    print("\nGợi ý: đối chiếu tiếp danh sách này với top features trong "
          f"{cfg.RESULTS_DIR}/phan_tich_shap.md (từ shap_explain.py) để có "
          "kết luận đáng tin cậy nhất — đặc trưng nào được CẢ 3 phương pháp "
          "(builtin, permutation, SHAP) đồng ý mới nên được nhấn mạnh trong báo cáo.")


if __name__ == "__main__":
    best_model_name = select_best_model(
        f"{cfg.RESULTS_DIR}/tree_models_comparison.csv", metric="f1_macro"
    )

    if best_model_name == LSTM_MODEL_NAME or best_model_name not in TREE_MODEL_FILES:
        print(f"\n[feature_importance_analysis] Mô hình tốt nhất ('{best_model_name}') "
              f"không phải mô hình dạng cây - permutation importance vẫn áp dụng được "
              f"(model-agnostic), nhưng feature_importances_ có sẵn thì không có cho LSTM.")
    else:
        model_path = f"{cfg.MODELS_DIR}/{TREE_MODEL_FILES[best_model_name]}"
        model = joblib.load(model_path)
        X_test = pd.read_parquet(f"{cfg.RESULTS_DIR}/X_test_tabular.parquet")
        y_test = pd.read_parquet(f"{cfg.RESULTS_DIR}/y_test_tabular.parquet")["y_test"].to_numpy()
        feature_names = X_test.columns.tolist()

        builtin_top = get_builtin_importance(model, feature_names)
        permutation_top = get_permutation_importance(model, X_test, y_test, feature_names)

        print(f"\n=== TOP 15 - Feature Importance có sẵn ({best_model_name}) ===")
        for name, val in builtin_top:
            print(f"  {name}: {val:.5f}")

        print(f"\n=== TOP 15 - Permutation Importance ({best_model_name}) ===")
        for name, val, std in permutation_top:
            print(f"  {name}: {val:.5f} (±{std:.5f})")

        plot_comparison(builtin_top, permutation_top, best_model_name)
        cross_check_with_shap(builtin_top, permutation_top)