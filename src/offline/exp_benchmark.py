"""
T3/T6 - So sánh mô hình công bằng: cùng split theo Hash (split chính), không rò rỉ.

Cách làm:
  - 4 bài toán (family, binary, mirai, malfam) x 6 mô hình của zoo (majority, logreg,
    tree, rf, xgb, lgbm), nhóm đặc trưng 'all', siêu tham số mặc định (KHÔNG tinh chỉnh).
    Fit trên train, báo cáo trên test, ghi thêm validation.
  - Thêm lgbm trên nhóm 'repo' (tên syscall gốc như pipeline cũ) cho family để so với 'sem'.
  - Bản ghi STRACE trùng: tính lại chỉ số family sau khi bỏ các Hash test có strace_sig
    đã xuất hiện trong train (mô hình có thể "nhớ" bản ghi thay vì học hành vi).
  - Chi phí (Python trên máy trạm, KHÔNG phải thiết bị IoT): thời gian fit, kích thước
    mô hình, độ trễ dự đoán 1 mẫu (batch=1) trên 300 Hash test khác nhau.
  - Đối chiếu với kết quả cũ outputs/results/tree_models_comparison.csv.

Đầu ra outputs/results/offline/benchmark/:
  summary.csv      1 dòng / (bài toán, mô hình, nhóm đặc trưng): chỉ số test (+CI 95%),
                   val, detection (Malware dương tính), tách báo nhầm Mirai, thời gian fit,
                   best_val (macro-F1 validation cao nhất trong bài toán - chỉ để đọc bảng)
  per_class.csv    precision / recall / F1 / support từng lớp trên test
  confusion_lgbm_family.csv   ma trận nhầm lẫn (số Hash) của lgbm, family
  dedup.csv        family trước / sau khi bỏ Hash test trùng bản ghi STRACE với train
  cost.csv         fit, kích thước, độ trễ p50/p95/p99 (family)
  vs_old.csv       đối chiếu pipeline cũ
  summary.json     tóm tắt (= giá trị run() trả về) + ghi chú
Hình outputs/figures/offline/benchmark/: macro_f1_ci, confusion_lgbm_family, dedup, cost.
"""

import os
import time
import warnings

import numpy as np
import pandas as pd
from sklearn.exceptions import ConvergenceWarning
from sklearn.metrics import confusion_matrix
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, metrics, report, splits, zoo

EXP = "benchmark"
FSET = "all"
REPO_FSET = "repo"
MODELS = zoo.MODELS
N_LATENCY = 300                       # số Hash test (khác nhau) để đo độ trễ batch=1
N_WARMUP = 10                         # số lần gọi khởi động trước khi đo
OLD_CSV = os.path.join(cfg.RESULTS_DIR, "tree_models_comparison.csv")
OLD_Y_TEST = os.path.join(cfg.RESULTS_DIR, "y_test_tabular.parquet")
OLD_MAP = {"rf": "RandomForest_CW", "xgb": "XGBoost_CW", "lgbm": "LightGBM_CW"}
TASK_TITLE = {"family": "family - Lành tính + 4 họ mã độc",
              "binary": "binary - Lành tính vs Mã độc",
              "mirai": "mirai - Mirai vs Lành tính",
              "malfam": "malfam - chỉ mã độc, phân họ"}
COLOR = {"bar": "#2a78d6", "alt": "#eb6834", "third": "#1baf7a", "ink": "#52514e"}
TEST_COLS = ["accuracy", "macro_f1", "mcc", "balanced_accuracy"]
RARE = ("Gafgyt", "Generic")


# ----------------------------------------------------------------------
# Chỉ số
# ----------------------------------------------------------------------
def _common_labels(y_train, y_eval):
    """Tập lớp chung train/đánh giá và các lớp bị bỏ (chỉ có ở 1 phía)."""
    tr, ev = set(y_train), set(y_eval)
    return sorted(tr & ev), sorted(tr ^ ev)


