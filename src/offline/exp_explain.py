"""
T4/T5 - Giải thích bằng SHAP, có ĐÁNH GIÁ (độ trung thực giữa phương pháp, độ ổn định giữa
kiến trúc, chi phí, ca sai) chứ không chỉ vẽ hình.

Cách làm:
  1. lgbm mặc định (300 cây), bài toán family, feature set 'all', học trên train của split chính.
     SHAP TreeExplainer trên mẫu phân tầng theo nhãn của test (<= SHAP_ROWS Hash, giữ mọi Hash họ hiếm).
  2. Tầm quan trọng toàn cục CÂN BẰNG theo lớp: mean|SHAP| của đầu ra lớp c trên các Hash thuộc lớp c,
     rồi trung bình đều giữa các lớp (để Mirai/Benign đông không lấn họ hiếm) -> top-20; top-10 theo
     từng họ; beeswarm cho đầu ra Mirai.
  3. Đối chiếu phương pháp: top-20 SHAP vs top-20 gain vs top-20 permutation importance (trên
     VALIDATION, scoring f1_macro, n_repeats=3) -> Jaccard từng cặp.
  4. Ổn định giữa kiến trúc (T5): mỗi kiến trúc 1 lgbm học trên train của riêng kiến trúc đó
     (feature set all:common, family, bỏ lớp < MIN_ARCH_CLASS Hash), SHAP trên test của kiến trúc đó
     -> top-20; ma trận Jaccard 4x4 + đặc trưng chung cả 4.
  5. Giải thích cục bộ 4 ca trên test (đầu ra Mirai): Mirai đúng (tự tin nhất), Benign bị đoán Mirai,
     Mirai bị bỏ sót, họ khác bị đoán Mirai (ca nào không có thì ghi lại là không có).
  6. Kiểm tra lối tắt: Spearman top-20 SHAP với n_strace, n_sar, n_pcap (trên train), cờ |rho| > 0.8.
  7. Chi phí: thời gian SHAP 1 mẫu vs dự đoán 1 mẫu (p50 qua N_LAT mẫu, Python trên máy trạm).
  8. Nếu outputs/results/offline/select/selected_features.json có: lặp bước 2 cho mô hình gọn K*.

Đầu ra outputs/results/offline/explain/:
  global_top.csv       mọi đặc trưng: mean|SHAP| cân bằng + từng lớp, gain, permutation, thứ hạng
  per_family_top.csv   top-10 theo từng lớp
  method_jaccard.csv   Jaccard top-20 giữa shap / gain / permutation
  arch_top.csv         top-20 SHAP của từng kiến trúc (+ thông tin mô hình riêng kiến trúc)
  arch_jaccard.csv     ma trận Jaccard 4x4
  local_cases.csv      4 ca: top-10 đóng góp SHAP (đầu ra Mirai) + giá trị đặc trưng
  length_flags.csv     Spearman top-20 SHAP với độ dài bản ghi
  cost.csv             thời gian SHAP / dự đoán 1 mẫu
  compact_top.csv      (nếu có selected_features.json) top-K* của mô hình gọn theo SHAP
  summary.json         = giá trị run() trả về + ghi chú diễn giải
Hình outputs/figures/offline/explain/: global_top20, per_family_top10, beeswarm_mirai, arch_jaccard, local_cases.
"""

import json
import os
import time

import numpy as np
import pandas as pd
import shap
from scipy.stats import spearmanr
from sklearn.model_selection import train_test_split
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, metrics, report, splits, zoo

EXP = "explain"
TOP, TOP_FAMILY, TOP_LOCAL = 20, 10, 10
SHAP_ROWS = 2000          # mẫu test cho SHAP mô hình chính
ARCH_SHAP_ROWS = 1000     # mẫu test mỗi kiến trúc
MIN_ARCH_CLASS = 5        # lớp có ít Hash hơn trong train của 1 kiến trúc bị bỏ khỏi mô hình riêng kiến trúc đó
PERM_REPEATS = 3
N_LAT = 50
N_CI = 500
BENIGN, MIRAI = data.BENIGN, data.MIRAI
SELECT_PATH = os.path.join(cfg.OFFLINE_RESULTS_DIR, "select", "selected_features.json")
CASES = {"mirai_dung": "Mirai đoán đúng (tự tin nhất)", "benign_bi_doan_mirai": "Benign bị đoán Mirai",
         "mirai_bi_bo_sot": "Mirai bị bỏ sót", "ho_khac_bi_doan_mirai": "Họ khác bị đoán Mirai"}

