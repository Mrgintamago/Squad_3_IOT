"""
Phân tích và trực quan hóa các yếu tố ảnh hưởng đến kết quả phân loại bằng
phương pháp AI giải thích được (Explainable AI - XAI), dùng SHAP
(SHapley Additive exPlanations) cho mô hình cây tốt nhất (RF/XGBoost/
LightGBM - không áp dụng cho LSTM vì TreeExplainer chỉ hỗ trợ mô hình cây).

Script tạo ra:
  1. Biểu đồ tầm quan trọng đặc trưng TOÀN CỤC (trung bình |SHAP| qua mọi lớp)
  2. Biểu đồ SHAP summary (beeswarm) cho lớp Mirai - vừa cho biết đặc trưng
     nào quan trọng, vừa cho biết giá trị cao/thấp của đặc trưng đó kéo dự
     đoán về hướng nào
  3. Biểu đồ cột xếp hạng Top 15 đặc trưng quan trọng nhất riêng cho lớp Mirai
  4. Biểu đồ dependence plot cho 2 đặc trưng quan trọng nhất (thể hiện quan
     hệ giữa giá trị đặc trưng và ảnh hưởng lên dự đoán)
  5. File tóm tắt văn bản (phan_tich_shap.md) liệt kê top đặc trưng kèm giá
     trị số - dùng trực tiếp để viết phần phân tích trong báo cáo

Chạy SAU KHI đã có train_tree_models.py và select_and_test_attack.py:
    python shap_explain.py
"""

import os
import joblib
import numpy as np
import pandas as pd
import shap
import matplotlib.pyplot as plt

import config as cfg
from select_and_test_attack import TREE_MODEL_FILES, LSTM_MODEL_NAME, select_best_model


def compute_shap_values(model, X_test):
    """Tính SHAP values bằng TreeExplainer - hỗ trợ cả 2 định dạng trả về
    khác nhau tùy phiên bản thư viện shap (list theo lớp, hoặc mảng 3 chiều)."""
    explainer = shap.TreeExplainer(model)
    shap_values = explainer.shap_values(X_test)

    # In ra thông tin chẩn đoán để biết chính xác định dạng trả về - hữu ích
    # khi debug nếu phiên bản shap khác nhau cho định dạng khác nhau
    if isinstance(shap_values, list):
        print(f"[compute_shap_values] Định dạng trả về: list gồm {len(shap_values)} "
              f"mảng, mỗi mảng shape {shap_values[0].shape}")
    else:
        print(f"[compute_shap_values] Định dạng trả về: ndarray shape {shap_values.shape}")

    return shap_values


def get_values_for_class(shap_values, class_idx: int, n_classes: int, n_features: int):
    """
    Chuẩn hóa cách lấy SHAP values của 1 lớp cụ thể, bất kể định dạng trả về
    khác nhau tùy phiên bản thư viện shap:
      - list[array]: mỗi phần tử ứng với 1 lớp, shape (n_samples, n_features)
      - ndarray 3 chiều: KHÔNG giả định cố định thứ tự trục (có phiên bản trả
        về (n_samples, n_features, n_classes), có phiên bản khác lại
        (n_classes, n_samples, n_features)) - thay vào đó TỰ ĐỘNG DÒ trục nào
        có kích thước khớp n_classes để cắt lát cho đúng, tránh lỗi cắt nhầm
        trục dẫn đến vẽ sai hoàn toàn (như trường hợp SHAP hiểu nhầm thành
        "interaction values" khi lỡ truyền vào mảng 3 chiều).
    """
    if isinstance(shap_values, list):
        return shap_values[class_idx]

    if isinstance(shap_values, np.ndarray) and shap_values.ndim == 3:
        shape = shap_values.shape
        # Tìm trục có kích thước == n_classes (và KHÁC với trục == n_features,
        # để tránh nhầm lẫn trường hợp hiếm n_features trùng n_classes)
        class_axes = [i for i, s in enumerate(shape) if s == n_classes and s != n_features]
        if not class_axes:
            raise ValueError(
                f"[get_values_for_class] KHÔNG xác định được trục lớp trong mảng SHAP "
                f"shape={shape} (n_classes={n_classes}, n_features={n_features}). "
                f"Cần kiểm tra thủ công định dạng trả về của explainer.shap_values()."
            )
        class_axis = class_axes[0]
        result = np.take(shap_values, class_idx, axis=class_axis)
        return result

    return shap_values  # trường hợp nhị phân/hồi quy, chỉ có 1 tập giá trị