def _macro_f1_ci(y_true, y_pred, labels, n=cfg.N_BOOTSTRAP):
    """CI 95% macro-F1 (metrics.bootstrap_ci) với hàm F1 đếm bằng bincount cho nhanh;
    cho cùng kết quả như sklearn f1_score(labels=..., average='macro', zero_division=0)."""
    k = len(labels)
    idx = {lab: i for i, lab in enumerate(labels)}
    enc = (lambda ys: np.array([idx.get(v, k) for v in ys], dtype=np.int64))   # lớp lạ -> k

    def fn(a, b):
        c = np.bincount(a.astype(np.int64) * (k + 1) + b.astype(np.int64),
                        minlength=(k + 1) ** 2).reshape(k + 1, k + 1)
        tp = np.diag(c)[:k]
        den = c[:k, :].sum(1) + c[:, :k].sum(0)
        return float(np.mean(np.where(den > 0, 2 * tp / np.maximum(den, 1), 0.0)))
    return metrics.bootstrap_ci(enc(y_true), enc(y_pred), fn=fn, n=n)


def _major_f1(y_true, y_pred, labels) -> float:
    """macro-F1 'lớp lớn': bỏ Gafgyt, Generic (mỗi lớp ~10 Hash test, 1 Hash đổi ~0,02 macro-F1).
    Thêm theo phản biện độc lập 2026-10-21. Chỉ tính trên Hash có nhãn thật thuộc các lớp còn lại."""
    major = [c for c in labels if c not in RARE]
    keep = np.isin(np.asarray(y_true, dtype=object), major)
    if len(major) == len(labels) or not keep.any():
        return np.nan
    return metrics.evaluate(np.asarray(y_true, dtype=object)[keep], np.asarray(y_pred, dtype=object)[keep],
                            major)["macro_f1"]


def _score(y_true, y_pred, labels, ci: bool = True) -> dict:
    """evaluate() trên các Hash có nhãn thật thuộc tập lớp chung (+ CI macro-F1)."""
    keep = np.isin(np.asarray(y_true, dtype=object), labels)
    y_true, y_pred = np.asarray(y_true, dtype=object)[keep], np.asarray(y_pred, dtype=object)[keep]
    res = metrics.evaluate(y_true, y_pred, labels)
    if ci:
        res["macro_f1_lo"], res["macro_f1_hi"] = _macro_f1_ci(y_true, y_pred, labels)
    return res


def _extra(task, y_true, y_pred) -> dict:
    """Detection (mọi họ != Benign là dương tính) và tách báo nhầm Mirai, khi có nghĩa."""
    out = {}
    if data.BENIGN in set(y_true):
        out.update({f"det_{k}": v for k, v in metrics.detection(y_true, y_pred).items()})
    if data.MIRAI in set(y_true):
        out.update({f"mirai_{k}": v for k, v in metrics.mirai_breakdown(y_true, y_pred).items()
                    if k != "target"})
    return out


# ----------------------------------------------------------------------
# Huấn luyện + đánh giá 1 cấu hình
# ----------------------------------------------------------------------
def _fit(name, X, y):
    """Fit, đo thời gian, ghi lại nếu logreg chưa hội tụ."""
    with warnings.catch_warnings(record=True) as w:
        warnings.simplefilter("always", ConvergenceWarning)
        t0 = time.perf_counter()
        model = zoo.build(name).fit(X, y)
        fit_s = time.perf_counter() - t0
    converged = not any(issubclass(x.category, ConvergenceWarning) for x in w)
    return model, fit_s, converged


def _latency(model, X_test, n=N_LATENCY, seed=cfg.OFFLINE_SEED) -> dict:
    """Độ trễ predict() cho 1 Hash (DataFrame 1 dòng), n Hash test khác nhau, mỗi Hash 1 lần."""
    rows = [X_test.iloc[[i]] for i in np.random.default_rng(seed).choice(len(X_test), n, replace=False)]
    for r in rows[:N_WARMUP]:
        model.predict(r)
    ms = []
    for r in rows:
        t0 = time.perf_counter()
        model.predict(r)
        ms.append((time.perf_counter() - t0) * 1000)
    return {f"latency_p{q}_ms": float(np.percentile(ms, q)) for q in (50, 95, 99)}