NOTES = {
    "nhan_qua": "SHAP chỉ cho biết MÔ HÌNH dựa vào đặc trưng nào để ra quyết định, không chứng minh đặc trưng đó "
                "gây ra hành vi độc hại; đặc trưng có SHAP lớn vẫn có thể là dấu vết đợt thu thập.",
    "can_bang": "Tầm quan trọng 'cân bằng' = trung bình đều giữa các lớp của mean|SHAP| (lớp c, trên Hash lớp c), "
                "để họ hiếm (Gafgyt, Generic) có trọng số ngang Mirai/Benign.",
    "permutation": "Permutation importance tính trên validation; đặc trưng không có trong cây nào (gain = 0) có "
                   "importance đúng bằng 0 nên bỏ qua khi tính (không phải xấp xỉ).",
    "kien_truc": "Mô hình riêng từng kiến trúc chỉ học trên kiến trúc đó (all:common). Jaccard giữa kiến trúc chỉ "
                 "đọc được khi so với nền nhiễu cùng kiến trúc (arch_noise_baseline.csv): đo được TB 0,11 giữa kiến "
                 "trúc so với 0,14-0,21 cùng kiến trúc, nên KHÔNG đủ để kết luận các kiến trúc dựa vào đặc trưng "
                 "khác nhau; phần lớn là top-20 SHAP không ổn định. Các kiến trúc còn có tập lớp khác nhau.",
    "loi_tat": "Đặc trưng có |Spearman| > 0.8 với n_strace / n_sar / n_pcap là ứng viên lối tắt độ dài bản ghi "
               "(VD strace_sem_*_mean tỉ lệ với 1/n_strace khi bản ghi ngắn).",
    "lime": "LIME không cài trong môi trường (requirements.txt) nên không so sánh SHAP với LIME.",
}


# ----------------------------------------------------------------------
# SHAP
# ----------------------------------------------------------------------
def _shap_values(model, X) -> np.ndarray:
    """SHAP (n, f, c) cho mô hình đa lớp."""
    sv = shap.TreeExplainer(model.booster).shap_values(X)
    return np.stack(sv, axis=-1) if isinstance(sv, list) else sv


def _per_class(sv, y, classes, features) -> pd.DataFrame:
    """mean|SHAP| của đầu ra lớp c trên các mẫu lớp c; dòng = đặc trưng, cột = lớp, thêm cột 'balanced'."""
    cols = {c: np.abs(sv[y == c, :, i]).mean(axis=0) for i, c in enumerate(classes) if (y == c).any()}
    out = pd.DataFrame(cols, index=list(features))
    out["balanced"] = out.mean(axis=1)
    return out


def _sample(X, y, n, seed=cfg.OFFLINE_SEED):
    """Mẫu phân tầng <= n dòng; lớp hiếm (< 50 trong tập) giữ toàn bộ."""
    if len(X) <= n:
        return np.arange(len(X))
    counts = pd.Series(y).value_counts()
    rare = np.flatnonzero(pd.Series(y).isin(counts[counts < 50].index).to_numpy())
    rest = np.setdiff1d(np.arange(len(X)), rare)
    pick, _ = train_test_split(rest, train_size=n - len(rare), random_state=seed, stratify=y[rest])
    return np.sort(np.concatenate([rare, pick]))


def _top(s: pd.Series, k: int = TOP) -> list:
    return list(s.sort_values(ascending=False).index[:k])


def _jaccard(a, b) -> float:
    a, b = set(a), set(b)
    return len(a & b) / len(a | b) if a | b else np.nan


