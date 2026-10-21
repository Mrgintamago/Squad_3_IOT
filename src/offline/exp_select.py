"""
T2/E2 - Chọn đặc trưng KHÔNG rò rỉ, ổn định, có tính chi phí thu thập + mô hình gọn.

Quy trình 6 bước (test chỉ mở ở bước 6, đúng 1 lần):
  0. Split chính 64/16/20 theo Hash (splits.get_split). Bài toán chính: family.
  1. Chỉ trên train: bỏ cột toàn NaN và cột hằng KHÔNG có NaN (feature set 'all'); giữ cột hằng-có-NaN
     (theo phản biện độc lập: bỏ chúng làm mất thông tin "thiếu theo kiến trúc", 477 cột SAR).
  2. Chỉ trên train, 5-fold: 3 cách xếp hạng
       mi   - mutual information (điền trung vị học trên phần train của fold)
       gain - LightGBM gain
       shap - mean|SHAP| từng lớp (trên phần held-out của fold) rồi trung bình đều giữa các lớp
     Đồng thuận = trung bình thứ hạng 3 cách x 5 fold, rồi tỉa tương quan |Spearman| > 0.95.
  3. Đường K trên VALIDATION -> K* = K nhỏ nhất có macro-F1 val >= tốt nhất - 0.01.
  4. Độ ổn định top-K* giữa 5 fold: chỉ số Nogueira (2018) + Jaccard trung bình.
  5. Chi phí thu thập (số syscall / chỉ số SAR / trường PCAP), cờ lối tắt độ dài,
     mô hình gọn (số cây x độ sâu) chọn trên val: kích thước + độ trễ 1 mẫu (máy trạm Python).
  6. Test 1 lần: mô hình gọn K* vs mô hình đầy đủ; đối chiếu Zhang et al. (50 syscall vs tất cả).
Lặp rút gọn cho bài toán mirai (chỉ xếp hạng gain, 5 fold).

Đầu ra: outputs/results/offline/select/ (rankings, k_curve, stability, compact, test,
selected_features.json để xuất C) và outputs/figures/offline/select/.
"""

import time

import numpy as np
import pandas as pd
import shap
from scipy.stats import spearmanr
from sklearn.feature_selection import mutual_info_classif

import config as cfg
from offline import data, metrics, report, splits, zoo

EXP = "select"
K_GRID = [5, 10, 20, 30, 50, 100, 200]
FAST = dict(n_estimators=150, learning_rate=0.2)   # lgbm nhanh cho các vòng lặp (ghi trong caveats)
TOL = 0.01                                          # dung sai macro-F1 khi chọn K* / cấu hình gọn
MI_ROWS, SHAP_ROWS, CORR_ROWS, CORR_TOP = 4000, 1500, 5000, 600
N_CI = 500
RARE = ("Gafgyt", "Generic")   # mỗi lớp ~10 Hash test -> báo thêm macro-F1 "lớp lớn" không tính 2 lớp này


def _informative(Xtr: pd.DataFrame) -> pd.Index:
    """Cột mang thông tin trên train: không toàn NaN, và có > 1 giá trị HOẶC có NaN.
    Cột hằng-có-NaN được giữ: cây vẫn tách được theo 'thiếu / không thiếu' (VD cột SAR chỉ có ở ARM)."""
    return Xtr.columns[Xtr.notna().any() & ((Xtr.nunique() > 1) | Xtr.isna().any())]


def _f1(y_true, y_pred, labels):
    return metrics.evaluate(y_true, y_pred, labels)["macro_f1"]


def _fit_eval(X_tr, y_tr, X_ev, y_ev, cols, labels, **kw):
    m = zoo.build("lgbm", **{**FAST, **kw}).fit(X_tr[cols], y_tr)
    return m, _f1(y_ev, m.predict(X_ev[cols]), labels)


def _rank(score: pd.Series) -> pd.Series:
    """Điểm cao -> thứ hạng 1."""
    return score.rank(ascending=False, method="average")


