"""
Kiểm tra TÍNH HỢP LỆ NỘI DUNG của phần đặc trưng (không chỉ thủ tục): trả lời các phản biện về lối tắt kiến trúc, độ dài,
tiêu chí chọn K, ổn định theo họ, tiền xử lý của hồi quy logistic. Không đổi kết quả chính.

  V1 arch_signature.csv     mô hình chỉ dùng chỉ báo 'thiếu' / chỉ one-hot kiến trúc dự đoán họ tốt cỡ nào; bỏ cột thiếu theo kiến trúc;
                            tỉ lệ nhãn theo kiến trúc
  V2 length_per_arch.csv    Spearman của top-20 SHAP với n_strace / n_pcap TRONG TỪNG kiến trúc;
     length_stat_type.csv   tỉ lệ cột strace mean/std/max có |rho| > 0,5 với n_strace (gộp và từng kiến trúc);
     length_ablation.csv    bỏ cột strace có |rho| > 0,5 với độ dài ở ít nhất một kiến trúc, so macro-F1 (split chính, LOAO ARM, x86)
  V3 shap_direction_subsets.csv  hướng tác động lên Mirai của top-10 SHAP: tất cả / bản ghi ngắn / dài / từng kiến trúc
  V4 shap_by_syscall.csv    SHAP cân bằng gộp 3 thống kê (mean/std/max) của cùng một biến
  V5 k_criteria.csv         đường K theo nhiều tiêu chí: macro-F1 5 lớp, macro-F1 3 lớp lớn, MCC, log-loss, và macro-F1 malfam
  V6 shap_per_class_stability.csv  Jaccard top-10 SHAP của từng họ giữa các bản sao bootstrap
  V7 logreg_indicator.csv   hồi quy logistic có / không cột chỉ báo thiếu
"""

import re
import time

import numpy as np
import pandas as pd
from scipy.stats import spearmanr
from sklearn.impute import SimpleImputer
from sklearn.linear_model import LogisticRegression
from sklearn.metrics import log_loss
from sklearn.pipeline import make_pipeline
from sklearn.preprocessing import StandardScaler
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, metrics, report, splits, zoo
from offline import exp_select as S
from offline import exp_select_sens as SS
from offline.exp_explain import _jaccard, _per_class, _sample, _shap_values, _top

EXP = "validity"
TOP_N = 20
MIN_N = 30


def _fit_eval(X, y, tr, te, name, rows, extra=None, **kw):
    m = zoo.build("lgbm", **kw).fit(X[tr], y[tr])
    p = m.predict(X[te])
    labels = sorted(set(y[te]) & set(y[tr]))
    r = metrics.evaluate(y[te], p, labels)
    major = metrics.major_f1(y[te], p, labels)
    rows.append({"model": name, "n_features": X.shape[1], "n_test": int(te.sum()), "macro_f1": r["macro_f1"],
                 "macro_f1_lop_lon": None if np.isnan(major) else major, "mcc": r["mcc"], **(extra or {})})
    print(f"[validity] {name}: macro-F1 {r['macro_f1']:.3f}")
    return m


def _rho(a, b) -> float:
    a, b = np.asarray(a, dtype=float), np.asarray(b, dtype=float)
    ok = ~(np.isnan(a) | np.isnan(b))
    return spearmanr(a[ok], b[ok])[0] if ok.sum() >= MIN_N and np.ptp(a[ok]) > 0 and np.ptp(b[ok]) > 0 else np.nan


def _rank_corr(X: pd.DataFrame, n: pd.Series) -> pd.Series:
    return X.rank().corrwith(n.rank())