def validate_2d_shape(values, X_test, context: str = ""):
    """
    Kiểm tra BẮT BUỘC trước khi vẽ: mảng SHAP values phải có đúng shape
    (n_samples, n_features) khớp với X_test. Nếu sai, DỪNG NGAY với thông
    báo lỗi rõ ràng thay vì để shap.summary_plot() âm thầm vẽ sai (như đã
    xảy ra trước đây khi lỡ truyền vào mảng 3 chiều).
    """
    expected = X_test.shape
    if values.shape != expected:
        raise ValueError(
            f"[validate_2d_shape] LỖI ({context}): shape SHAP values {values.shape} "
            f"KHÔNG khớp với X_test {expected}. Không vẽ để tránh biểu đồ sai. "
            f"Kiểm tra lại get_values_for_class()."
        )
    print(f"[validate_2d_shape] OK ({context}): shape {values.shape} khớp X_test.")


def plot_global_importance(shap_values, feature_names, label_encoder, X_test, max_display: int = 20):
    """
    Biểu đồ 1: Tầm quan trọng đặc trưng TOÀN CỤC - trung bình |SHAP value|
    qua TẤT CẢ các lớp, cho biết đặc trưng nào ảnh hưởng nhiều nhất đến
    quyết định phân loại của mô hình nói chung (không riêng lớp nào).
    """
    n_classes = len(label_encoder.classes_)
    n_features = len(feature_names)
    all_class_values = [get_values_for_class(shap_values, i, n_classes, n_features)
                         for i in range(n_classes)]
    for i, v in enumerate(all_class_values):
        validate_2d_shape(v, X_test, context=f"global_importance lớp {label_encoder.classes_[i]}")

    # Gộp: trung bình |SHAP| qua toàn bộ lớp và toàn bộ mẫu, cho mỗi đặc trưng
    mean_abs_per_class = np.stack([np.abs(v).mean(axis=0) for v in all_class_values], axis=0)
    global_importance = mean_abs_per_class.mean(axis=0)

    order = np.argsort(global_importance)[::-1][:max_display]
    top_features = [feature_names[i] for i in order]
    top_values = global_importance[order]

    fig, ax = plt.subplots(figsize=(9, 7))
    ax.barh(top_features[::-1], top_values[::-1], color="#4C72B0")
    ax.set_xlabel("Trung bình |SHAP value| (qua tất cả các lớp)")
    ax.set_title("Tầm quan trọng đặc trưng toàn cục\n(yếu tố ảnh hưởng nhiều nhất đến phân loại)",
                 fontsize=12, fontweight="bold")
    ax.grid(axis="x", alpha=0.3)
    plt.tight_layout()
    out = f"{cfg.FIGURES_DIR}/shap_01_global_importance.png"
    plt.savefig(out, dpi=150)
    plt.close()
    print(f"[plot_global_importance] Đã lưu: {out}")

    return list(zip(top_features, top_values))


def plot_summary_beeswarm(shap_values, X_test, feature_names, label_encoder,
                            target_class: str, max_display: int = 15):
    """
    Biểu đồ 2: SHAP summary plot (beeswarm) cho lớp mục tiêu (Mirai) - mỗi
    điểm là 1 mẫu, màu đỏ/xanh thể hiện giá trị đặc trưng cao/thấp, vị trí
    trái/phải thể hiện đặc trưng đó kéo dự đoán VỀ PHÍA hay RA KHỎI lớp Mirai.
    """
    n_classes = len(label_encoder.classes_)
    n_features = len(feature_names)
    class_idx = list(label_encoder.classes_).index(target_class)
    values = get_values_for_class(shap_values, class_idx, n_classes, n_features)
    validate_2d_shape(values, X_test, context=f"summary_beeswarm lớp {target_class}")

    plt.figure()
    shap.summary_plot(values, X_test, feature_names=feature_names,
                       max_display=max_display, show=False)
    plt.title(f"SHAP summary plot — lớp {target_class}")
    plt.tight_layout()
    out = f"{cfg.FIGURES_DIR}/shap_02_summary_{target_class}.png"
    plt.savefig(out, dpi=150)
    plt.close()
    print(f"[plot_summary_beeswarm] Đã lưu: {out}")