# ----------------------------------------------------------------------
# Các bước
# ----------------------------------------------------------------------
def _macro_f1_int(y, p, labels) -> float:
    """macro-F1 trên nhãn số (giống sklearn f1_score(labels=..., average='macro', zero_division=0))."""
    k = int(max(y.max(), p.max())) + 1
    m = np.bincount(y * k + p, minlength=k * k).reshape(k, k)
    tp = np.diag(m)[labels]
    den = m[:, labels].sum(axis=0) + m[labels, :].sum(axis=1)
    return float(np.mean(np.divide(2.0 * tp, den, out=np.zeros(len(labels)), where=den > 0)))


def _permutation(model, X_va, y_va, used) -> pd.Series:
    """Permutation importance (giảm macro-F1 trên val) chỉ cho cột có gain > 0; các cột khác = 0.
    Tự viết vòng lặp vì sklearn hoán vị MỌI cột (2016 cột, phần lớn không có trong cây nào).
    Dự đoán trên ndarray + F1 bằng bincount: cùng giá trị với metrics.evaluate nhưng nhanh hơn nhiều."""
    y_int = model.le.transform(np.asarray(y_va, dtype=object))
    labels = np.array(sorted(set(y_int)))
    rng = np.random.default_rng(cfg.OFFLINE_SEED)
    Xp = X_va.to_numpy().copy()
    col = {c: i for i, c in enumerate(X_va.columns)}

    def f1(a):
        return _macro_f1_int(y_int, np.asarray(model.est.predict(a)).astype(int), labels)

    base = f1(Xp)
    imp = pd.Series(0.0, index=X_va.columns)
    for c in used:
        j = col[c]
        orig, drops = Xp[:, j].copy(), []
        for _ in range(PERM_REPEATS):
            Xp[:, j] = rng.permutation(orig)
            drops.append(base - f1(Xp))
        Xp[:, j] = orig
        imp[c] = float(np.mean(drops))
    return imp


def _half_baseline(X_tr, y_tr, X_ev, y_ev) -> float:
    """Đường nền nhiễu: 2 mô hình học trên 2 nửa (phân tầng) train của CÙNG kiến trúc, SHAP trên cùng mẫu
    -> Jaccard top-20. Jaccard giữa kiến trúc chỉ có nghĩa khi thấp hơn rõ so với mức này."""
    strat = y_tr if pd.Series(y_tr).value_counts().min() >= 2 else None
    a, b = train_test_split(np.arange(len(y_tr)), test_size=0.5, random_state=cfg.OFFLINE_SEED, stratify=strat)
    t = []
    for half in (a, b):
        m = zoo.build("lgbm").fit(X_tr.iloc[half], y_tr[half])
        t.append(_top(_per_class(_shap_values(m, X_ev), y_ev, m.classes_, X_ev.columns)["balanced"]))
    return _jaccard(*t)


def _arch_stability(df, split) -> tuple:
    rows, tops, noise = [], {}, []
    for arch in sorted(df["Arch"].unique()):
        sub = df[df["Arch"] == arch]
        X, y, info = data.get_xy(sub, "family", "all:common")
        tr, _, te = splits.masks(info["Hash"], split)
        counts = pd.Series(y[tr]).value_counts()
        keep_lab = set(counts[counts >= MIN_ARCH_CLASS].index)
        tr, te = tr & np.isin(y, list(keep_lab)), te & np.isin(y, list(keep_lab))
        m = zoo.build("lgbm").fit(X[tr], y[tr])
        Xte, yte = X[te], y[te]
        f1 = metrics.evaluate(yte, m.predict(Xte), sorted(keep_lab))["macro_f1"]
        idx = _sample(Xte, yte, ARCH_SHAP_ROWS)
        imp = _per_class(_shap_values(m, Xte.iloc[idx]), yte[idx], m.classes_, Xte.columns)["balanced"]
        tops[arch] = _top(imp)
        base_j = _half_baseline(X[tr], y[tr], Xte.iloc[idx], yte[idx])
        noise.append({"arch": arch, "jaccard_nua_vs_nua": base_j})
        rows += [{"arch": arch, "rank": r + 1, "feature": f, "mean_abs_shap": float(imp[f]),
                  "classes": "|".join(sorted(keep_lab)), "n_train": int(tr.sum()), "n_test": int(te.sum()),
                  "test_macro_f1": f1} for r, f in enumerate(tops[arch])]
        print(f"[explain] kiến trúc {arch}: lớp {sorted(keep_lab)}, macro-F1 test {f1:.3f}")
    archs = list(tops)
    jac = pd.DataFrame([[_jaccard(tops[a], tops[b]) for b in archs] for a in archs], index=archs, columns=archs)
    common = sorted(set.intersection(*(set(v) for v in tops.values())))
    return pd.DataFrame(rows), jac, common, pd.DataFrame(noise)


