"""
Độ vững của kết quả family / malfam (theo phản biện độc lập, docs/review/phan_bien_doc_lap_offline.md):
macro-F1 dao động bao nhiêu, và xử lý mất cân bằng lớp có giúp không.

Cách làm (KHÔNG mở tập test - chỉ dùng train + val của split chính):
  - CV phân tầng N_FOLDS phần trên train+val (splits.kfold). Mỗi cấu hình học trên phần train của fold,
    chấm trên phần còn lại -> trung bình ± độ lệch qua các fold, và hiệu GHÉP CẶP so với cấu hình gốc
    (lgbm cân bằng lớp) trên cùng fold.
  - Chỉ số: macro-F1 trên mọi lớp của bài toán, macro-F1 "lớp lớn" (bỏ Gafgyt, Generic - mỗi lớp
    chỉ 10-12 Hash trong test nên 1 Hash đổi ~0,02 macro-F1), F1 từng lớp.
  - Cấu hình (family, lgbm ROBUST_KW nếu không ghi khác):
      can_bang      class_weight='balanced' (như zoo - cấu hình gốc)
      khong_trong_so không cân bằng lớp
      can_bang_sqrt trọng số = căn bậc hai trọng số cân bằng
      lap_mau       lặp lại (oversample) lớp hiếm tới >= OVERSAMPLE_MIN Hash, không trọng số
      nguong_lop    cân bằng + hệ số nhân xác suất theo lớp, chọn trên 1 phần tách ra TỪ train của fold
      xgb           xgboost cân bằng (zoo)
      k_sao         lgbm cân bằng trên K* đặc trưng của exp_select (nếu có selected_features.json)
      gop_khac      gộp Gafgyt + Generic thành 1 lớp "Khác" (bài toán 4 lớp)
    malfam: can_bang, khong_trong_so.

Đầu ra outputs/results/offline/robust/:
  folds.csv        1 dòng / (bài toán, cấu hình, fold): macro-F1, macro-F1 lớp lớn, F1 từng lớp
  summary.csv      trung bình ± độ lệch theo (bài toán, cấu hình)
  paired.csv       hiệu ghép cặp so với can_bang: trung bình, độ lệch, số fold tốt hơn
  class_counts.csv số Hash từng lớp theo train / val / test (để đọc mức mất cân bằng)
  summary.json     = giá trị run() trả về + caveats
Hình outputs/figures/offline/robust/: macro_f1_folds, per_class_f1.
"""

import json
import os
import time

import numpy as np
import pandas as pd
from sklearn.model_selection import train_test_split
from sklearn.utils.class_weight import compute_sample_weight
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, metrics, report, splits, zoo

EXP = "robust"
N_FOLDS = 5
# lr 0.1 + min_child_samples 5: ổn định cả khi KHÔNG cân bằng lớp (lr 0.2 không trọng số bị phân kỳ)
ROBUST_KW = {"n_estimators": 200, "learning_rate": 0.1}
MIN_CHILD = 5
RARE = ("Gafgyt", "Generic")
OTHER = "Khác"
OVERSAMPLE_MIN = 500
THR_GRID = [0.25, 0.5, 1, 2, 4, 8, 16]
BASE = "can_bang"
SELECT_PATH = os.path.join(cfg.OFFLINE_RESULTS_DIR, "select", "selected_features.json")
FAMILY_CONFIGS = ["can_bang", "khong_trong_so", "can_bang_sqrt", "lap_mau", "nguong_lop", "xgb", "k_sao",
                  "gop_khac"]
MALFAM_CONFIGS = ["can_bang", "khong_trong_so"]


# ----------------------------------------------------------------------
# Huấn luyện theo cấu hình
# ----------------------------------------------------------------------
def _weights(name, y):
    w = compute_sample_weight("balanced", y)
    return {"can_bang": w, "can_bang_sqrt": np.sqrt(w), "nguong_lop": w}.get(name)


def _fit(name, X, y, seed):
    """Mô hình đã học + hàm dự đoán (nhãn chuỗi) cho 1 cấu hình."""
    if name == "xgb":
        m = zoo.build("xgb").fit(X, y)
        return m.predict, m
    if name == "lap_mau":
        rng = np.random.default_rng(seed)
        idx = np.concatenate([ix if len(ix) >= OVERSAMPLE_MIN else rng.choice(ix, OVERSAMPLE_MIN)
                              for ix in (np.flatnonzero(y == c) for c in np.unique(y))])
        X, y = X.iloc[idx], y[idx]
    m = zoo.build("lgbm", **ROBUST_KW)
    m.est.set_params(class_weight=None, min_child_samples=MIN_CHILD)   # trọng số truyền qua sample_weight
    y_enc = m.le.fit_transform(np.asarray(y, dtype=object))
    m.est.fit(X, y_enc, sample_weight=_weights(name, y))
    return m.predict, m


