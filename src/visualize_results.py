"""
Vẽ biểu đồ so sánh các mô hình đã huấn luyện - đọc trực tiếp kết quả THẬT từ
outputs/results/tree_models_comparison.csv (do train_tree_models.py và
train_lstm.py tự động ghi vào), lưu toàn bộ biểu đồ vào outputs/figures/.

Chạy SAU KHI đã có đủ train_tree_models.py + train_lstm.py:
    python visualize_results.py
"""

import numpy as np
import pandas as pd
import matplotlib.pyplot as plt

import config as cfg

METRICS = ["accuracy", "precision_macro", "recall_macro", "f1_macro", "cohen_kappa", "mcc"]
METRIC_LABELS = ["Accuracy", "Precision-macro", "Recall-macro", "F1-macro", "Kappa", "MCC"]
METRIC_COLORS = ["#4C72B0", "#DD8452", "#55A868", "#C44E52", "#8172B2", "#937860"]


def load_comparison_table() -> pd.DataFrame:
    path = f"{cfg.RESULTS_DIR}/tree_models_comparison.csv"
    df = pd.read_csv(path)
    for col in METRICS:
        df[col] = df[col].round(6)
    print(f"[load_comparison_table] Đã đọc {len(df)} mô hình từ {path}")
    return df


def plot_metrics_comparison(df: pd.DataFrame):
    """Biểu đồ 1: cột nhóm - so sánh cả 6 chỉ số qua tất cả mô hình."""
    x = np.arange(len(df))
    width = 0.13

    fig, ax = plt.subplots(figsize=(15, 6))
    for i, (metric, label, color) in enumerate(zip(METRICS, METRIC_LABELS, METRIC_COLORS)):
        bars = ax.bar(x + i * width, df[metric], width, label=label, color=color)
        for bar in bars:
            ax.text(bar.get_x() + bar.get_width() / 2, bar.get_height() + 0.005,
                     f"{bar.get_height():.3f}", ha="center", va="bottom",
                     fontsize=6.5, rotation=60)

    ax.set_xticks(x + width * 2.5)
    ax.set_xticklabels(df["model"], fontsize=10, rotation=15, ha="right")
    ax.set_ylabel("Điểm số")
    ax.set_ylim(0, 1.12)
    ax.set_title("So sánh các chỉ số đánh giá qua 7 mô hình", fontsize=13, fontweight="bold")
    ax.legend(loc="lower right", ncol=3, fontsize=9)
    ax.grid(axis="y", alpha=0.3)
    plt.tight_layout()
    out = f"{cfg.FIGURES_DIR}/01_metrics_comparison.png"
    plt.savefig(out, dpi=150)
    plt.close()
    print(f"[plot_metrics_comparison] Đã lưu: {out}")


def plot_f1_ranking(df: pd.DataFrame):
    """Biểu đồ 2: xếp hạng F1-macro (tiêu chí chọn mô hình chính), highlight mô hình tốt nhất."""
    sorted_df = df.sort_values("f1_macro", ascending=True)
    best_idx = sorted_df["f1_macro"].idxmax()
    colors = ["#C44E52" if idx == best_idx else "#4C72B0" for idx in sorted_df.index]

    fig, ax = plt.subplots(figsize=(9, 5))
    bars = ax.barh(sorted_df["model"], sorted_df["f1_macro"], color=colors, edgecolor="white")
    for bar, val in zip(bars, sorted_df["f1_macro"]):
        ax.text(bar.get_width() + 0.006, bar.get_y() + bar.get_height() / 2,
                 f"{val:.4f}", va="center", fontsize=10, fontweight="bold")

    ax.set_xlabel("F1-macro")
    ax.set_title("Xếp hạng mô hình theo F1-macro\n(màu đỏ = mô hình được đề xuất)",
                 fontsize=12, fontweight="bold")
    ax.set_xlim(0, max(sorted_df["f1_macro"]) * 1.2)
    ax.grid(axis="x", alpha=0.3)
    plt.tight_layout()
    out = f"{cfg.FIGURES_DIR}/02_f1_ranking.png"
    plt.savefig(out, dpi=150)
    plt.close()
    print(f"[plot_f1_ranking] Đã lưu: {out}")