def _run_config(task, name, fset, xy, split):
    """Fit trên train, chấm val + test. Trả về (dòng tóm tắt, bảng từng lớp, model, dự đoán test)."""
    X, y, info = xy
    tr, va, te = splits.masks(info["Hash"], split)
    model, fit_s, converged = _fit(name, X[tr], y[tr])
    pred_va, pred_te = model.predict(X[va]), model.predict(X[te])
    labels, dropped = _common_labels(y[tr], y[te])
    res_te = _score(y[te], pred_te, labels)
    res_va = _score(y[va], pred_va, _common_labels(y[tr], y[va])[0], ci=False)
    row = {"task": task, "model": name, "fset": fset, "n_features": X.shape[1],
           "n_train": int(tr.sum()), "n_val": int(va.sum()), "n_test": int(te.sum()),
           "labels": "|".join(labels), "dropped_labels": "|".join(dropped),
           "fit_s": fit_s, "converged": converged, "size_bytes": model.size_bytes(),
           **{f"test_{k}": res_te[k] for k in TEST_COLS + ["macro_f1_lo", "macro_f1_hi"]},
           "test_macro_f1_lop_lon": _major_f1(y[te], pred_te, labels),
           **{f"val_{k}": res_va[k] for k in TEST_COLS},
           **_extra(task, y[te], pred_te)}
    pc = metrics.per_class_table(res_te).assign(task=task, model=name, fset=fset)
    print(f"[benchmark] {task:7s} {name:9s} {fset:4s} fit {fit_s:6.1f}s  "
          f"test macro-F1 {res_te['macro_f1']:.3f}  MCC {res_te['mcc']:.3f}")
    return row, pc, model, pred_te


# ----------------------------------------------------------------------
# Bản ghi STRACE trùng giữa train và test (family)
# ----------------------------------------------------------------------
def _dedup_keep(df, info, split):
    """Mask trên tập test: True = strace_sig KHÔNG xuất hiện trong train của bài toán."""
    sig = info["Hash"].map(df.set_index("Hash")["strace_sig"])
    tr, _, te = splits.masks(info["Hash"], split)
    return ~sig[te].isin(set(sig[tr])).to_numpy()


def _dedup_table(preds, y_test, info_test, keep, y_train):
    rows = []
    removed = pd.crosstab(info_test["Arch"].to_numpy()[~keep], y_test[~keep])
    for (name, fset), pred in preds.items():
        labels, dropped = _common_labels(y_train, y_test[keep])
        full = _score(y_test, pred, _common_labels(y_train, y_test)[0], ci=False)
        dd = _score(y_test[keep], pred[keep], labels)
        rows.append({"model": name, "fset": fset, "n_test": len(y_test), "n_test_dedup": int(keep.sum()),
                     "n_removed": int((~keep).sum()), "labels_dedup": "|".join(labels),
                     "dropped_labels": "|".join(dropped),
                     "macro_f1_full": full["macro_f1"], "mcc_full": full["mcc"],
                     "macro_f1_dedup": dd["macro_f1"], "macro_f1_dedup_lo": dd["macro_f1_lo"],
                     "macro_f1_dedup_hi": dd["macro_f1_hi"], "mcc_dedup": dd["mcc"],
                     "accuracy_dedup": dd["accuracy"],
                     **{f"support_dedup_{k}": v["support"] for k, v in dd["per_class"].items()},
                     **{f"f1_dedup_{k}": v["f1"] for k, v in dd["per_class"].items()}})
    return pd.DataFrame(rows), removed


def _mark_best_val(summary: pd.DataFrame) -> pd.DataFrame:
    """Đánh dấu mô hình có macro-F1 VALIDATION cao nhất mỗi bài toán (nhóm 'all'; hòa thì đánh dấu cả).
    Chỉ để đọc bảng - việc chọn mô hình không dựa vào test."""
    main = summary["fset"] == FSET
    best = summary[main].groupby("task")["val_macro_f1"].transform("max")
    summary["best_val"] = False
    summary.loc[main, "best_val"] = np.isclose(summary.loc[main, "val_macro_f1"], best)
    return summary


# ----------------------------------------------------------------------
# Đối chiếu pipeline cũ
# ----------------------------------------------------------------------
def _old_test_info() -> dict:
    if not os.path.exists(OLD_Y_TEST):
        return {}
    counts = pd.read_parquet(OLD_Y_TEST).iloc[:, 0].value_counts()
    return {"old_n_test": int(counts.sum()), "old_n_classes_in_test": int(len(counts)),
            "old_smallest_class_support": int(counts.min())}


