"""
Bộ metric đánh giá thống nhất cho cả 3 mô hình - dùng đúng các chỉ số
bài báo gốc dùng để có thể so sánh trực tiếp (Table 8).
"""

import pandas as pd
from sklearn.metrics import (
    accuracy_score, precision_score, recall_score, f1_score,
    cohen_kappa_score, matthews_corrcoef, confusion_matrix, classification_report
)


def evaluate_model(y_true, y_pred, model_name: str = "") -> dict:
    metrics = {
        "model": model_name,
        "accuracy": accuracy_score(y_true, y_pred),
        "precision_macro": precision_score(y_true, y_pred, average="macro", zero_division=0),
        "recall_macro": recall_score(y_true, y_pred, average="macro", zero_division=0),
        "f1_macro": f1_score(y_true, y_pred, average="macro", zero_division=0),
        "cohen_kappa": cohen_kappa_score(y_true, y_pred),
        "mcc": matthews_corrcoef(y_true, y_pred),
    }
    print(f"\n=== Kết quả: {model_name} ===")
    for k, v in metrics.items():
        if k != "model":
            print(f"  {k:18s}: {v:.4f}")
    return metrics


def print_full_report(y_true, y_pred, label_encoder, model_name: str = ""):
    """
    In classification_report đầy đủ theo từng lớp - quan trọng vì dữ liệu
    mất cân bằng, cần xem riêng lớp hiếm (Tsunami, Agent...).

    LƯU Ý: chỉ định rõ labels=range(len(label_encoder.classes_)) vì với
    các lớp cực hiếm (VD chỉ 2 mẫu), có thể TOÀN BỘ mẫu của lớp đó rơi vào
    tập train do làm tròn số khi chia 80/20, khiến lớp đó KHÔNG xuất hiện
    trong y_test/y_pred. Nếu không chỉ định labels, classification_report
    sẽ tự suy ra danh sách lớp từ dữ liệu thực tế (thiếu mất lớp đó) và
    báo lỗi lệch số lượng với target_names (vốn có đủ mọi lớp đã biết).
    """
    print(f"\n--- Classification report chi tiết: {model_name} ---")
    print(classification_report(
        y_true, y_pred,
        labels=range(len(label_encoder.classes_)),
        target_names=label_encoder.classes_,
        zero_division=0,
    ))


def evaluate_target_attack(y_true, y_pred, label_encoder, target_label: str, model_name: str = ""):
    """
    Đánh giá RIÊNG cho 1 loại tấn công (VD: Mirai) - đúng yêu cầu đồ án.
    Quan trọng nhất là Recall (False Negative Rate) vì bỏ sót Mirai nguy hiểm
    hơn báo động nhầm.
    """
    target_idx = list(label_encoder.classes_).index(target_label)
    mask = y_true == target_idx

    tp = ((y_pred == target_idx) & mask).sum()
    fn = ((y_pred != target_idx) & mask).sum()
    fp = ((y_pred == target_idx) & ~mask).sum()

    recall = tp / (tp + fn) if (tp + fn) > 0 else 0.0
    precision = tp / (tp + fp) if (tp + fp) > 0 else 0.0
    fnr = fn / (tp + fn) if (tp + fn) > 0 else 0.0

    print(f"\n=== Đánh giá riêng lớp '{target_label}' - {model_name} ===")
    print(f"  Tổng mẫu {target_label} trong test: {mask.sum():,}")
    print(f"  True Positive : {tp:,}")
    print(f"  False Negative: {fn:,}  (bỏ sót - QUAN TRỌNG NHẤT)")
    print(f"  False Positive: {fp:,}")
    print(f"  Recall        : {recall:.4f}")
    print(f"  Precision     : {precision:.4f}")
    print(f"  False Negative Rate: {fnr:.4f}")

    return {
        "model": model_name, "target": target_label,
        "tp": tp, "fn": fn, "fp": fp,
        "recall": recall, "precision": precision, "fnr": fnr,
    }


def results_to_dataframe(results_list) -> pd.DataFrame:
    """Gom kết quả nhiều mô hình thành 1 bảng để chèn vào báo cáo (giống Table 8)."""
    return pd.DataFrame(results_list)


def select_best_model(comparison_csv_path: str, metric: str = "f1_macro") -> str:
    df = pd.read_csv(comparison_csv_path)
    best_row = df.loc[df[metric].idxmax()]
    print(f"\n=== MÔ HÌNH ĐƯỢC ĐỀ XUẤT ĐỂ TEST ===")
    print(f"Tiêu chí lựa chọn: {metric} cao nhất")
    print(best_row.to_string())
    return best_row["model"]