def plot_top_features_bar(shap_values, feature_names, label_encoder, X_test,
                            target_class: str, max_display: int = 15):
    """
    Biểu đồ 3: xếp hạng Top N đặc trưng quan trọng nhất RIÊNG cho lớp mục
    tiêu (dạng cột ngang, dễ đọc số liệu hơn beeswarm) - dùng để chèn bảng/
    biểu đồ vào báo cáo.
    """
    n_classes = len(label_encoder.classes_)
    n_features = len(feature_names)
    class_idx = list(label_encoder.classes_).index(target_class)
    values = get_values_for_class(shap_values, class_idx, n_classes, n_features)
    validate_2d_shape(values, X_test, context=f"top_features_bar lớp {target_class}")
    importance = np.abs(values).mean(axis=0)

    order = np.argsort(importance)[::-1][:max_display]
    top_features = [feature_names[i] for i in order]
    top_values = importance[order]

    fig, ax = plt.subplots(figsize=(9, 6))
    ax.barh(top_features[::-1], top_values[::-1], color="#C44E52")
    ax.set_xlabel(f"Trung bình |SHAP value| (lớp {target_class})")
    ax.set_title(f"Top {max_display} đặc trưng quan trọng nhất — lớp {target_class}",
                 fontsize=12, fontweight="bold")
    ax.grid(axis="x", alpha=0.3)
    plt.tight_layout()
    out = f"{cfg.FIGURES_DIR}/shap_03_top_features_{target_class}.png"
    plt.savefig(out, dpi=150)
    plt.close()
    print(f"[plot_top_features_bar] Đã lưu: {out}")

    return list(zip(top_features, top_values))


def plot_dependence(shap_values, X_test, feature_names, label_encoder,
                      target_class: str, top_n: int = 2):
    """
    Biểu đồ 4: dependence plot cho top N đặc trưng quan trọng nhất - thể
    hiện quan hệ giữa GIÁ TRỊ THỰC của đặc trưng và MỨC ẢNH HƯỞNG (SHAP
    value) lên dự đoán, giúp trả lời câu hỏi "giá trị cao/thấp của đặc
    trưng này có xu hướng đẩy dự đoán về phía Mirai hay không".
    """
    n_classes = len(label_encoder.classes_)
    n_features = len(feature_names)
    class_idx = list(label_encoder.classes_).index(target_class)
    values = get_values_for_class(shap_values, class_idx, n_classes, n_features)
    validate_2d_shape(values, X_test, context=f"dependence_plot lớp {target_class}")
    importance = np.abs(values).mean(axis=0)
    order = np.argsort(importance)[::-1][:top_n]

    saved_paths = []
    for rank, feat_idx in enumerate(order, start=1):
        feat_name = feature_names[feat_idx]
        plt.figure()
        shap.dependence_plot(
            feat_idx, values, X_test, feature_names=feature_names,
            interaction_index=None, show=False,
        )
        plt.title(f"Dependence plot — {feat_name} (lớp {target_class})")
        plt.tight_layout()
        safe_name = feat_name.replace("/", "_").replace(" ", "_")
        out = f"{cfg.FIGURES_DIR}/shap_04_dependence_{rank}_{safe_name}.png"
        plt.savefig(out, dpi=150)
        plt.close()
        saved_paths.append(out)
        print(f"[plot_dependence] Đã lưu: {out}")

    return saved_paths