def _vs_old(summary: pd.DataFrame, split_id: str) -> pd.DataFrame:
    old = pd.read_csv(OLD_CSV).set_index("model")
    new = summary[(summary["task"] == "family") & (summary["fset"] == FSET)].set_index("model")
    info = _old_test_info()
    rows = []
    for name, old_name in OLD_MAP.items():
        o, n = old.loc[old_name], new.loc[name]
        rows.append({"model": name, "old_model": old_name,
                     "old_accuracy": o["accuracy"], "old_macro_f1": o["f1_macro"], "old_mcc": o["mcc"],
                     # giả định lớp Tsunami (1 Hash trong test cũ) có F1 = 0 -> trung bình 5 lớp còn lại
                     "old_macro_f1_5cls_if_tsunami0": o["f1_macro"] * 6 / 5,
                     "new_accuracy": n["test_accuracy"], "new_macro_f1": n["test_macro_f1"],
                     "new_macro_f1_lo": n["test_macro_f1_lo"], "new_macro_f1_hi": n["test_macro_f1_hi"],
                     "new_mcc": n["test_mcc"], "diff_macro_f1": n["test_macro_f1"] - o["f1_macro"],
                     "new_n_test": int(n["n_test"]), "new_n_classes": len(n["labels"].split("|")),
                     "new_split_id": split_id, **info})
    return pd.DataFrame(rows)


# ----------------------------------------------------------------------
# Hình
# ----------------------------------------------------------------------
def _n(x) -> str:
    """Số nguyên kiểu Việt Nam: 3.405"""
    return f"{int(x):,}".replace(",", ".")


def _model_label(model, fset):
    return model if fset == FSET else f"{model} ({fset})"


def _fig_macro_f1(summary):
    fig, axes = report.new_fig(13, 8, nrows=2, ncols=2, sharex=True)
    for ax, task in zip(axes.ravel(), data.TASKS):
        s = summary[summary["task"] == task].iloc[::-1]
        ylab = [_model_label(m, f) for m, f in zip(s["model"], s["fset"])]
        f1 = s["test_macro_f1"].to_numpy()
        err = np.vstack([f1 - s["test_macro_f1_lo"], s["test_macro_f1_hi"] - f1])
        colors = [COLOR["alt"] if f != FSET else COLOR["bar"] for f in s["fset"]]
        ax.barh(ylab, f1, color=colors, height=0.6, xerr=err, ecolor=COLOR["ink"], capsize=3)
        for i, (v, hi) in enumerate(zip(f1, s["test_macro_f1_hi"])):
            ax.text(hi + 0.01, i, f"{v:.3f}", va="center", fontsize=9, color=COLOR["ink"])
        n = int(s["n_test"].iloc[0])
        ax.set_title(f"{TASK_TITLE[task]} (test {_n(n)} Hash)", fontsize=11)
        ax.set_xlim(0, 1.12)
        ax.grid(axis="x", alpha=0.3)
    for ax in axes[1]:
        ax.set_xlabel("macro-F1 trên tập test (thanh lỗi = CI 95% bootstrap theo Hash)")
    fig.suptitle("So sánh mô hình - split chính theo Hash, đặc trưng 'all' (cam: lgbm trên tên syscall gốc 'repo')",
                 fontsize=12)
    fig.tight_layout()
    return report.save_fig(fig, EXP, "macro_f1_ci")


def _fig_confusion(cm: pd.DataFrame):
    norm = cm.div(cm.sum(1).replace(0, 1), axis=0)
    fig, ax = report.new_fig(7.5, 6)
    im = ax.imshow(norm.to_numpy(), cmap="Blues", vmin=0, vmax=1)
    for i in range(len(norm)):
        for j in range(len(norm)):
            v = norm.iat[i, j]
            ax.text(j, i, f"{v:.1%}\n({_n(cm.iat[i, j])})", ha="center", va="center", fontsize=9,
                    color="white" if v > 0.6 else "#0b0b0b")
    ax.set_xticks(range(len(norm)), norm.columns, rotation=30, ha="right")
    ax.set_yticks(range(len(norm)), norm.index)
    ax.set_xlabel("Nhãn dự đoán")
    ax.set_ylabel("Nhãn thật")
    ax.set_title("Ma trận nhầm lẫn (chuẩn hóa theo hàng = recall)\nLightGBM, bài toán family, tập test")
    fig.colorbar(im, ax=ax, fraction=0.046, label="Tỉ lệ trong nhãn thật")
    return report.save_fig(fig, EXP, "confusion_lgbm_family")