def _shap_balanced(model, X, y) -> np.ndarray:
    """mean|SHAP| của đầu ra lớp c trên các mẫu thuộc lớp c, rồi trung bình đều giữa các lớp."""
    sv = shap.TreeExplainer(model.booster).shap_values(X)
    sv = np.stack(sv, axis=-1) if isinstance(sv, list) else sv          # (n, f, c)
    per_class = [np.abs(sv[y == c, :, i]).mean(axis=0)
                 for i, c in enumerate(model.classes_) if (y == c).any()]
    return np.mean(per_class, axis=0)


def _fold_rankings(X, y, rng) -> dict:
    """Bước 2: thứ hạng theo 3 cách cho từng fold (chỉ dùng train)."""
    out = {"mi": [], "gain": [], "shap": []}
    for k, (tr, ho) in enumerate(splits.kfold(y)):
        t = time.time()
        Xtr, ytr, Xho, yho = X.iloc[tr], y[tr], X.iloc[ho], y[ho]
        s = rng.choice(len(tr), min(MI_ROWS, len(tr)), replace=False)
        Xs = Xtr.iloc[s]
        mi = mutual_info_classif(Xs.fillna(Xs.median()).fillna(0), ytr[s],
                                 random_state=cfg.OFFLINE_SEED, n_jobs=cfg.N_JOBS)
        out["mi"].append(_rank(pd.Series(mi, index=X.columns)))
        m = zoo.build("lgbm", **FAST).fit(Xtr, ytr)
        gain = m.booster.booster_.feature_importance(importance_type="gain")
        out["gain"].append(_rank(pd.Series(gain, index=X.columns)))
        h = rng.choice(len(ho), min(SHAP_ROWS, len(ho)), replace=False)
        sh = _shap_balanced(m, Xho.iloc[h], yho[h])
        out["shap"].append(_rank(pd.Series(sh, index=X.columns)))
        print(f"[select] fold {k + 1}/5 xếp hạng xong ({time.time() - t:.0f}s)")
    return out


def _prune(order: list, X: pd.DataFrame, rng) -> list:
    """Duyệt theo thứ hạng, bỏ đặc trưng có |Spearman| > 0.95 với đặc trưng đã giữ (tính trên train)."""
    top = order[:CORR_TOP]
    s = rng.choice(len(X), min(CORR_ROWS, len(X)), replace=False)
    R = X.iloc[s][top].fillna(X[top].median()).rank().to_numpy()
    C = np.nan_to_num(np.abs(np.corrcoef(R, rowvar=False)))
    kept = []
    for i in range(len(top)):
        if not kept or C[i, kept].max() <= 0.95:
            kept.append(i)
    return [top[i] for i in kept] + order[CORR_TOP:]


def _nogueira(sets: list, d: int) -> float:
    """Chỉ số ổn định Nogueira et al. (JMLR 2018) cho M tập con trên d đặc trưng."""
    M = len(sets)
    p = pd.Series([f for s in sets for f in s]).value_counts() / M
    s2 = (M / (M - 1)) * (p * (1 - p))
    kbar = np.mean([len(s) for s in sets])
    return float(1 - s2.sum() / d / ((kbar / d) * (1 - kbar / d)))


def _jaccard(sets: list) -> float:
    vals = [len(a & b) / len(a | b) for i, a in enumerate(sets) for b in sets[i + 1:]]
    return float(np.mean(vals))


def _latency(model, X, n=200) -> dict:
    ts = []
    for i in range(min(n, len(X))):
        t = time.perf_counter()
        model.predict(X.iloc[[i]])
        ts.append((time.perf_counter() - t) * 1e3)
    return {f"lat_p{q}_ms": float(np.percentile(ts, q)) for q in (50, 95, 99)}


def _cost(cols: list) -> dict:
    base = lambda c, p: c[len(p):].rsplit("_", 1)[0]  # noqa: E731 - bỏ tiền tố nguồn và _mean/_std/_max
    sc = sorted({base(c, "strace_sem_") for c in cols if c.startswith("strace_sem_")})
    sa = sorted({base(c, "sar_") for c in cols if c.startswith("sar_")})
    pc = sorted({base(c, "pcap_") for c in cols if c.startswith("pcap_")})
    return {"n_features": len(cols), "n_syscalls": len(sc), "syscalls": sc, "n_sar_metrics": len(sa),
            "sar_metrics": sa, "n_pcap_fields": len(pc), "pcap_fields": pc,
            "can_tac_tu_thiet_bi": bool(sc or sa), "gateway_thu_dong_du": not (sc or sa)}


