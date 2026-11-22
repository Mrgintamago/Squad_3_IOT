"""
Chỉ số đánh giá cho pipeline offline. Đơn vị đánh giá là 1 Hash (1 lần chạy).

- evaluate: accuracy, macro-F1, MCC, balanced accuracy + chỉ số từng lớp (kèm support)
- major_f1: macro-F1 "lớp lớn" (bỏ Gafgyt, Generic) - định nghĩa chung cho mọi thí nghiệm
- detection: góc nhìn "có phải mã độc không" (Malware = dương tính): TPR, FPR, precision
- mirai_breakdown: tách báo nhầm Mirai thành "lành tính bị báo" và "họ khác bị nhầm"
- bootstrap_ci: khoảng tin cậy 95% bằng lấy mẫu lại theo Hash
- threshold_at_fpr: ngưỡng điểm để FPR trên mẫu âm (lành tính) <= mục tiêu
- ks_by_column: thống kê KS từng đặc trưng giữa 2 bảng (bỏ NaN, NaN nếu một phía rỗng)
- agreement: tỉ lệ dự đoán giống nhau giữa 2 bảng theo khóa (tổng thể hoặc tách theo nhóm)
"""

import numpy as np
import pandas as pd
from scipy.stats import ks_2samp
from sklearn.metrics import (accuracy_score, balanced_accuracy_score, f1_score,
                             matthews_corrcoef, precision_recall_fscore_support)

import config as cfg

BENIGN = "Benign"
RARE = ("Gafgyt", "Generic")   # mỗi lớp ~10 Hash test: 1 Hash đổi ~0,02 macro-F1


def evaluate(y_true, y_pred, labels=None) -> dict:
    y_true, y_pred = np.asarray(y_true, dtype=object), np.asarray(y_pred, dtype=object)
    labels = sorted(set(y_true)) if labels is None else list(labels)
    p, r, f, s = precision_recall_fscore_support(y_true, y_pred, labels=labels, zero_division=0)
    return {
        "n": int(len(y_true)),
        "accuracy": float(accuracy_score(y_true, y_pred)),
        "macro_f1": float(f1_score(y_true, y_pred, labels=labels, average="macro", zero_division=0)),
        "mcc": float(matthews_corrcoef(y_true, y_pred)),
        "balanced_accuracy": float(balanced_accuracy_score(y_true, y_pred)),
        "per_class": {lab: {"precision": float(p[i]), "recall": float(r[i]), "f1": float(f[i]),
                            "support": int(s[i])} for i, lab in enumerate(labels)},
    }


def major_f1(y_true, y_pred, labels, rare=RARE) -> float:
    """macro-F1 "lớp lớn": bỏ các lớp hiếm khỏi CẢ danh sách lớp lẫn tập Hash (chỉ giữ Hash có nhãn thật
    thuộc lớp lớn). Hash lớp lớn bị đoán thành lớp hiếm vẫn tính là bỏ sót. NaN nếu không có lớp hiếm."""
    y_true, y_pred = np.asarray(y_true, dtype=object), np.asarray(y_pred, dtype=object)
    major = [c for c in labels if c not in rare]
    keep = np.isin(y_true, major)
    if len(major) == len(labels) or not keep.any():
        return float("nan")
    return evaluate(y_true[keep], y_pred[keep], major)["macro_f1"]


def per_class_table(result: dict) -> pd.DataFrame:
    return pd.DataFrame(result["per_class"]).T.rename_axis("label").reset_index()


def detection(y_true, y_pred) -> dict:
    """Malware (mọi nhãn khác Benign) là dương tính. Dùng được cho nhãn họ hoặc nhãn nhị phân."""
    t = np.asarray(y_true, dtype=object) != BENIGN
    p = np.asarray(y_pred, dtype=object) != BENIGN
    tp, fp = int((t & p).sum()), int((~t & p).sum())
    fn, tn = int((t & ~p).sum()), int((~t & ~p).sum())
    return {"tp": tp, "fp": fp, "fn": fn, "tn": tn,
            "tpr": tp / max(tp + fn, 1), "fpr": fp / max(fp + tn, 1),
            "precision": tp / max(tp + fp, 1)}


def mirai_breakdown(y_true, y_pred, target: str = cfg.TARGET_ATTACK) -> dict:
    t, p = np.asarray(y_true, dtype=object), np.asarray(y_pred, dtype=object)
    is_t, pred_t = t == target, p == target
    tp, fn = int((is_t & pred_t).sum()), int((is_t & ~pred_t).sum())
    fp_benign = int((pred_t & (t == BENIGN)).sum())
    fp_other = int((pred_t & ~is_t & (t != BENIGN)).sum())
    return {"target": target, "tp": tp, "fn": fn, "fp_benign": fp_benign, "fp_other_family": fp_other,
            "recall": tp / max(tp + fn, 1), "precision": tp / max(tp + fp_benign + fp_other, 1)}