def _fig_dedup(dd: pd.DataFrame):
    fig, ax = report.new_fig(9, 4.8)
    lab = [_model_label(m, f) for m, f in zip(dd["model"], dd["fset"])]
    x = np.arange(len(dd))
    ax.bar(x - 0.2, dd["macro_f1_full"], 0.38, color=COLOR["bar"], label=f"Toàn bộ test ({_n(dd['n_test'].iloc[0])} Hash)")
    err = np.vstack([dd["macro_f1_dedup"] - dd["macro_f1_dedup_lo"], dd["macro_f1_dedup_hi"] - dd["macro_f1_dedup"]])
    ax.bar(x + 0.2, dd["macro_f1_dedup"], 0.38, color=COLOR["alt"], yerr=err, ecolor=COLOR["ink"], capsize=3,
           label=f"Bỏ Hash trùng bản ghi STRACE với train (còn {_n(dd['n_test_dedup'].iloc[0])} Hash)")
    ax.set_xticks(x, lab, rotation=20)
    ax.set_ylim(0, 1.3)
    ax.set_ylabel("macro-F1 trên test")
    ax.set_title("Ảnh hưởng của bản ghi STRACE trùng giữa train và test - bài toán family")
    ax.legend(loc="upper left", fontsize=9)
    ax.grid(axis="y", alpha=0.3)
    return report.save_fig(fig, EXP, "dedup")


def _fig_cost(cost: pd.DataFrame):
    fig, axes = report.new_fig(15, 4.6, ncols=3)
    lab = [_model_label(m, f) for m, f in zip(cost["model"], cost["fset"])]
    x = np.arange(len(cost))
    axes[0].bar(x, cost["fit_s"], color=COLOR["bar"])
    axes[0].set_ylabel("Thời gian fit (giây)")
    axes[0].set_title(f"Thời gian huấn luyện ({cfg.N_JOBS} luồng)")
    axes[1].bar(x, cost["size_bytes"] / 1024, color=COLOR["bar"])
    axes[1].set_yscale("log")
    axes[1].set_ylabel("Kích thước mô hình (KB, thang log)")
    axes[1].set_title("Kích thước mô hình")
    for k, (q, c) in enumerate([(50, COLOR["bar"]), (95, COLOR["alt"]), (99, COLOR["third"])]):
        axes[2].bar(x + (k - 1) * 0.27, cost[f"latency_p{q}_ms"], 0.26, color=c, label=f"p{q}")
    axes[2].set_yscale("log")
    axes[2].set_ylabel("Độ trễ dự đoán 1 Hash (ms, thang log)")
    axes[2].set_title(f"Độ trễ batch=1 ({N_LATENCY} Hash test)")
    axes[2].legend(fontsize=9)
    for ax in axes:
        ax.set_xticks(x, lab, rotation=30, ha="right")
        ax.grid(axis="y", alpha=0.3)
    fig.suptitle("Chi phí trên máy trạm (Python trên máy trạm, KHÔNG phải thiết bị IoT) - bài toán family",
                 fontsize=12)
    fig.tight_layout()
    return report.save_fig(fig, EXP, "cost")


# ----------------------------------------------------------------------
def run() -> dict:
    # giới hạn cả luồng BLAS/OpenMP (logreg dùng BLAS đa luồng) theo cfg.N_JOBS - máy dùng chung
    with threadpool_limits(limits=cfg.N_JOBS):
        return _run()