def write_text_summary(global_top, class_top, target_class: str):
    """Ghi tóm tắt bằng văn bản (Markdown) liệt kê top đặc trưng kèm giá trị
    số - dùng trực tiếp để viết phần phân tích SHAP trong báo cáo."""
    lines = [
        "# Phân tích SHAP — Yếu tố ảnh hưởng đến kết quả phân loại\n",
        "## 1. Top đặc trưng quan trọng nhất TOÀN CỤC (qua mọi lớp)\n",
        "| Hạng | Đặc trưng | Trung bình \\|SHAP\\| |",
        "|---|---|---|",
    ]
    for i, (feat, val) in enumerate(global_top[:15], start=1):
        lines.append(f"| {i} | `{feat}` | {val:.5f} |")

    lines.append(f"\n## 2. Top đặc trưng quan trọng nhất riêng cho lớp {target_class}\n")
    lines.append("| Hạng | Đặc trưng | Trung bình \\|SHAP\\| |")
    lines.append("|---|---|---|")
    for i, (feat, val) in enumerate(class_top[:15], start=1):
        lines.append(f"| {i} | `{feat}` | {val:.5f} |")

    lines.append("\n## 3. Gợi ý diễn giải")
    lines.append(
        "- Đối chiếu tên các đặc trưng đứng đầu với kiến thức miền: nếu là đặc trưng "
        "liên quan mạng (VD `pcap_*rate*`, `pcap_*syn*`, `pcap_*Rate*`), phù hợp với "
        "hành vi quét cổng/tấn công DDoS đặc trưng của Mirai. Nếu là đặc trưng hệ thống "
        "(VD `sar_*process*`, `strace_Call_fork*`, `strace_Call_connect*`), phù hợp với "
        "hành vi tạo nhiều tiến trình con và thực hiện kết nối mạng liên tục của botnet."
    )
    lines.append(
        "- Cần thay các tên đặc trưng ở trên bằng tên THẬT xuất hiện trong file "
        "`shap_01_global_importance.png` sau khi chạy trên dữ liệu thật, rồi viết "
        "đoạn diễn giải cụ thể theo đúng đặc trưng thực tế xuất hiện."
    )

    out = f"{cfg.RESULTS_DIR}/phan_tich_shap.md"
    with open(out, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))
    print(f"[write_text_summary] Đã lưu tóm tắt văn bản: {out}")


if __name__ == "__main__":
    best_model_name = select_best_model(
        f"{cfg.RESULTS_DIR}/tree_models_comparison.csv", metric="f1_macro"
    )

    if best_model_name == LSTM_MODEL_NAME or best_model_name not in TREE_MODEL_FILES:
        print(f"\n[shap_explain] Mô hình tốt nhất ('{best_model_name}') không phải "
              f"mô hình dạng cây - SHAP TreeExplainer không áp dụng được cho LSTM. "
              f"Hãy chỉ định thủ công 1 mô hình cây khác để giải thích.")
    else:
        model_path = f"{cfg.MODELS_DIR}/{TREE_MODEL_FILES[best_model_name]}"
        model = joblib.load(model_path)
        le = joblib.load(f"{cfg.MODELS_DIR}/label_encoder.joblib")
        X_test = pd.read_parquet(f"{cfg.RESULTS_DIR}/X_test_tabular.parquet")
        feature_names = X_test.columns.tolist()

        print(f"[shap_explain] Đang tính SHAP values cho mô hình: {best_model_name} "
              f"(có thể mất vài phút với dữ liệu lớn)...")
        shap_values = compute_shap_values(model, X_test)

        global_top = plot_global_importance(shap_values, feature_names, le, X_test)
        plot_summary_beeswarm(shap_values, X_test, feature_names, le, cfg.TARGET_ATTACK)
        class_top = plot_top_features_bar(shap_values, feature_names, le, X_test, cfg.TARGET_ATTACK)
        plot_dependence(shap_values, X_test, feature_names, le, cfg.TARGET_ATTACK, top_n=2)
        write_text_summary(global_top, class_top, cfg.TARGET_ATTACK)

        print(f"\n[shap_explain] Hoàn tất - toàn bộ biểu đồ đã lưu vào {cfg.FIGURES_DIR}/, "
              f"tóm tắt văn bản tại {cfg.RESULTS_DIR}/shap_analysis.md")