def plot_radar_chart(df: pd.DataFrame):
    """Biểu đồ 3: radar chart so sánh hình dạng tổng thể giữa các mô hình."""
    radar_metrics = ["accuracy", "precision_macro", "recall_macro", "f1_macro", "mcc"]
    radar_labels = ["Accuracy", "Precision", "Recall", "F1-macro", "MCC"]
    n = len(radar_metrics)

    angles = np.linspace(0, 2 * np.pi, n, endpoint=False).tolist()
    angles += angles[:1]

    fig, ax = plt.subplots(figsize=(8, 8), subplot_kw=dict(polar=True))
    palette = plt.cm.tab10(np.linspace(0, 1, len(df)))

    for i, (_, row) in enumerate(df.iterrows()):
        values = [row[m] for m in radar_metrics]
        values += values[:1]
        ax.plot(angles, values, "o-", linewidth=2, label=row["model"], color=palette[i])
        ax.fill(angles, values, alpha=0.06, color=palette[i])

    ax.set_xticks(angles[:-1])
    ax.set_xticklabels(radar_labels, fontsize=11)
    ax.set_ylim(0, 1)
    ax.set_title("Radar Chart — So sánh hình dạng tổng thể 7 mô hình", fontsize=12, pad=20)
    ax.legend(loc="upper right", bbox_to_anchor=(1.4, 1.1), fontsize=8)
    plt.tight_layout()
    out = f"{cfg.FIGURES_DIR}/03_radar_chart.png"
    plt.savefig(out, dpi=150)
    plt.close()
    print(f"[plot_radar_chart] Đã lưu: {out}")


def plot_heatmap(df: pd.DataFrame):
    """Biểu đồ 4: heatmap toàn bộ chỉ số x mô hình (không cần seaborn, dùng matplotlib thuần)."""
    data = df.set_index("model")[METRICS].astype(float)

    fig, ax = plt.subplots(figsize=(9, 5))
    im = ax.imshow(data.values, cmap="YlGn", aspect="auto", vmin=data.values.min() - 0.05, vmax=1.0)

    ax.set_xticks(range(len(METRIC_LABELS)))
    ax.set_xticklabels(METRIC_LABELS, rotation=30, ha="right")
    ax.set_yticks(range(len(data.index)))
    ax.set_yticklabels(data.index)

    for i in range(data.shape[0]):
        for j in range(data.shape[1]):
            val = data.values[i, j]
            text_color = "white" if val > (data.values.min() + 1.0) / 2 else "black"
            ax.text(j, i, f"{val:.3f}", ha="center", va="center", fontsize=9, color=text_color)

    fig.colorbar(im, ax=ax, shrink=0.8, label="Điểm số")
    ax.set_title("Heatmap — Toàn bộ chỉ số qua 7 mô hình", fontsize=13, fontweight="bold")
    plt.tight_layout()
    out = f"{cfg.FIGURES_DIR}/04_heatmap.png"
    plt.savefig(out, dpi=150)
    plt.close()
    print(f"[plot_heatmap] Đã lưu: {out}")


def plot_mirai_fnr_if_available():
    """
    Biểu đồ 5 (tùy chọn): nếu đã chạy cross_architecture_test.py, vẽ thêm
    biểu đồ FNR (tỉ lệ bỏ sót Mirai) theo từng kiến trúc bị giữ lại.
    """
    import os
    path = f"{cfg.RESULTS_DIR}/cross_architecture_mirai.csv"
    if not os.path.exists(path):
        print("[plot_mirai_fnr_if_available] Chưa có cross_architecture_mirai.csv - bỏ qua "
              "(chạy cross_architecture_test.py trước nếu muốn có biểu đồ này).")
        return

    df = pd.read_csv(path)
    fig, ax = plt.subplots(figsize=(8, 5))
    bars = ax.bar(df["target"] if "target" in df.columns else range(len(df)), df["fnr"],
                   color="#C44E52", edgecolor="white")
    for bar, val in zip(bars, df["fnr"]):
        ax.text(bar.get_x() + bar.get_width() / 2, bar.get_height() + 0.005,
                 f"{val:.2%}", ha="center", fontsize=10, fontweight="bold")
    ax.set_ylabel("False Negative Rate (Mirai)")
    ax.set_title("Tỉ lệ bỏ sót Mirai theo kiến trúc kiểm thử\n(Cross-Architecture Generalization)",
                 fontsize=12, fontweight="bold")
    ax.grid(axis="y", alpha=0.3)
    plt.tight_layout()
    out = f"{cfg.FIGURES_DIR}/05_cross_arch_mirai_fnr.png"
    plt.savefig(out, dpi=150)
    plt.close()
    print(f"[plot_mirai_fnr_if_available] Đã lưu: {out}")


def print_conclusion(df: pd.DataFrame):
    best_f1 = df.loc[df["f1_macro"].idxmax(), "model"]
    best_mcc = df.loc[df["mcc"].idxmax(), "model"]
    best_acc = df.loc[df["accuracy"].idxmax(), "model"]

    print("\n" + "=" * 60)
    print("KẾT LUẬN")
    print("=" * 60)
    print(f"  Mô hình tốt nhất theo F1-macro : {best_f1}")
    print(f"  Mô hình tốt nhất theo MCC      : {best_mcc}")
    print(f"  Mô hình tốt nhất theo Accuracy : {best_acc}")
    print("=" * 60)


if __name__ == "__main__":
    df = load_comparison_table()
    plot_metrics_comparison(df)
    plot_f1_ranking(df)
    plot_radar_chart(df)
    plot_heatmap(df)
    plot_mirai_fnr_if_available()
    print_conclusion(df)
    print(f"\nToàn bộ biểu đồ đã lưu vào: {cfg.FIGURES_DIR}/")