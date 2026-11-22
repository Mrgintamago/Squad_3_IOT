"""
Kiểm tra bổ sung sau phản biện lần 2 (không đổi kết quả chính). Trả lời:
  - Bỏ cột tương quan độ dài ở MỌI nguồn (strace, pcap, sar), không chỉ strace; kèm CI bootstrap; split chính và LOAO ARM, x86
  - Hồi quy logistic công bằng hơn: log1p có dấu, chỉ báo thiếu, chọn C trên validation (có kiểm tra hội tụ)
  - CI bootstrap của log-loss kiểm định cho K=100, 200 và toàn bộ cột
  - Các tên strace gộp bởi semantic_name (kiểm gộp nhầm)

Kết quả: outputs/results/offline/validity2/{length_all_sources,logreg_fair,logloss_ci,semantic_merges}.csv, summary.json
Lưu ý: cột bị bỏ được chọn theo tương quan với độ dài trên tập huấn luyện của split chính (không dùng nhãn);
LOAO dùng cùng tập cột bị bỏ nên quyết định bỏ cột có nhìn thấy độ dài của kiến trúc bị giữ lại (không nhìn nhãn).
"""

import re
import time
import warnings

import numpy as np
import pandas as pd
from scipy.stats import spearmanr
from sklearn.exceptions import ConvergenceWarning
from sklearn.impute import SimpleImputer
from sklearn.linear_model import LogisticRegression
from sklearn.metrics import log_loss
from sklearn.pipeline import make_pipeline
from sklearn.preprocessing import FunctionTransformer, StandardScaler
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, features, metrics, report, splits, zoo
from offline import exp_select as S
from offline import exp_select_sens as SS

EXP = "validity2"
N_CI = 500
THR = 0.5


def _ev(X, y, tr, te, name, rows, extra):
    m = zoo.build("lgbm").fit(X[tr], y[tr])
    p = m.predict(X[te])
    labels = sorted(set(y[te]) & set(y[tr]))
    r = metrics.evaluate(y[te], p, labels)
    lo, hi = metrics.bootstrap_ci(y[te], p, n=N_CI, labels=labels)
    major = metrics.major_f1(y[te], p, labels)
    rows.append({**extra, "model": name, "n_features": X.shape[1], "macro_f1": r["macro_f1"], "ci_lo": lo, "ci_hi": hi,
                 "macro_f1_lop_lon": None if np.isnan(major) else major, "mcc": r["mcc"]})
    print(f"[validity2] {extra['eval']} | {name}: {r['macro_f1']:.3f} [{lo:.3f}, {hi:.3f}]")


def _slog1p(a):
    return np.sign(a) * np.log1p(np.abs(a))