def _length_flags(cols, df_tr) -> pd.DataFrame:
    rows = []
    for c in cols:
        r = {n: spearmanr(df_tr[c], df_tr[n], nan_policy="omit")[0] for n in data.LENGTH_COLS}
        rows.append({"feature": c, **{f"rho_{n}": v for n, v in r.items()},
                     "co_loi_tat_do_dai": bool(np.nanmax(np.abs(list(r.values()))) > 0.8)})
    return pd.DataFrame(rows)


def _k_curve(rank_orders: dict, Xtr, ytr, Xva, yva, labels, n_all) -> pd.DataFrame:
    rows = []
    for name, order in rank_orders.items():
        for k in K_GRID:
            _, f1 = _fit_eval(Xtr, ytr, Xva, yva, order[:k], labels)
            rows.append({"ranking": name, "K": k, "val_macro_f1": f1})
    _, f1_all = _fit_eval(Xtr, ytr, Xva, yva, list(Xtr.columns), labels)
    rows += [{"ranking": n, "K": n_all, "val_macro_f1": f1_all} for n in rank_orders]
    return pd.DataFrame(rows)


def _pick_k(curve: pd.DataFrame, name: str) -> int:
    c = curve[curve["ranking"] == name].sort_values("K")
    return int(c.loc[c["val_macro_f1"] >= c["val_macro_f1"].max() - TOL, "K"].iloc[0])


def _test_row(name, m, cols, Xte, yte, labels) -> dict:
    p = m.predict(Xte[cols])
    r = metrics.evaluate(yte, p, labels)
    lo, hi = metrics.bootstrap_ci(yte, p, n=N_CI, labels=labels)
    major = [c for c in labels if c not in RARE]
    return {"model": name, "n_features": len(cols), "size_kb": m.size_bytes() / 1024,
            "test_macro_f1": r["macro_f1"], "ci_lo": lo, "ci_hi": hi, "test_mcc": r["mcc"],
            "test_macro_f1_lop_lon": metrics.evaluate(yte, p, major)["macro_f1"],
            **{f"mirai_{k}": v for k, v in metrics.mirai_breakdown(yte, p).items() if k != "target"}}


def _figures(curve, compact, freq, kstar):
    fig, ax = report.new_fig(8, 5)
    for name, g in curve.groupby("ranking"):
        ax.plot(g["K"], g["val_macro_f1"], marker="o", label=name)
    ax.axvline(kstar, ls="--", c="gray", label=f"K* = {kstar}")
    ax.set(xscale="log", xlabel="Số đặc trưng K (thang log)", ylabel="macro-F1 trên validation",
           title="Đường K: chất lượng theo số đặc trưng giữ lại (family)")
    ax.legend()
    report.save_fig(fig, EXP, "k_curve")
    fig, ax = report.new_fig(7, 5)
    ax.scatter(compact["size_kb"], compact["val_macro_f1"])
    for _, r in compact.iterrows():
        ax.annotate(r["config"], (r["size_kb"], r["val_macro_f1"]), fontsize=8)
    ax.set(xscale="log", xlabel="Kích thước mô hình (KB, thang log)", ylabel="macro-F1 validation",
           title="Mô hình gọn: kích thước - chất lượng")
    report.save_fig(fig, EXP, "pareto")
    fig, ax = report.new_fig(8, max(4, 0.25 * len(freq)))
    ax.barh(freq["feature"][::-1], freq["freq"][::-1])
    ax.set(xlabel="Tỉ lệ fold chọn vào top-K*", title="Độ ổn định: đặc trưng đồng thuận top-K* qua 5 fold")
    report.save_fig(fig, EXP, "stability_freq")