def _class_scale(model, X_in, y_in, labels):
    """Hệ số nhân xác suất từng lớp (dò từng lớp trên THR_GRID) để macro-F1 trên phần tách ra lớn nhất."""
    P, cls = model.predict_proba(X_in), np.array(model.classes_, dtype=object)
    s = np.ones(len(cls))

    def f1(scale):
        return metrics.evaluate(y_in, cls[np.argmax(P * scale, axis=1)], labels)["macro_f1"]
    best = f1(s)
    for _ in range(2):                            # 2 vòng dò tọa độ
        for i in range(len(cls)):
            for g in THR_GRID:
                t = s.copy()
                t[i] = g
                v = f1(t)
                if v > best + 1e-9:
                    best, s = v, t
    return s


def _predict(name, X_tr, y_tr, X_ev, labels, seed):
    if name != "nguong_lop":
        return _fit(name, X_tr, y_tr, seed)[0](X_ev)
    # chọn hệ số trên 20% tách ra từ train của fold, rồi học lại trên toàn bộ train của fold
    a, b = train_test_split(np.arange(len(y_tr)), test_size=0.2, random_state=seed, stratify=y_tr)
    _, m_in = _fit(name, X_tr.iloc[a], y_tr[a], seed)
    scale = _class_scale(m_in, X_tr.iloc[b], y_tr[b], labels)
    _, m = _fit(name, X_tr, y_tr, seed)
    return np.array(m.classes_, dtype=object)[np.argmax(m.predict_proba(X_ev) * scale, axis=1)]


# ----------------------------------------------------------------------
# Chấm điểm
# ----------------------------------------------------------------------
def _scores(y_true, y_pred, labels) -> dict:
    res = metrics.evaluate(y_true, y_pred, labels)
    major = [c for c in labels if c not in RARE + (OTHER,)]
    return {"macro_f1": res["macro_f1"],
            "macro_f1_lop_lon": metrics.evaluate(y_true, y_pred, major)["macro_f1"],
            **{f"f1_{c}": v["f1"] for c, v in res["per_class"].items()},
            **{f"n_{c}": v["support"] for c, v in res["per_class"].items()}}


def _kstar_cols(columns) -> list:
    if not os.path.exists(SELECT_PATH):
        return []
    with open(SELECT_PATH, encoding="utf-8") as f:
        return [c for c in json.load(f)["selected_features"] if c in columns]


def _cv(task, configs, X, y, kcols) -> list:
    rows = []
    for k, (a, b) in enumerate(splits.kfold(y, N_FOLDS)):
        t = time.time()
        for name in configs:
            if name == "k_sao" and not kcols:
                continue
            Xc = X[kcols] if name == "k_sao" else X
            yy = np.where(np.isin(y, RARE), OTHER, y) if name == "gop_khac" else y
            labels = sorted(set(yy))
            pred = _predict("can_bang" if name in ("k_sao", "gop_khac") else name,
                            Xc.iloc[a], yy[a], Xc.iloc[b], labels, cfg.OFFLINE_SEED + k)
            rows.append({"task": task, "config": name, "fold": k, **_scores(yy[b], pred, labels)})
        print(f"[robust] {task} fold {k + 1}/{N_FOLDS} ({time.time() - t:.0f}s)")
    return rows


def _summary(folds: pd.DataFrame) -> pd.DataFrame:
    cols = [c for c in folds.columns if c.startswith(("macro_f1", "f1_"))]
    g = folds.groupby(["task", "config"], sort=False)[cols]
    return g.mean().add_suffix("_mean").join(g.std(ddof=1).add_suffix("_std")).reset_index()


def _paired(folds: pd.DataFrame) -> pd.DataFrame:
    rows = []
    for task, g in folds.groupby("task", sort=False):
        base = g[g["config"] == BASE].set_index("fold")
        for name, h in g.groupby("config", sort=False):
            if name == BASE:
                continue
            h = h.set_index("fold")
            for col in ("macro_f1", "macro_f1_lop_lon"):
                d = (h[col] - base[col]).dropna()
                rows.append({"task": task, "config": name, "metric": col, "diff_mean": d.mean(),
                             "diff_std": d.std(ddof=1), "n_fold_tot_hon": int((d > 0).sum()), "n_fold": len(d),
                             "note": "gop_khac: macro_f1 tính trên 4 lớp, không so trực tiếp" if
                             name == "gop_khac" and col == "macro_f1" else ""})
    return pd.DataFrame(rows)


def _class_counts(df, split) -> pd.DataFrame:
    rows = []
    for task in data.TASKS:
        sub, y = data.task_frame(df, task)
        for part, m in zip(("train", "val", "test"), splits.masks(sub["Hash"], split)):
            for lab, n in pd.Series(y[m]).value_counts().items():
                rows.append({"task": task, "part": part, "label": lab, "n_hash": int(n)})
    out = pd.DataFrame(rows)
    tot = out.groupby(["task", "label"])["n_hash"].transform("sum")
    out["ti_le_trong_bai_toan"] = tot / out.groupby("task")["n_hash"].transform("sum")
    return out