def _direction(sv_mirai, X, feats) -> pd.DataFrame:
    """Hướng tác động của từng đặc trưng lên đầu ra (logit) Mirai: Spearman giữa giá trị đặc trưng và SHAP.
    Âm = giá trị thấp/bằng 0 đẩy về Mirai. Chỉ tính trên mẫu không thiếu; NaN nếu đặc trưng hằng."""
    rows = []
    for f in feats:
        j = X.columns.get_loc(f)
        v = X.iloc[:, j].to_numpy(dtype=float)
        ok = ~np.isnan(v)
        rho = spearmanr(v[ok], sv_mirai[ok, j])[0] if ok.sum() > 10 and np.ptp(v[ok]) > 0 else np.nan
        rows.append({"feature": f, "rho_value_vs_shap_mirai": rho, "mean_abs_shap_mirai": float(np.abs(sv_mirai[:, j]).mean()),
                     "pct_nan": float(1 - ok.mean()), "pct_zero": float((v[ok] == 0).mean()) if ok.any() else np.nan})
    return pd.DataFrame(rows)


def _local_cases(model, Xte, yte, info_te) -> tuple:
    """Chọn 4 ca theo xác suất Mirai và giải thích đầu ra Mirai."""
    pred = model.predict(Xte)
    p = model.proba(Xte, MIRAI)
    pools = {
        "mirai_dung": (yte == MIRAI) & (pred == MIRAI), "benign_bi_doan_mirai": (yte == BENIGN) & (pred == MIRAI),
        "mirai_bi_bo_sot": (yte == MIRAI) & (pred != MIRAI),
        "ho_khac_bi_doan_mirai": (yte != MIRAI) & (yte != BENIGN) & (pred == MIRAI),
    }
    ci = model.classes_.index(MIRAI)
    rows, found = [], {}
    for case, mask in pools.items():
        if not mask.any():
            found[case] = None
            continue
        # ca đúng: tự tin nhất; ca sai: sai "nặng" nhất (Mirai bị bỏ sót -> P(Mirai) thấp nhất)
        cand = np.flatnonzero(mask)
        i = cand[np.argmin(p[cand])] if case == "mirai_bi_bo_sot" else cand[np.argmax(p[cand])]
        sv = _shap_values(model, Xte.iloc[[i]])[0, :, ci]
        order = np.argsort(-np.abs(sv))[:TOP_LOCAL]
        found[case] = {"hash": info_te["Hash"].iloc[i], "arch": info_te["Arch"].iloc[i], "label": yte[i],
                       "pred": pred[i], "p_mirai": float(p[i]), "n_cases": int(mask.sum())}
        rows += [{"case": case, **found[case], "rank": r + 1, "feature": Xte.columns[j],
                  "value": float(Xte.iat[i, j]), "shap_mirai": float(sv[j])} for r, j in enumerate(order)]
    return pd.DataFrame(rows), found


def _length_flags(cols, df_tr) -> pd.DataFrame:
    rows = []
    for c in cols:
        r = {n: spearmanr(df_tr[c], df_tr[n], nan_policy="omit")[0] for n in data.LENGTH_COLS}
        rows.append({"feature": c, **{f"rho_{n}": v for n, v in r.items()},
                     "co_loi_tat_do_dai": bool(np.nanmax(np.abs(list(r.values()))) > 0.8)})
    return pd.DataFrame(rows)


