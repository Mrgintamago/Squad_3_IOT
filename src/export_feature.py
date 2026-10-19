"""
Xuất TOÀN BỘ danh sách đặc trưng (feature) mà mô hình đã sử dụng ra file
text, phân nhóm theo nguồn (SAR/PCAP/STRACE) và theo loại thống kê
(_mean/_std/_max) - dùng để đính kèm phụ lục báo cáo hoặc đối chiếu khi
phân tích SHAP.

Đọc trực tiếp từ outputs/results/X_test_tabular.parquet (đúng tập cột thật
đã đưa vào mô hình, đã qua sanitize tên cột) - không suy đoán.

Chạy SAU KHI đã có train_tree_models.py:
    python export_feature_list.py
"""

import re
from collections import defaultdict

import pandas as pd

import config as cfg


def classify_feature(col: str) -> str:
    """Phân loại 1 tên cột về nguồn gốc (sar/pcap/strace) dựa trên tiền tố
    được gắn trong lúc tổng hợp (xem aggregate_by_hash() trong data_loader.py)."""
    if col.startswith("sar_"):
        return "SAR"
    if col.startswith("pcap_"):
        return "PCAP"
    if col.startswith("strace_"):
        return "STRACE"
    return "KHÁC"


def classify_stat(col: str) -> str:
    """Phân loại theo loại thống kê tổng hợp (mean/std/max)."""
    if col.endswith("_mean"):
        return "mean"
    if col.endswith("_std"):
        return "std"
    if col.endswith("_max"):
        return "max"
    return "khác"


def export_feature_list():
    X_test = pd.read_parquet(f"{cfg.RESULTS_DIR}/X_test_tabular.parquet")
    columns = X_test.columns.tolist()

    by_source = defaultdict(list)
    for col in columns:
        by_source[classify_feature(col)].append(col)

    lines = []
    lines.append("DANH SÁCH ĐẶC TRƯNG (FEATURES) MÔ HÌNH SỬ DỤNG")
    lines.append("=" * 70)
    lines.append(f"Tổng số đặc trưng: {len(columns)}")
    lines.append("")

    for source in ["SAR", "PCAP", "STRACE", "KHÁC"]:
        cols = by_source.get(source, [])
        if not cols:
            continue
        lines.append(f"--- Nguồn: {source} ({len(cols)} đặc trưng) ---")

        stat_counts = defaultdict(int)
        for c in cols:
            stat_counts[classify_stat(c)] += 1
        stat_summary = ", ".join(f"{k}={v}" for k, v in stat_counts.items())
        lines.append(f"  (Phân theo thống kê: {stat_summary})")
        lines.append("")

        for i, col in enumerate(sorted(cols), start=1):
            lines.append(f"  [{i:4d}] {col}")
        lines.append("")

    out_path = f"{cfg.RESULTS_DIR}/feature_list.txt"
    with open(out_path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))

    print(f"[export_feature_list] Đã xuất {len(columns)} đặc trưng ra: {out_path}")
    print(f"  Phân bố theo nguồn: " +
          ", ".join(f"{k}={len(v)}" for k, v in by_source.items()))

    return out_path


if __name__ == "__main__":
    export_feature_list()