# ----------------------------------------------------------------------
# Hình
# ----------------------------------------------------------------------
def _fig_folds(folds: pd.DataFrame):
    fig, axes = report.new_fig(14, 5, ncols=2, sharey=True)
    for ax, col, title in zip(axes, ("macro_f1", "macro_f1_lop_lon"),
                              ("macro-F1 mọi lớp", "macro-F1 lớp lớn (bỏ Gafgyt, Generic)")):
        g = folds[folds["task"] == "family"]
        names = list(dict.fromkeys(g["config"]))
        ax.boxplot([g.loc[g["config"] == n, col] for n in names], tick_labels=names)
        ax.set_title(f"family - {title}")
        ax.tick_params(axis="x", rotation=30)
        ax.grid(axis="y", alpha=0.3)
    axes[0].set_ylabel(f"Giá trị trên {N_FOLDS} fold (CV trên train+val, không dùng test)")
    fig.suptitle("Độ vững của macro-F1 family theo cách xử lý mất cân bằng lớp")
    fig.tight_layout()
    return report.save_fig(fig, EXP, "macro_f1_folds")


def _fig_per_class(summ: pd.DataFrame):
    s = summ[summ["task"] == "family"].set_index("config")
    cols = [c for c in s.columns if c.startswith("f1_") and c.endswith("_mean")]
    v = s[cols].to_numpy(dtype=float)
    fig, ax = report.new_fig(9, 5)
    im = ax.imshow(v, vmin=0, vmax=1, cmap="Blues")
    for i in range(v.shape[0]):
        for j in range(v.shape[1]):
            if np.isfinite(v[i, j]):
                ax.text(j, i, f"{v[i, j]:.2f}", ha="center", va="center",
                        color="white" if v[i, j] > 0.6 else "black", fontsize=8)
    ax.set_xticks(range(len(cols)), [c[3:-5] for c in cols])
    ax.set_yticks(range(len(s)), s.index)
    ax.set_title("F1 trung bình từng lớp theo cấu hình (family, CV trên train+val)")
    fig.colorbar(im, ax=ax, label="F1")
    return report.save_fig(fig, EXP, "per_class_f1")


# ----------------------------------------------------------------------
def run() -> dict:
    t0 = time.time()
    with threadpool_limits(limits=cfg.N_JOBS):
        df = data.aligned()
        split = splits.get_split(df)
        rows = []
        for task, configs in (("family", FAMILY_CONFIGS), ("malfam", MALFAM_CONFIGS)):
            X, y, info = data.get_xy(df, task, "all")
            tr, va, _ = splits.masks(info["Hash"], split)
            dev = tr | va                                    # test KHÔNG dùng
            Xd, yd = X[dev].reset_index(drop=True), y[dev]
            rows += _cv(task, configs, Xd, yd, _kstar_cols(X.columns) if task == "family" else [])
    folds = pd.DataFrame(rows)
    summ, paired, counts = _summary(folds), _paired(folds), _class_counts(df, split)
    report.save_csv(folds, EXP, "folds")
    report.save_csv(summ, EXP, "summary")
    report.save_csv(paired, EXP, "paired")
    report.save_csv(counts, EXP, "class_counts")
    _fig_folds(folds)
    _fig_per_class(summ)
    s = summ.set_index(["task", "config"])
    out = {
        "split_id": split["split_id"], "n_folds": N_FOLDS, "model": {"lgbm": {**ROBUST_KW, "min_child_samples": MIN_CHILD}, "xgb": "zoo mặc định"},
        "macro_f1": {f"{t}|{c}": [round(s.loc[(t, c), "macro_f1_mean"], 4), round(s.loc[(t, c), "macro_f1_std"], 4)]
                     for t, c in s.index},
        "macro_f1_lop_lon": {f"{t}|{c}": [round(s.loc[(t, c), "macro_f1_lop_lon_mean"], 4),
                                          round(s.loc[(t, c), "macro_f1_lop_lon_std"], 4)] for t, c in s.index},
        "paired_vs_can_bang": {f"{r.task}|{r.config}|{r.metric}": [round(r.diff_mean, 4), round(r.diff_std, 4),
                                                                  f"{r.n_fold_tot_hon}/{r.n_fold}"]
                               for r in paired.itertuples()},
        "caveats": [
            f"CV {N_FOLDS} fold trên train+val của split chính; tập test không được dùng. Chỉ 1 lần lặp CV "
            "(không lặp nhiều seed) để chạy < 30 phút; độ lệch giữa fold là ước lượng thô.",
            f"lgbm {ROBUST_KW} + min_child_samples={MIN_CHILD} cho mọi cấu hình lgbm (khác zoo mặc định 300 cây) để cấu hình không trọng số "
            "không bị phân kỳ; xgb dùng zoo mặc định.",
            "k_sao dùng K* của exp_select, vốn chọn K trên validation - validation nằm trong các fold ở đây nên "
            "k_sao hơi lạc quan.",
            "nguong_lop chọn hệ số trên 20% tách từ train của fold (chỉ ~6 Generic, ~8 Gafgyt) nên rất nhiễu.",
            "gop_khac là bài toán khác (4 lớp): chỉ so macro_f1_lop_lon với các cấu hình còn lại.",
        ],
        "runtime_s": round(time.time() - t0, 1),
    }
    report.save_json(out, EXP, "summary")
    return out


if __name__ == "__main__":
    print(json.dumps(run(), ensure_ascii=False, indent=1, default=str)[:4000])