def bootstrap_ci(y_true, y_pred, fn=None, n: int = cfg.N_BOOTSTRAP, seed: int = cfg.OFFLINE_SEED,
                 labels=None):
    """(thấp, cao) của khoảng tin cậy 95%; mặc định cho macro-F1 trên tập nhãn cố định."""
    y_true, y_pred = np.asarray(y_true, dtype=object), np.asarray(y_pred, dtype=object)
    labels = sorted(set(y_true)) if labels is None else list(labels)
    rng = np.random.default_rng(seed)
    idx = rng.integers(0, len(y_true), size=(n, len(y_true)))
    if fn is None:
        # macro-F1 vector hóa (cùng giá trị với sklearn f1_score(labels=..., average='macro', zero_division=0)):
        # nhãn ngoài `labels` gộp vào 1 lớp phụ, chỉ góp vào mẫu số (fp/fn) của các lớp trong `labels`.
        k = len(labels)
        code = {lab: i for i, lab in enumerate(labels)}
        yt = np.array([code.get(v, k) for v in y_true])
        yp = np.array([code.get(v, k) for v in y_pred])
        vals = np.empty(n)
        for r, i in enumerate(idx):
            m = np.bincount(yt[i] * (k + 1) + yp[i], minlength=(k + 1) ** 2).reshape(k + 1, k + 1)
            tp = np.diag(m)[:k]
            den = m[:, :k].sum(axis=0) + m[:k, :].sum(axis=1)
            vals[r] = np.mean(np.divide(2.0 * tp, den, out=np.zeros(k), where=den > 0))
    else:
        vals = np.array([fn(y_true[i], y_pred[i]) for i in idx])
    return float(np.percentile(vals, 2.5)), float(np.percentile(vals, 97.5))


def threshold_at_fpr(neg_scores, target_fpr: float = cfg.TARGET_FPR) -> float:
    """Ngưỡng τ (cảnh báo khi điểm > τ) sao cho tỉ lệ mẫu âm vượt τ <= target_fpr."""
    neg = np.sort(np.asarray(neg_scores, dtype=float))
    if len(neg) == 0:
        return 0.5
    k = int(np.floor(target_fpr * len(neg)))       # được phép tối đa k mẫu âm vượt ngưỡng
    return float(neg[len(neg) - k - 1]) if k < len(neg) else float(neg[0]) - 1e-9


def flat(result: dict, prefix: str = "") -> dict:
    """Bỏ per_class để ghi 1 dòng tóm tắt vào bảng."""
    return {f"{prefix}{k}": v for k, v in result.items() if k != "per_class"}


def ks_by_column(a: pd.DataFrame, b: pd.DataFrame, cols) -> pd.Series:
    """Thống kê KS (2 phía) từng cột trong cols giữa a và b, bỏ NaN; NaN nếu một phía rỗng.
    Giữ nguyên thứ tự cols; Series tên "ks" để gộp thẳng vào bảng."""
    vals = []
    for c in cols:
        x, y = a[c].dropna(), b[c].dropna()
        vals.append(np.nan if x.empty or y.empty else float(ks_2samp(x, y).statistic))
    return pd.Series(vals, index=list(cols), name="ks", dtype=float)


def agreement(a: pd.DataFrame, b: pd.DataFrame, keys, col: str = "pred", by=None) -> pd.DataFrame:
    """Tỉ lệ dự đoán giống nhau trên các dòng cùng khóa (ghép trong, bỏ dòng chỉ có một phía).
    by=None -> 1 dòng n, n_agree, rate; by=[cột trong keys] -> 1 dòng mỗi nhóm, sắp theo by."""
    keys = list(keys)
    merged = a[keys + [col]].merge(b[keys + [col]], on=keys, suffixes=("_a", "_b"))
    merged["same"] = merged[f"{col}_a"] == merged[f"{col}_b"]
    if by is None:
        n, n_agree = len(merged), int(merged["same"].sum())
        rate = n_agree / n if n else np.nan
        return pd.DataFrame({"n": [n], "n_agree": [n_agree], "rate": [rate]},
                            columns=["n", "n_agree", "rate"])
    by = list(by)
    g = merged.groupby(by, sort=True).agg(n=("same", "size"),
                                          n_agree=("same", "sum")).reset_index()
    g["rate"] = g["n_agree"] / g["n"]
    return g[by + ["n", "n_agree", "rate"]]