def _mirai_short(df, split, rng) -> dict:
    """Lặp rút gọn cho Mirai vs Benign: chỉ xếp hạng gain qua 5 fold."""
    X, y, info = data.get_xy(df, "mirai", "all")
    tr, va, te = splits.masks(info["Hash"], split)
    Xtr, ytr = X[tr], y[tr]
    keep = _informative(Xtr)
    X, Xtr = X[keep], Xtr[keep]
    ranks = []
    for a, _ in splits.kfold(ytr):
        m = zoo.build("lgbm", **FAST).fit(Xtr.iloc[a], ytr[a])
        ranks.append(_rank(pd.Series(m.booster.booster_.feature_importance("gain"), index=keep)))
    order = list(pd.concat(ranks, axis=1).mean(axis=1).sort_values().index)
    labels = sorted(set(y))
    curve = _k_curve({"gain": order}, Xtr, ytr, X[va], y[va], labels, len(keep))
    k = _pick_k(curve, "gain")
    small = zoo.build("lgbm").fit(Xtr[order[:k]], ytr)
    full = zoo.build("lgbm").fit(Xtr, ytr)
    rows = [_test_row(f"K*={k}", small, order[:k], X[te], y[te], labels),
            _test_row("đầy đủ", full, list(keep), X[te], y[te], labels)]
    report.save_csv(curve, EXP, "mirai_k_curve")
    report.save_csv(pd.DataFrame(rows), EXP, "mirai_test")
    return {"K*": k, "features": order[:k], "test": rows}