def _cost(model, X) -> dict:
    expl = shap.TreeExplainer(model.booster)
    t_pred, t_shap = [], []
    for i in range(min(N_LAT, len(X))):
        row = X.iloc[[i]]
        t = time.perf_counter()
        model.predict(row)
        t_pred.append((time.perf_counter() - t) * 1e3)
        t = time.perf_counter()
        expl.shap_values(row)
        t_shap.append((time.perf_counter() - t) * 1e3)
    p50 = lambda v: float(np.percentile(v, 50))  # noqa: E731
    return {"predict_p50_ms": p50(t_pred), "shap_p50_ms": p50(t_shap), "shap_p95_ms": float(np.percentile(t_shap, 95)),
            "ti_le_shap_tren_predict": p50(t_shap) / max(p50(t_pred), 1e-9), "n_mau": len(t_pred)}


def _compact(X, y, tr, te) -> tuple:
    """Bước 8 (tùy chọn): mô hình gọn K* của exp_select, SHAP cân bằng trên test."""
    if not os.path.exists(SELECT_PATH):
        return None, None
    with open(SELECT_PATH, encoding="utf-8") as f:
        sel = json.load(f)
    cols = [c for c in sel["selected_features"] if c in X.columns]
    kw = {k: int(v) for k, v in sel.get("compact_config", {}).items()}
    m = zoo.build("lgbm", **kw).fit(X.loc[tr, cols], y[tr])
    Xte, yte = X.loc[te, cols], y[te]
    idx = _sample(Xte, yte, SHAP_ROWS)
    imp = _per_class(_shap_values(m, Xte.iloc[idx]), yte[idx], m.classes_, cols)
    imp = imp.sort_values("balanced", ascending=False).rename_axis("feature").reset_index()
    return imp, {"K": len(cols), "config": kw, "top10": list(imp["feature"][:10])}


# ----------------------------------------------------------------------
# Hình
# ----------------------------------------------------------------------
def _fig_global(imp: pd.DataFrame):
    top = imp.head(TOP)[::-1]
    fig, ax = report.new_fig(8, 7)
    ax.barh(top["feature"], top["shap_balanced"], color="#2a78d6")
    ax.set(xlabel="mean|SHAP| cân bằng theo lớp", title="Top-20 đặc trưng toàn cục (family, lgbm, SHAP trên test)")
    report.save_fig(fig, EXP, "global_top20")


def _fig_per_family(per_fam: pd.DataFrame):
    classes = list(per_fam["label"].unique())
    fig, axes = report.new_fig(5 * len(classes), 5, ncols=len(classes))
    for ax, c in zip(np.atleast_1d(axes), classes):
        g = per_fam[per_fam["label"] == c][::-1]
        ax.barh(g["feature"], g["mean_abs_shap"], color="#eb6834")
        ax.set(title=f"{c}", xlabel="mean|SHAP| (đầu ra lớp, trên Hash lớp đó)")
        ax.tick_params(axis="y", labelsize=7)
    fig.suptitle("Top-10 đặc trưng theo từng lớp")
    fig.tight_layout()
    report.save_fig(fig, EXP, "per_family_top10")


def _fig_beeswarm(sv_mirai, X):
    import matplotlib.pyplot as plt
    shap.summary_plot(sv_mirai, X, max_display=15, show=False, plot_size=(9, 7))
    fig = plt.gcf()
    fig.axes[0].set_title("Beeswarm SHAP cho đầu ra Mirai (mẫu test)")
    fig.axes[0].set_xlabel("Giá trị SHAP (đẩy về Mirai > 0)")
    report.save_fig(fig, EXP, "beeswarm_mirai")


def _fig_arch(jac: pd.DataFrame):
    fig, ax = report.new_fig(6, 5)
    im = ax.imshow(jac.to_numpy(), vmin=0, vmax=1, cmap="Blues")
    ax.set_xticks(range(len(jac)), jac.columns)
    ax.set_yticks(range(len(jac)), jac.index)
    for i in range(len(jac)):
        for j in range(len(jac)):
            ax.text(j, i, f"{jac.iat[i, j]:.2f}", ha="center", va="center",
                    color="white" if jac.iat[i, j] > 0.6 else "black")
    fig.colorbar(im, ax=ax, label="Jaccard top-20")
    ax.set_title("Độ ổn định giải thích giữa kiến trúc (top-20 SHAP)")
    report.save_fig(fig, EXP, "arch_jaccard")