def run() -> dict:
    t0 = time.time()
    out = {}
    with threadpool_limits(limits=cfg.N_JOBS):
        df = data.aligned()
        split = splits.get_split(df)
        sub, _ = data.task_frame(df, "family")
        X, y, info = data.get_xy(df, "family", "all")
        tr, va, te = splits.masks(info["Hash"], split)
        arch = sub["Arch"].to_numpy()
        trm = np.asarray(tr)

        # ---- 1. bỏ cột tương quan độ dài ở mọi nguồn
        lens = {"n_strace": sub["n_strace"], "n_pcap": sub["n_pcap"], "n_sar": sub["n_sar"]}
        worst = pd.Series(0.0, index=X.columns)
        for a in sorted(set(arch)):
            m = trm & (arch == a)
            for nm, s in lens.items():
                r = X.loc[m].rank().corrwith(s[m].rank()).abs().fillna(0.0)
                worst = np.maximum(worst, r)
        drop_all = list(worst.index[worst > THR])
        src = lambda c: c.split("_")[0]  # noqa: E731
        by_src = pd.Series([src(c) for c in drop_all]).value_counts().to_dict()
        keep_all = [c for c in X.columns if c not in set(drop_all)]
        c_common = data.feature_columns(sub.columns, "all:common")
        s_common = data.feature_columns(sub.columns, "strace:common")
        s_common_keep = [c for c in s_common if c not in set(drop_all)]
        variants = [("all", list(X.columns)), ("all:common", c_common), ("strace:common", s_common),
                    (f"all trừ {len(drop_all)} cột tương quan độ dài (mọi nguồn)", keep_all),
                    (f"strace:common trừ cột tương quan độ dài ({len(s_common_keep)} cột còn lại)", s_common_keep)]
        rows = []
        for ev, trm_, tem_ in (("split chính", tr, te),):
            for nm, cols in variants:
                _ev(X[cols], y, trm_, tem_, nm, rows, {"eval": ev})
        for a in ("ARM", "x86"):
            sp = splits.loao(df, a)
            tr2, _, te2 = splits.masks(info["Hash"], sp)
            for nm, cols in variants:
                _ev(X[cols], y, tr2, te2, nm, rows, {"eval": f"LOAO giữ lại {a}"})
        la = pd.DataFrame(rows)
        report.save_csv(la, EXP, "length_all_sources")
        out["length_all_sources"] = {"n_drop": len(drop_all), "drop_by_source": by_src, "rows": la.round(4).to_dict("records")}
        print(f"[validity2] bỏ {len(drop_all)} cột {by_src} ({time.time() - t0:.0f}s)")

        # ---- 2. hồi quy logistic công bằng hơn
        Xtr, Xva, Xte = X[tr], X[va], X[te]
        labs = sorted(set(y[te]) & set(y[tr]))
        rows = []
        best = None
        for C in (0.01, 0.1, 1.0, 10.0):
            with warnings.catch_warnings(record=True) as w:
                warnings.simplefilter("always", ConvergenceWarning)
                lr = make_pipeline(SimpleImputer(strategy="median", keep_empty_features=True, add_indicator=True),
                                   FunctionTransformer(_slog1p), StandardScaler(),
                                   LogisticRegression(max_iter=3000, C=C, class_weight="balanced"))
                lr.fit(Xtr, ytr := y[tr])
                conv = not any(issubclass(x.category, ConvergenceWarning) for x in w)
            f_va = metrics.evaluate(y[va], lr.predict(Xva), sorted(set(y[va]) & set(ytr)))["macro_f1"]
            pt = lr.predict(Xte)
            r = metrics.evaluate(y[te], pt, labs)
            lo, hi = metrics.bootstrap_ci(y[te], pt, n=N_CI, labels=labs)
            rows.append({"C": C, "hoi_tu": conv, "macro_f1_val": f_va, "macro_f1_test": r["macro_f1"], "ci_lo": lo, "ci_hi": hi,
                         "macro_f1_lop_lon": metrics.major_f1(y[te], pt, labs), "mcc": r["mcc"]})
            print(f"[validity2] logreg C={C}: val {f_va:.3f} test {r['macro_f1']:.3f} hội tụ={conv}")
        lg = pd.DataFrame(rows)
        report.save_csv(lg, EXP, "logreg_fair")
        out["logreg_fair"] = lg.round(4).to_dict("records")
        out["logreg_best_C_by_val"] = float(lg.loc[lg["macro_f1_val"].idxmax(), "C"])

        # ---- 3. CI của log-loss theo K
        keep = S._informative(X[tr])
        Xk = X[keep]
        Xtr_k, ytr_k, Xva_k, yva_k = Xk[tr], y[tr], Xk[va], y[va]
        labels = sorted(set(y))
        _, _, order = SS._variant("V0", Xk, y, Xtr_k, ytr_k, Xva_k, yva_k, labels, splits.kfold(ytr_k), [])
        per = {}
        for k in (100, 200, Xk.shape[1]):
            cols = order[:k] if k < Xk.shape[1] else list(Xk.columns)
            m = zoo.build("lgbm", **S.FAST).fit(Xtr_k[cols], ytr_k)
            pr = np.clip(m.predict_proba(Xva_k[cols]), 1e-15, 1)
            idx = np.searchsorted(m.classes_, yva_k)
            per[k] = -np.log(pr[np.arange(len(yva_k)), idx])
        rng = np.random.default_rng(cfg.OFFLINE_SEED)
        bi = rng.integers(0, len(yva_k), size=(N_CI, len(yva_k)))
        rows = []
        full = Xk.shape[1]
        for k in (100, 200, full):
            v = per[k][bi].mean(axis=1)
            d = (per[k][bi] - per[full][bi]).mean(axis=1)
            rows.append({"K": k, "log_loss": float(per[k].mean()), "ci_lo": float(np.percentile(v, 2.5)), "ci_hi": float(np.percentile(v, 97.5)),
                         "diff_vs_full": float(per[k].mean() - per[full].mean()), "diff_ci_lo": float(np.percentile(d, 2.5)),
                         "diff_ci_hi": float(np.percentile(d, 97.5))})
        ll = pd.DataFrame(rows)
        report.save_csv(ll, EXP, "logloss_ci")
        out["logloss_ci"] = ll.round(5).to_dict("records")
        print(ll.round(4).to_string(index=False))

        # ---- 4. tên strace gộp bởi semantic_name
        rows = []
        for a in ("arm", "mips", "mipsel", "x86"):
            calls = [c for c in features._schema(cfg.get_arch_paths(a)["strace"]) if c.startswith(cfg.STRACE_CALL_PREFIX)]
            g = {}
            for c in calls:
                g.setdefault(features.semantic_name(c), []).append(c[len(cfg.STRACE_CALL_PREFIX):])
            rows += [{"arch": a, "semantic": k, "raw_names": "|".join(v)} for k, v in g.items() if len(v) > 1]
        report.save_csv(pd.DataFrame(rows), EXP, "semantic_merges")
        out["n_semantic_merges"] = len(rows)

    out["runtime_s"] = round(time.time() - t0, 1)
    report.save_json(out, EXP, "summary")
    return out