def run() -> dict:
    t0, rng = time.time(), np.random.default_rng(cfg.OFFLINE_SEED)
    df = data.aligned()
    split = splits.get_split(df)
    X, y, info = data.get_xy(df, "family", "all")
    tr, va, te = splits.masks(info["Hash"], split)
    labels = sorted(set(y))

    # Bước 1 - chỉ nhìn train
    n_before = X.shape[1]
    keep = _informative(X[tr])
    X = X[keep]
    Xtr, ytr, Xva, yva, Xte, yte = X[tr], y[tr], X[va], y[va], X[te], y[te]
    print(f"[select] bước 1: {len(keep)}/{n_before} cột còn lại sau khi bỏ cột hằng/NaN trên train")

    # Bước 2 - xếp hạng trong train
    folds = _fold_rankings(Xtr, ytr, rng)
    mean_rank = {k: pd.concat(v, axis=1).mean(axis=1) for k, v in folds.items()}
    consensus = pd.concat([r for v in folds.values() for r in v], axis=1).mean(axis=1).sort_values()
    order_cons = _prune(list(consensus.index), Xtr, rng)
    orders = {k: list(v.sort_values().index) for k, v in mean_rank.items()}
    orders["dong_thuan_da_tia"] = order_cons
    rankings = pd.DataFrame({f"rank_{k}": v for k, v in mean_rank.items()})
    rankings["rank_dong_thuan"] = consensus
    rankings["giu_sau_tia"] = rankings.index.isin(order_cons[:CORR_TOP])
    report.save_csv(rankings.sort_values("rank_dong_thuan").rename_axis("feature").reset_index(), EXP, "rankings")

    # Bước 3 - đường K trên validation
    curve = _k_curve(orders, Xtr, ytr, Xva, yva, labels, X.shape[1])
    kstar = _pick_k(curve, "dong_thuan_da_tia")
    sel = order_cons[:kstar]
    report.save_csv(curve, EXP, "k_curve")

    # Bước 4 - độ ổn định top-K* giữa các fold
    stab, per_fold_cons = [], []
    for i in range(5):
        per_fold_cons.append(pd.concat([folds[m][i] for m in folds], axis=1).mean(axis=1))
    for name, ranks in {**folds, "dong_thuan": per_fold_cons}.items():
        sets = [set(r.sort_values().index[:kstar]) for r in ranks]
        stab.append({"ranking": name, "K": kstar, "nogueira": _nogueira(sets, X.shape[1]), "jaccard_tb": _jaccard(sets)})
    stab = pd.DataFrame(stab)
    freq = (pd.Series([f for r in per_fold_cons for f in r.sort_values().index[:kstar]]).value_counts() / 5)
    freq = freq.rename_axis("feature").reset_index(name="freq").head(max(kstar, 10))
    report.save_csv(stab, EXP, "stability")
    report.save_csv(freq, EXP, "stability_freq")

    # Bước 5 - chi phí, lối tắt, mô hình gọn (chọn trên val)
    cost = _cost(sel)
    flags = _length_flags(sel, df[df["Hash"].isin(split["train"])])
    report.save_csv(flags, EXP, "length_flags")
    compact = []
    for n_est in (50, 100, 300):
        for depth in (4, 8):
            m = zoo.build("lgbm", n_estimators=n_est, max_depth=depth).fit(Xtr[sel], ytr)
            compact.append({"config": f"{n_est} cây, sâu {depth}", "n_estimators": n_est, "max_depth": depth,
                            "val_macro_f1": _f1(yva, m.predict(Xva[sel]), labels),
                            "size_kb": m.size_bytes() / 1024, **_latency(m, Xva[sel])})
    compact = pd.DataFrame(compact)
    ok = compact[compact["val_macro_f1"] >= compact["val_macro_f1"].max() - TOL]
    best = ok.sort_values("size_kb").iloc[0]
    report.save_csv(compact, EXP, "compact")

    # Bước 6 - mở test đúng 1 lần
    small = zoo.build("lgbm", n_estimators=int(best["n_estimators"]), max_depth=int(best["max_depth"])).fit(Xtr[sel], ytr)
    full = zoo.build("lgbm").fit(Xtr, ytr)
    strace_order = [c for c in order_cons if c.startswith("strace_sem_")][:50]
    zhang = zoo.build("lgbm").fit(Xtr[strace_order], ytr)
    test = pd.DataFrame([
        {**_test_row(f"gọn K*={kstar} ({best['config']})", small, sel, Xte, yte, labels), **_latency(small, Xte[sel])},
        {**_test_row("đầy đủ (300 cây, sâu 8)", full, list(X.columns), Xte, yte, labels), **_latency(full, Xte)},
        {**_test_row("chỉ STRACE top-50 (đối chiếu Zhang)", zhang, strace_order, Xte, yte, labels),
         **_latency(zhang, Xte[strace_order])},
    ])
    report.save_csv(test, EXP, "test")
    mirai = _mirai_short(df, split, rng)
    _figures(curve, compact, freq, kstar)

    out = {
        "task": "family", "split_id": split["split_id"], "n_features_after_step1": int(X.shape[1]),
        "K_star": kstar, "selected_features": sel, "compact_config": best[["n_estimators", "max_depth"]].to_dict(),
        "val_macro_f1_K_star": float(curve.query("ranking == 'dong_thuan_da_tia' and K == @kstar")["val_macro_f1"].iloc[0]),
        "val_macro_f1_all": float(curve[curve["K"] == X.shape[1]]["val_macro_f1"].iloc[0]),
        "test": test.round(4).to_dict("records"), "stability": stab.round(3).to_dict("records"),
        "cost": cost, "n_length_flags": int(flags["co_loi_tat_do_dai"].sum()), "mirai": mirai,
        "caveats": [
            f"Các vòng xếp hạng / đường K / mirai dùng lgbm nhanh {FAST}; mô hình test cuối dùng cấu hình đã chọn.",
            f"MI lấy mẫu {MI_ROWS} dòng, SHAP {SHAP_ROWS} dòng mỗi fold; tỉa tương quan trên {CORR_TOP} đặc trưng đầu, {CORR_ROWS} dòng.",
            "Bài toán mirai chỉ xếp hạng bằng gain (rút gọn). Độ trễ đo bằng Python trên máy trạm, KHÔNG phải thiết bị IoT.",
            "Bước 1 giữ cột hằng-có-NaN (sửa theo phản biện độc lập 2026-10-21); cột này mang dấu kiến trúc.",
        ],
        "runtime_s": round(time.time() - t0, 1),
    }
    report.save_json(out, EXP, "selected_features")
    return out


if __name__ == "__main__":
    import json
    print(json.dumps(run(), ensure_ascii=False, default=str)[:3000])