def _fig_local(local: pd.DataFrame):
    cases = list(local["case"].unique())
    if not cases:
        return
    fig, axes = report.new_fig(14, 4 * ((len(cases) + 1) // 2), nrows=(len(cases) + 1) // 2, ncols=2)
    axes = np.atleast_1d(axes).ravel()
    for ax, case in zip(axes, cases):
        g = local[local["case"] == case][::-1]
        lab = [f"{f} = {v:.3g}" for f, v in zip(g["feature"], g["value"])]
        ax.barh(lab, g["shap_mirai"], color=np.where(g["shap_mirai"] > 0, "#eb6834", "#2a78d6"))
        r = g.iloc[0]
        ax.set_title(f"{CASES[case]}\n{r['arch']} · nhãn {r['label']} → đoán {r['pred']} · P(Mirai)={r['p_mirai']:.3f}",
                     fontsize=9)
        ax.set_xlabel("Đóng góp SHAP vào đầu ra Mirai")
        ax.tick_params(axis="y", labelsize=7)
    for ax in axes[len(cases):]:
        ax.axis("off")
    fig.tight_layout()
    report.save_fig(fig, EXP, "local_cases")


# ----------------------------------------------------------------------
def run() -> dict:
    t0 = time.time()
    with threadpool_limits(limits=cfg.N_JOBS):
        df = data.aligned()
        split = splits.get_split(df)
        X, y, info = data.get_xy(df, "family", "all")
        tr, va, te = splits.masks(info["Hash"], split)
        model = zoo.build("lgbm").fit(X[tr], y[tr])
        Xte, yte, info_te = X[te], y[te], info[te].reset_index(drop=True)
        labels = sorted(set(y[tr]))
        pred = model.predict(Xte)
        res = metrics.evaluate(yte, pred, labels)
        lo, hi = metrics.bootstrap_ci(yte, pred, n=N_CI, labels=labels)
        print(f"[explain] mô hình chính: test macro-F1 {res['macro_f1']:.3f} [{lo:.3f}, {hi:.3f}]")

        # Bước 1-2: SHAP toàn cục / theo lớp
        idx = _sample(Xte, yte, SHAP_ROWS)
        sv = _shap_values(model, Xte.iloc[idx])
        pc = _per_class(sv, yte[idx], model.classes_, X.columns)
        imp = pc.rename(columns={c: f"shap_{c}" for c in pc.columns})
        imp["gain"] = model.booster.booster_.feature_importance(importance_type="gain")

        # Bước 3: permutation trên validation (chỉ cột có gain > 0)
        used = list(imp.index[imp["gain"] > 0])
        imp["permutation"] = _permutation(model, X[va], y[va], used)
        print(f"[explain] permutation xong trên {len(used)} cột có gain > 0 ({time.time() - t0:.0f}s)")
        for m in ("shap_balanced", "gain", "permutation"):
            imp[f"rank_{m}"] = imp[m].rank(ascending=False, method="min")
        imp = imp.sort_values("shap_balanced", ascending=False).rename_axis("feature").reset_index()
        # SHAP cân bằng trên VALIDATION: so với permutation trên cùng tập (cùng mục tiêu cân bằng lớp)
        iv = _sample(X[va], y[va], SHAP_ROWS)
        imp["shap_val_balanced"] = _per_class(_shap_values(model, X[va].iloc[iv]), y[va][iv], model.classes_,
                                              X.columns)["balanced"].reindex(imp["feature"]).to_numpy()
        tops = {m: list(imp.sort_values(c, ascending=False)["feature"][:TOP])
                for m, c in (("shap", "shap_balanced"), ("gain", "gain"), ("permutation", "permutation"),
                             ("shap_val", "shap_val_balanced"))}
        mj = pd.DataFrame([{"a": a, "b": b, "jaccard_top20": _jaccard(tops[a], tops[b])}
                           for i, a in enumerate(tops) for b in list(tops)[i + 1:]])
        per_fam = pd.concat([pd.DataFrame({"label": c, "rank": range(1, TOP_FAMILY + 1),
                                           "feature": _top(pc[c], TOP_FAMILY),
                                           "mean_abs_shap": pc[c].sort_values(ascending=False)[:TOP_FAMILY].to_numpy()})
                             for c in pc.columns if c != "balanced"], ignore_index=True)

        # Bước 4: ổn định giữa kiến trúc
        arch_top, arch_jac, arch_common, arch_noise = _arch_stability(df, split)
        off = arch_jac.to_numpy()[~np.eye(len(arch_jac), dtype=bool)]

        # Bước 5-7
        local, found = _local_cases(model, Xte, yte, info_te)
        flags = _length_flags(tops["shap"], df[df["Hash"].isin(split["train"])])
        cost = _cost(model, Xte)
        compact, compact_info = _compact(X, y, tr, te)

        ci = model.classes_.index(MIRAI)
        _fig_beeswarm(sv[:, :, ci], Xte.iloc[idx])
        direction = _direction(sv[:, :, ci], Xte.iloc[idx], list(imp['feature'][:TOP]))

    report.save_csv(imp, EXP, "global_top")
    report.save_csv(per_fam, EXP, "per_family_top")
    report.save_csv(mj, EXP, "method_jaccard")
    report.save_csv(arch_top, EXP, "arch_top")
    report.save_csv(arch_jac.rename_axis("arch").reset_index(), EXP, "arch_jaccard")
    report.save_csv(arch_noise, EXP, "arch_noise_baseline")
    report.save_csv(local, EXP, "local_cases")
    report.save_csv(direction, EXP, "shap_direction")
    report.save_csv(flags, EXP, "length_flags")
    report.save_csv(pd.DataFrame([cost]), EXP, "cost")
    if compact is not None:
        report.save_csv(compact, EXP, "compact_top")
    _fig_global(imp)
    _fig_per_family(per_fam)
    _fig_arch(arch_jac)
    _fig_local(local)

    out = {
        "task": "family", "fset": "all", "split_id": split["split_id"],
        "model": {"name": "lgbm", "test_macro_f1": round(res["macro_f1"], 4), "ci": [round(lo, 4), round(hi, 4)],
                  "test_mcc": round(res["mcc"], 4)},
        "n_shap_test": int(len(idx)),
        "top10_global": tops["shap"][:10],
        "method_jaccard_top20": {f"{r.a}~{r.b}": round(r.jaccard_top20, 3) for r in mj.itertuples()},
        "arch_jaccard_mean": round(float(off.mean()), 3),
        "arch_jaccard_min": round(float(off.min()), 3),
        "arch_common_top20": arch_common,
        "arch_jaccard_nua_vs_nua": arch_noise.set_index("arch")["jaccard_nua_vs_nua"].round(3).to_dict(),
        "local_cases": found,
        "length_flags": list(flags.loc[flags["co_loi_tat_do_dai"], "feature"]),
        "cost": {k: round(v, 3) if isinstance(v, float) else v for k, v in cost.items()},
        "compact": compact_info,
        "caveats": [
            f"SHAP mô hình chính trên mẫu phân tầng {len(idx)}/{len(Xte)} Hash test (giữ mọi Hash lớp < 50); "
            f"mỗi kiến trúc <= {ARCH_SHAP_ROWS} Hash.",
            f"Permutation importance trên validation, n_repeats={PERM_REPEATS}, chỉ {len(used)} cột có gain > 0 "
            "(các cột còn lại = 0 đúng).",
            f"Mô hình riêng kiến trúc bỏ lớp < {MIN_ARCH_CLASS} Hash trong train của kiến trúc đó (xem arch_top.csv).",
            "Thời gian đo bằng Python trên máy trạm, KHÔNG phải thiết bị IoT.",
            NOTES["lime"],
            "Phản biện độc lập 2026-10-21: thêm nền nhiễu Jaccard (2 nửa train cùng kiến trúc) và SHAP trên validation "
            "để so với permutation cùng tập.",
        ],
        "runtime_s": round(time.time() - t0, 1),
    }
    report.save_json({**out, "notes": NOTES}, EXP, "summary")
    return out


if __name__ == "__main__":
    print(json.dumps(run(), ensure_ascii=False, indent=1, default=str)[:4000])
