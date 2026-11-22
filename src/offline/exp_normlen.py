"""
Chuẩn hóa đặc trưng strace theo độ dài bản ghi (thử nghiệm; KHÔNG thay bộ đặc trưng chính).

Vấn đề: `strace_sem_<call>_mean` = số lần gọi / số dòng strace của Hash. Với lời gọi chỉ xuất hiện một lần (VD
set_tid_address) giá trị bằng 1/n_strace, nên cột này mã hóa độ dài bản ghi (audit: Spearman 0,61 với nghịch đảo độ dài).
Độ dài là lối tắt (lành tính ARM 16 dòng, Mirai ARM 34 dòng...). Bốn biến thể trên cùng tập cột strace dùng chung 4 kiến trúc:
  cur         như hiện tại (mean, std, max)
  share       mean_c / tổng mean (tỉ trọng lời gọi: hồ sơ tần suất bất biến độ dài) + std + max
  cnt         mean_c * n_strace (tổng số lần gọi) + std + max
  share_only  chỉ tỉ trọng
Đánh giá bằng LightGBM mặc định: family và malfam trên split chính; LOAO (giữ lại ARM, x86) cho family.
Chẩn đoán: số đặc trưng có |Spearman| > 0,8 với n_strace.

Kết quả: outputs/results/offline/normlen/{results,length_corr}.csv, summary.json
"""

import time

import numpy as np
import pandas as pd
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, metrics, report, splits, zoo

EXP = "normlen"
VARIANTS = ("cur", "share", "cnt", "share_only")
N_CI = 500


def _build(sub: pd.DataFrame, variant: str) -> pd.DataFrame:
    cols = data.feature_columns(sub.columns, "strace:common")
    X = sub[cols].astype("float64")
    mean_c = [c for c in cols if c.endswith("_mean")]
    other = [c for c in cols if c not in mean_c]
    if variant == "cur":
        return X.astype("float32")
    m = X[mean_c]
    if variant in ("share", "share_only"):
        new = m.div(m.sum(axis=1).replace(0, np.nan), axis=0).rename(columns=lambda c: c.replace("_mean", "_share"))
    else:
        new = m.mul(sub["n_strace"].astype("float64"), axis=0).rename(columns=lambda c: c.replace("_mean", "_cnt"))
    out = new if variant == "share_only" else pd.concat([new, X[other]], axis=1)
    return out.astype("float32")


def _length_corr(X: pd.DataFrame, n: pd.Series) -> int:
    r = X.rank().corrwith(n.rank())
    return int((r.abs() > 0.8).sum())


def _eval(X, y, tr, te, name, variant, task, rows):
    m = zoo.build("lgbm").fit(X[tr], y[tr])
    p = m.predict(X[te])
    labels = sorted(set(y[te]) & set(y[tr]))
    r = metrics.evaluate(y[te], p, labels)
    lo, hi = metrics.bootstrap_ci(y[te], p, n=N_CI, labels=labels)
    major = metrics.major_f1(y[te], p, labels)
    rows.append({"eval": name, "task": task, "variant": variant, "n_features": X.shape[1], "n_test": int(te.sum()),
                 "macro_f1": r["macro_f1"], "ci_lo": lo, "ci_hi": hi, "mcc": r["mcc"],
                 "macro_f1_lop_lon": None if np.isnan(major) else major})
    print(f"[normlen] {name} | {task} | {variant}: {r['macro_f1']:.3f} [{lo:.3f},{hi:.3f}]")


def run() -> dict:
    t0 = time.time()
    with threadpool_limits(limits=cfg.N_JOBS):
        df = data.aligned()
        split = splits.get_split(df)
        rows, corr = [], []
        for task in ("family", "malfam"):
            sub, y = data.task_frame(df, task)
            tr, va, te = splits.masks(sub["Hash"], split)
            for v in VARIANTS:
                X = _build(sub, v)
                if task == "family":
                    corr.append({"variant": v, "n_features": X.shape[1],
                                 "n_abs_rho_gt_0.8_with_n_strace": _length_corr(X[tr], sub.loc[tr, "n_strace"])})
                _eval(X, y, tr, te, "split chính", v, task, rows)
        sub, y = data.task_frame(df, "family")
        for arch in ("ARM", "x86"):
            sp = splits.loao(df, arch)
            tr, va, te = splits.masks(sub["Hash"], sp)
            for v in VARIANTS:
                _eval(_build(sub, v), y, tr, te, f"LOAO giữ lại {arch}", v, "family", rows)
    res = pd.DataFrame(rows)
    report.save_csv(res, EXP, "results")
    report.save_csv(pd.DataFrame(corr), EXP, "length_corr")
    out = {"results": res.round(4).to_dict("records"), "length_corr": corr, "runtime_s": round(time.time() - t0, 1),
           "caveats": ["Chỉ tập cột strace dùng chung 4 kiến trúc (strace:common), không gồm sar/pcap.",
                       "LightGBM mặc định, không chọn siêu tham số; chênh nhỏ hơn khoảng tin cậy không có ý nghĩa.",
                       "LOAO: macro-F1 tính trên các lớp có ở cả train và test."]}
    report.save_json(out, EXP, "summary")
    return out