def run() -> dict:
    t0 = time.time()
    out = {}
    with threadpool_limits(limits=cfg.N_JOBS):
        df = data.aligned()
        split = splits.get_split(df)
        sub, _ = data.task_frame(df, "family")
        X, y, info = data.get_xy(df, "family", "all")
        tr, va, te = splits.masks(info["Hash"], split)
        arch, nS, nP = sub["Arch"].to_numpy(), sub["n_strace"], sub["n_pcap"]
        top20 = list(pd.read_csv(f"{cfg.OFFLINE_RESULTS_DIR}/explain/global_top.csv")["feature"][:TOP_N])

        # ---------------- V1: dấu hiệu kiến trúc
        rows = []
        ratio = pd.crosstab(pd.Series(arch, name="Arch"), pd.Series(y, name="label"), normalize="index").round(4)
        na_cols = [c for c in X.columns if X[c].isna().any()]
        ind = X[na_cols].isna().astype("float32")
        ind.columns = [f"isna_{c}" for c in na_cols]
        onehot = pd.get_dummies(pd.Series(arch), dtype="float32")
        _fit_eval(ind, y, tr, te, f"chỉ chỉ báo thiếu ({len(na_cols)} cột)", rows)
        _fit_eval(onehot, y, tr, te, "chỉ one-hot kiến trúc", rows)
        c_common = data.feature_columns(sub.columns, "all:common")
        _fit_eval(X[c_common], y, tr, te, "all:common (bỏ cột chỉ có ở một số kiến trúc)", rows)
        _fit_eval(X, y, tr, te, "all (như báo cáo)", rows)
        arch_sig = pd.DataFrame(rows)
        report.save_csv(arch_sig, EXP, "arch_signature")
        report.save_csv(ratio.rename_axis("Arch").reset_index(), EXP, "label_ratio_by_arch")
        out["arch_signature"] = arch_sig.round(4).to_dict("records")
        out["label_ratio_by_arch"] = ratio.to_dict("index")

        # ---------------- V2: độ dài theo từng kiến trúc
        archs = sorted(set(arch))
        trm = np.asarray(tr)
        rows = []
        for f in top20:
            r = {"feature": f}
            for a in archs:
                m = trm & (arch == a)
                r[f"rho_n_strace_{a}"] = _rho(X.loc[m, f], nS[m])
                r[f"rho_n_pcap_{a}"] = _rho(X.loc[m, f], nP[m])
            rows.append(r)
        lp = pd.DataFrame(rows)
        lp["max_abs_rho"] = lp.drop(columns="feature").abs().max(axis=1)
        report.save_csv(lp, EXP, "length_per_arch")
        st_cols = [c for c in X.columns if c.startswith("strace_sem_")]
        corr = {"gộp": _rank_corr(X.loc[trm, st_cols], nS[trm])}
        for a in archs:
            m = trm & (arch == a)
            corr[a] = _rank_corr(X.loc[m, st_cols], nS[m])
        corr = pd.DataFrame(corr)
        stat = pd.Series([re.search(r"_(mean|std|max)$", c).group(1) for c in st_cols], index=st_cols)
        ts = corr.abs().gt(0.5).groupby(stat).mean().round(3)
        ts["n_cols"] = stat.value_counts()
        report.save_csv(ts.rename_axis("stat").reset_index(), EXP, "length_stat_type")
        drop = list(corr.index[corr.drop(columns="gộp").abs().max(axis=1) > 0.5])
        keep_cols = [c for c in X.columns if c not in set(drop)]
        rows = []
        _fit_eval(X, y, tr, te, "all - split chính", rows, {"eval": "split chính"})
        _fit_eval(X[keep_cols], y, tr, te, f"all trừ {len(drop)} cột strace tương quan độ dài - split chính", rows,
                  {"eval": "split chính"})
        for a in ("ARM", "x86"):
            sp = splits.loao(df, a)
            tr2, _, te2 = splits.masks(info["Hash"], sp)
            _fit_eval(X, y, tr2, te2, f"all - giữ lại {a}", rows, {"eval": f"LOAO {a}"})
            _fit_eval(X[keep_cols], y, tr2, te2, f"all trừ {len(drop)} cột - giữ lại {a}", rows, {"eval": f"LOAO {a}"})
        la = pd.DataFrame(rows)
        report.save_csv(la, EXP, "length_ablation")
        out["length"] = {"n_drop": len(drop), "stat_type": ts.to_dict("index"), "ablation": la.round(4).to_dict("records"),
                         "top20_max_abs_rho_per_arch": lp.set_index("feature")["max_abs_rho"].round(3).to_dict()}

        # ---------------- V3, V4: hướng SHAP theo tập con, SHAP gộp theo biến
        model = zoo.build("lgbm").fit(X[tr], y[tr])
        Xte, yte = X[te].reset_index(drop=True), y[te]
        a_te, n_te = arch[te], nS.to_numpy()[te]
        idx = _sample(Xte, yte, 2000)
        sv = _shap_values(model, Xte.iloc[idx])
        ci = model.classes_.index("Mirai")
        a_s, n_s, y_s = a_te[idx], n_te[idx], yte[idx]
        subsets = {"tất cả": np.ones(len(idx), bool), "bản ghi ngắn (n_strace < 100)": n_s < 100,
                   "bản ghi dài (n_strace >= 500)": n_s >= 500,
                   "Mirai thật, bản ghi dài (>= 500)": (y_s == "Mirai") & (n_s >= 500)}
        for a in archs:
            subsets[f"kiến trúc {a}"] = a_s == a
        rows = []
        for f in top20[:10]:
            j = Xte.columns.get_loc(f)
            v = Xte.iloc[idx, j].to_numpy(dtype=float)
            r = {"feature": f}
            for k, m in subsets.items():
                r[f"rho[{k}]"] = _rho(v[m], sv[m, j, ci])
                r[f"n[{k}]"] = int(m.sum())
            rows.append(r)
        report.save_csv(pd.DataFrame(rows), EXP, "shap_direction_subsets")
        bal = _per_class(sv, y_s, model.classes_, X.columns)["balanced"]
        base = bal.groupby(lambda c: re.sub(r"_(mean|std|max)$", "", c)).sum().sort_values(ascending=False)
        n_stats = bal.groupby(lambda c: re.sub(r"_(mean|std|max)$", "", c)).size()
        by = pd.DataFrame({"variable": base.index, "shap_sum_stats": base.to_numpy(), "n_columns": n_stats[base.index].to_numpy()})
        by["top_column"] = [bal[[c for c in X.columns if re.sub(r"_(mean|std|max)$", "", c) == v]].idxmax() for v in by["variable"]]
        report.save_csv(by.head(30), EXP, "shap_by_syscall")
        out["shap_by_variable_top10"] = by.head(10).round(4).to_dict("records")
        print(f"[validity] V1-V4 xong ({time.time() - t0:.0f}s)")

        # ---------------- V5: tiêu chí chọn K
        keep = S._informative(X[tr])
        Xk = X[keep]
        Xtr, ytr, Xva, yva = Xk[tr], y[tr], Xk[va], y[va]
        labels = sorted(set(y))
        _, _, order = SS._variant("V0", Xk, y, Xtr, ytr, Xva, yva, labels, splits.kfold(ytr), [])
        mal_tr, mal_va = ytr != "Benign", yva != "Benign"
        rows = []
        for k in S.K_GRID + [Xk.shape[1]]:
            cols = order[:k] if k < Xk.shape[1] else list(Xk.columns)
            m = zoo.build("lgbm", **S.FAST).fit(Xtr[cols], ytr)
            p, pr = m.predict(Xva[cols]), m.predict_proba(Xva[cols])
            r = metrics.evaluate(yva, p, labels)
            m2 = zoo.build("lgbm", **S.FAST).fit(Xtr.loc[mal_tr, cols], ytr[mal_tr])
            ml = sorted(set(yva[mal_va]) & set(ytr[mal_tr]))
            r2 = metrics.evaluate(yva[mal_va], m2.predict(Xva.loc[mal_va, cols]), ml)
            rows.append({"K": k, "macro_f1_5": r["macro_f1"], "macro_f1_lop_lon": metrics.major_f1(yva, p, labels),
                         "mcc": r["mcc"], "log_loss": log_loss(yva, pr, labels=m.classes_),
                         "malfam_macro_f1": r2["macro_f1"], "malfam_macro_f1_lop_lon": metrics.major_f1(
                             yva[mal_va], m2.predict(Xva.loc[mal_va, cols]), ml)})
        kc = pd.DataFrame(rows)
        report.save_csv(kc, EXP, "k_criteria")
        pick = {}
        for c in kc.columns[1:]:
            best = kc[c].min() if c == "log_loss" else kc[c].max()
            tol = 0.01 if c != "log_loss" else best * 1.05
            ok = kc[kc[c] <= tol] if c == "log_loss" else kc[kc[c] >= best - tol]
            pick[c] = {"K_best": int(kc.loc[(kc[c].idxmin() if c == "log_loss" else kc[c].idxmax()), "K"]),
                       "K_tol": int(ok["K"].iloc[0])}
        out["k_criteria"] = pick
        print(f"[validity] V5 xong ({time.time() - t0:.0f}s)")

        # ---------------- V6: ổn định SHAP theo họ (bootstrap)
        rng = np.random.default_rng(cfg.OFFLINE_SEED)
        B = 6
        Xs, ys = Xte.iloc[idx], yte[idx]
        reps = []
        for b in range(B):
            bi = np.concatenate([rng.choice(np.flatnonzero(y[tr] == c), (y[tr] == c).sum(), replace=True)
                                 for c in np.unique(y[tr])])
            mb = zoo.build("lgbm").fit(X[tr].iloc[bi], y[tr][bi])
            reps.append(_per_class(_shap_values(mb, Xs), ys, mb.classes_, X.columns))
            print(f"[validity] V6 bản sao {b + 1}/{B}")
        rows = []
        for c in [c for c in reps[0].columns if c != "balanced"]:
            js = [_jaccard(_top(reps[i][c], 10), _top(reps[j][c], 10)) for i in range(B) for j in range(i + 1, B)]
            rows.append({"label": c, "n_train": int((y[tr] == c).sum()), "n_shap_rows": int((ys == c).sum()),
                         "jaccard_top10_mean": float(np.mean(js)), "jaccard_top10_min": float(np.min(js))})
        pcs = pd.DataFrame(rows)
        report.save_csv(pcs, EXP, "shap_per_class_stability")
        out["shap_per_class_stability"] = pcs.round(3).to_dict("records")

        # ---------------- V7: hồi quy logistic có / không chỉ báo thiếu
        rows = []
        for ind_flag in (False, True):
            lr = make_pipeline(SimpleImputer(strategy="median", keep_empty_features=True, add_indicator=ind_flag),
                               StandardScaler(), LogisticRegression(max_iter=2000, class_weight="balanced"))
            lr.fit(X[tr], y[tr])
            p = lr.predict(X[te])
            labs = sorted(set(y[te]) & set(y[tr]))
            r = metrics.evaluate(y[te], p, labs)
            rows.append({"model": f"logreg add_indicator={ind_flag}", "macro_f1": r["macro_f1"], "mcc": r["mcc"],
                         "macro_f1_lop_lon": metrics.major_f1(y[te], p, labs)})
            print(f"[validity] logreg add_indicator={ind_flag}: {r['macro_f1']:.3f}")
        lg = pd.DataFrame(rows)
        report.save_csv(lg, EXP, "logreg_indicator")
        out["logreg"] = lg.round(4).to_dict("records")

    out["runtime_s"] = round(time.time() - t0, 1)
    report.save_json(out, EXP, "summary")
    return out