def _run() -> dict:
    t_start = time.time()
    df = data.aligned()
    split = splits.get_split(df)
    rows, per_class, cost, preds = [], [], [], {}
    configs = [(t, m, FSET) for t in data.TASKS for m in MODELS] + [("family", "lgbm", REPO_FSET)]
    xy_cache = {}
    for task, name, fset in configs:
        if (task, fset) not in xy_cache:
            xy_cache[(task, fset)] = data.get_xy(df, task, fset)
        xy = xy_cache[(task, fset)]
        row, pc, model, pred_te = _run_config(task, name, fset, xy, split)
        rows.append(row)
        per_class.append(pc)
        if task == "family":
            X, y, info = xy
            te = splits.masks(info["Hash"], split)[2]
            preds[(name, fset)] = pred_te
            cost.append({"model": name, "fset": fset, "fit_s": row["fit_s"],
                         "size_bytes": row["size_bytes"], **_latency(model, X[te])})
            if name == "lgbm" and fset == FSET:
                cm_labels = row["labels"].split("|")
                cm = pd.DataFrame(confusion_matrix(y[te], pred_te, labels=cm_labels),
                                  index=cm_labels, columns=cm_labels)
    summary = _mark_best_val(pd.DataFrame(rows))
    per_class = pd.concat(per_class, ignore_index=True)[
        ["task", "model", "fset", "label", "precision", "recall", "f1", "support"]]
    cost = pd.DataFrame(cost).assign(env="Python trên máy trạm, không phải thiết bị IoT",
                                     input="DataFrame 1 dòng, predict() trả nhãn")

    # Bản ghi STRACE trùng (family)
    _, y, info = xy_cache[("family", FSET)]
    tr, _, te = splits.masks(info["Hash"], split)
    keep = _dedup_keep(df, info, split)
    dedup, removed = _dedup_table(preds, y[te], info[te].reset_index(drop=True), keep, y[tr])

    vs_old = _vs_old(summary, split["split_id"])

    report.save_csv(summary, EXP, "summary")
    report.save_csv(per_class, EXP, "per_class")
    report.save_csv(cm.rename_axis("true").reset_index(), EXP, "confusion_lgbm_family")
    report.save_csv(dedup, EXP, "dedup")
    report.save_csv(cost, EXP, "cost")
    report.save_csv(vs_old, EXP, "vs_old")
    figs = [_fig_macro_f1(summary), _fig_confusion(cm), _fig_dedup(dedup), _fig_cost(cost)]

    main = summary[summary["fset"] == FSET]
    lgbm_fam = main[(main["task"] == "family") & (main["model"] == "lgbm")].iloc[0]
    repo = summary[summary["fset"] == REPO_FSET].iloc[0]
    dd_lgbm = dedup[(dedup["model"] == "lgbm") & (dedup["fset"] == FSET)].iloc[0]
    out = {
        "split_id": split["split_id"], "fset": FSET,
        "test": {t: {m: {"macro_f1": round(r["test_macro_f1"], 4), "mcc": round(r["test_mcc"], 4),
                         "macro_f1_lop_lon": (round(r["test_macro_f1_lop_lon"], 4)
                                              if pd.notna(r["test_macro_f1_lop_lon"]) else None)}
                     for m, r in main[main["task"] == t].set_index("model").iterrows()}
                 for t in data.TASKS},
        "mirai_breakdown_lgbm": {
            t: {k: int(r[f"mirai_{k}"]) for k in ("tp", "fn", "fp_benign", "fp_other_family")}
            for t, r in main[main["model"] == "lgbm"].set_index("task").iterrows()
            if pd.notna(r.get("mirai_tp"))},
        "best_by_val": {t: g.loc[g["best_val"], "model"].tolist() for t, g in main.groupby("task", sort=False)},
        "lgbm_family_ci": [round(lgbm_fam["test_macro_f1_lo"], 4), round(lgbm_fam["test_macro_f1_hi"], 4)],
        "lgbm_family_repo": {"macro_f1": round(repo["test_macro_f1"], 4), "mcc": round(repo["test_mcc"], 4)},
        "dedup_lgbm_family": {"n_removed": int(dd_lgbm["n_removed"]), "n_test_dedup": int(dd_lgbm["n_test_dedup"]),
                              "macro_f1_dedup": round(dd_lgbm["macro_f1_dedup"], 4),
                              "mcc_dedup": round(dd_lgbm["mcc_dedup"], 4)},
        "dedup_removed_by_arch": {a: {k: int(v) for k, v in r.items()} for a, r in removed.iterrows()},
        "old_lightgbm_cw_macro_f1": float(vs_old.set_index("model").loc["lgbm", "old_macro_f1"]),
        "logreg_not_converged": summary.loc[~summary["converged"], "task"].tolist(),
        "seconds": round(time.time() - t_start, 1),
    }
    report.save_json({**out, "figures": figs,
                      "notes": {"cost": "Python trên máy trạm (n_jobs=%d), KHÔNG phải thiết bị IoT" % cfg.N_JOBS,
                                "hyperparams": "cấu hình mặc định của zoo, không tinh chỉnh",
                                "lop_lon": "test_macro_f1_lop_lon = macro-F1 bỏ Gafgyt, Generic (~10 Hash test mỗi lớp); "
                                           "chênh lệch macro-F1 đầy đủ giữa mô hình (VD xgb vs lgbm) nằm trong CI - "
                                           "xem exp_robust (phản biện độc lập 2026-10-21).",
                                "vs_old": "pipeline cũ điền mean trên toàn bộ dữ liệu trước khi chia, "
                                          "split chỉ phân tầng theo nhãn, có 7 lớp (gồm Agent, Tsunami); "
                                          "tập test khác split chính."}}, EXP, "summary")
    return out
