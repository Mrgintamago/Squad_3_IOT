"""
Phân tích độ nhạy cho phần tiền xử lý và chọn đặc trưng (bổ sung cho exp_select; KHÔNG đổi kết quả chính).

Mục đích: kiểm tra các điểm yếu của quy trình chọn đặc trưng bằng số liệu thay vì sửa kết quả đã báo cáo.

  A. Tiền xử lý
     dropped_bias.csv      Hash bị bỏ khi căn chỉnh 3 nguồn: tỉ lệ giữ theo họ và kiến trúc (có lệch nhãn không?)
     dup_groups.csv        nhóm Hash có bản ghi strace giống hệt: số nhóm, nhóm đa nhãn, phân bố train/val/test
     dup_test.csv          macro-F1 / macro-F1 3 lớp lớn / MCC của mô hình gọn và đầy đủ trên test: toàn bộ,
                           bỏ Hash trùng bản ghi với train, bỏ Hash thuộc nhóm đa nhãn
  B. Độ nhạy chọn đặc trưng (mỗi biến thể chạy lại bước 2-4 của exp_select, chỉ dùng train + val)
     variants.csv          V0 = tái hiện exp_select; V1 = chia fold theo nhóm bản ghi trùng (StratifiedGroupKFold);
                           V2 = MI có thêm chỉ báo 'thiếu' + mẫu SHAP phân tầng theo lớp.
                           Mỗi biến thể: K* theo quy tắc dung sai 0,01 và quy tắc 1 sai số chuẩn (bootstrap val),
                           Jaccard tập top-100 so với exp_select, Nogueira / Jaccard giữa fold.
     k_curve_variants.csv  đường K (đồng thuận đã tỉa) của từng biến thể
     k_seed_noise.csv      macro-F1 val theo K qua 5 seed LightGBM (nhiễu do mô hình, không do dữ liệu)
     k_curve_pruned.csv    đường K của mi/gain/shap CÓ tỉa Spearman (so công bằng với đồng thuận đã tỉa)
  summary.json
"""

import json
import os
import time

import numpy as np
import pandas as pd
from sklearn.feature_selection import mutual_info_classif
from sklearn.model_selection import StratifiedGroupKFold
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, exp_select as S, features, metrics, report, splits, zoo

EXP = "select_sens"
SEEDS = (42, 7, 13, 29, 101)
SHAP_PER_CLASS = 300


def _se(y_true, y_pred, labels) -> float:
    lo, hi = metrics.bootstrap_ci(y_true, y_pred, n=S.N_CI, labels=labels)
    return (hi - lo) / 3.92


# ----------------------------------------------------------------------
# A. Tiền xử lý
# ----------------------------------------------------------------------
def _dropped_bias(full, df) -> pd.DataFrame:
    # Nhãn Unknown luôn bị bỏ (và gần như luôn thiếu strace), nên bảng tính trên Hash CÓ nhãn để thấy lệch thật
    full = full[~full["MalwareFamily"].isin(cfg.DROP_LABELS)]
    full = full.assign(kept=full["Hash"].isin(set(df["Hash"])))
    rows = []
    for key in ("MalwareFamily", "Arch"):
        g = full.groupby(key)["kept"].agg(n_full="size", n_kept="sum")
        g["pct_kept"] = g["n_kept"] / g["n_full"]
        rows.append(g.reset_index().rename(columns={key: "value"}).assign(by=key))
    out = pd.concat(rows, ignore_index=True)[["by", "value", "n_full", "n_kept", "pct_kept"]]
    return out


def _dup_groups(df, split) -> tuple:
    d = df[["Hash", "Arch", "MalwareFamily", "strace_sig"]].copy()
    where = {h: k for k in ("train", "val", "test") for h in split[k]}
    d["part"] = d["Hash"].map(where)
    g = d.groupby("strace_sig").agg(n=("Hash", "size"), n_labels=("MalwareFamily", "nunique"),
                                    n_parts=("part", "nunique"))
    multi = g[g["n"] > 1]
    ml = set(g.index[g["n_labels"] > 1])
    tr_sig = set(d.loc[d["part"] == "train", "strace_sig"])
    te = d[d["part"] == "test"]
    summary = {
        "n_hash": int(len(d)), "n_sig": int(len(g)), "n_sig_gt1_hash": int(len(multi)),
        "n_hash_in_dup_group": int(multi["n"].sum()), "n_sig_multilabel": int(len(ml)),
        "n_hash_in_multilabel_group": int(d["strace_sig"].isin(ml).sum()),
        "n_sig_across_parts": int((g["n_parts"] > 1).sum()),
        "test_n": int(len(te)), "test_sig_in_train": int(te["strace_sig"].isin(tr_sig).sum()),
        "test_in_multilabel_group": int(te["strace_sig"].isin(ml).sum()),
    }
    by = (d.assign(dup=d["strace_sig"].map(g["n"]) > 1, ml=d["strace_sig"].isin(ml))
          .groupby(["part", "MalwareFamily"]).agg(n=("Hash", "size"), n_in_dup_group=("dup", "sum"),
                                                  n_in_multilabel_group=("ml", "sum")).reset_index())
    return by, summary, ml, tr_sig


def _subset_row(name, model, cols, X, y, labels, mask, tag) -> dict:
    p = model.predict(X.loc[mask, cols])
    yt = y[mask]
    r = metrics.evaluate(yt, p, labels)
    lo, hi = metrics.bootstrap_ci(yt, p, n=S.N_CI, labels=labels)
    major = metrics.major_f1(yt, p, labels)
    return {"model": name, "subset": tag, "n_test": int(mask.sum()), "macro_f1": r["macro_f1"], "ci_lo": lo,
            "ci_hi": hi, "macro_f1_lop_lon": None if np.isnan(major) else major, "mcc": r["mcc"]}


# ----------------------------------------------------------------------
# B. Độ nhạy chọn đặc trưng
# ----------------------------------------------------------------------
def _strat_idx(y, rng, per_class) -> np.ndarray:
    idx = []
    for c in np.unique(y):
        ids = np.flatnonzero(y == c)
        idx += list(rng.choice(ids, min(per_class, len(ids)), replace=False))
    return np.array(sorted(idx))


def _fold_rankings(X, y, rng, folds, mi_isna=False, strat_shap=False) -> dict:
    """Như exp_select._fold_rankings nhưng nhận danh sách fold và hai tuỳ chọn biến thể."""
    out = {"mi": [], "gain": [], "shap": []}
    na_cols = [c for c in X.columns if X[c].isna().any()]
    for k, (tr, ho) in enumerate(folds):
        t = time.time()
        Xtr, ytr, Xho, yho = X.iloc[tr], y[tr], X.iloc[ho], y[ho]
        s = rng.choice(len(tr), min(S.MI_ROWS, len(tr)), replace=False)
        Xs = Xtr.iloc[s]
        mi = pd.Series(mutual_info_classif(Xs.fillna(Xs.median()).fillna(0), ytr[s],
                                           random_state=cfg.OFFLINE_SEED, n_jobs=cfg.N_JOBS), index=X.columns)
        if mi_isna and na_cols:
            ind = Xs[na_cols].isna().astype("float32")
            mi_ind = pd.Series(mutual_info_classif(ind, ytr[s], discrete_features=True,
                                                   random_state=cfg.OFFLINE_SEED), index=na_cols)
            mi[na_cols] = np.maximum(mi[na_cols], mi_ind)
        out["mi"].append(S._rank(mi))
        m = zoo.build("lgbm", **S.FAST).fit(Xtr, ytr)
        out["gain"].append(S._rank(pd.Series(m.booster.booster_.feature_importance(importance_type="gain"),
                                             index=X.columns)))
        h = _strat_idx(yho, rng, SHAP_PER_CLASS) if strat_shap else rng.choice(len(ho), min(S.SHAP_ROWS, len(ho)),
                                                                                 replace=False)
        out["shap"].append(S._rank(pd.Series(S._shap_balanced(m, Xho.iloc[h], yho[h]), index=X.columns)))
        print(f"[select_sens] fold {k + 1}/{len(folds)} ({time.time() - t:.0f}s)")
    return out


def _variant(name, X, y, Xtr, ytr, Xva, yva, labels, folds, ref_sel, **opt) -> tuple:
    rng = np.random.default_rng(cfg.OFFLINE_SEED)
    fr = _fold_rankings(Xtr, ytr, rng, folds, **opt)
    cons = pd.concat([r for v in fr.values() for r in v], axis=1).mean(axis=1).sort_values()
    order = S._prune(list(cons.index), Xtr, rng)
    curve = S._k_curve({"dong_thuan_da_tia": order}, Xtr, ytr, Xva, yva, labels, X.shape[1])
    c = curve.sort_values("K").reset_index(drop=True)
    k_tol = S._pick_k(curve, "dong_thuan_da_tia")
    best = c.loc[c["val_macro_f1"].idxmax()]
    m_best = zoo.build("lgbm", **S.FAST).fit(Xtr[order[:int(best["K"])]], ytr) if best["K"] < X.shape[1] else None
    se = _se(yva, m_best.predict(Xva[order[:int(best["K"])]]), labels) if m_best is not None else np.nan
    k_se = int(c.loc[c["val_macro_f1"] >= best["val_macro_f1"] - se, "K"].iloc[0]) if not np.isnan(se) else np.nan
    sets = [set(pd.concat([fr[m][i] for m in fr], axis=1).mean(axis=1).sort_values().index[:100]) for i in range(len(folds))]
    top100 = set(order[:100])
    row = {"variant": name, "K_star_tol0.01": k_tol, "K_star_1se": k_se, "val_best_K": int(best["K"]),
           "val_best_f1": float(best["val_macro_f1"]), "val_se": se,
           "jaccard_top100_vs_exp_select": len(top100 & set(ref_sel)) / len(top100 | set(ref_sel)),
           "nogueira_K100": S._nogueira(sets, X.shape[1]), "jaccard_folds_K100": S._jaccard(sets)}
    return row, curve.assign(variant=name), order


def multilabel_analysis(df=None, split=None) -> dict:
    """Nhóm bản ghi strace giống hệt nhưng khác nhãn (strace_sig đa nhãn): mô hình xử lý ra sao?
    Ghi multilabel_groups.csv (từng nhóm), multilabel_eval.csv (đánh giá), multilabel_test_cases.csv.
    So 2 cách: giữ nguyên nhãn (train đầy đủ) và loại các nhóm này khỏi train."""
    with threadpool_limits(limits=cfg.N_JOBS):
        df = data.aligned() if df is None else df
        split = splits.get_split(df) if split is None else split
        g = df.groupby("strace_sig")
        ml = df[g["MalwareFamily"].transform("nunique") > 1]
        grp = (ml.groupby("strace_sig").agg(n_hash=("Hash", "size"), arch=("Arch", lambda x: "|".join(sorted(set(x)))),
                                            n_strace=("n_strace", "median"), n_pcap_med=("n_pcap", "median"),
                                            labels=("MalwareFamily", lambda x: x.value_counts().astype(int).to_dict()))
               .reset_index())
        grp["strace_sig"] = grp["strace_sig"].str[:8]
        report.save_csv(grp.astype({"labels": str}), EXP, "multilabel_groups")
        X, y, info = data.get_xy(df, "family", "all")
        tr, va, te = splits.masks(info["Hash"], split)
        labels = sorted(set(y))
        keep = S._informative(X[tr])
        X = X[keep]
        in_ml = info["Hash"].isin(set(ml["Hash"])).to_numpy()
        sel_json = json.load(open(os.path.join(cfg.OFFLINE_RESULTS_DIR, "select", "selected_features.json"), encoding="utf-8"))
        sel = [c for c in sel_json["selected_features"] if c in X.columns]
        kw = {k: int(v) for k, v in sel_json["compact_config"].items()}
        rows, cases = [], []
        for train_tag, trm in (("train đầy đủ", tr), ("train bỏ nhóm đa nhãn", tr & ~in_ml)):
            for name, cols, mk in (("gọn K*=100", sel, kw), ("đầy đủ", list(X.columns), {})):
                m = zoo.build("lgbm", **mk).fit(X.loc[trm, cols], y[trm])
                for tag, mask in (("test toàn bộ", te), ("test trong nhóm đa nhãn", te & in_ml),
                                  ("test ngoài nhóm đa nhãn", te & ~in_ml)):
                    p = m.predict(X.loc[mask, cols])
                    r = metrics.evaluate(y[mask], p, labels)
                    rows.append({"train": train_tag, "model": name, "subset": tag, "n": int(mask.sum()),
                                 "accuracy": r["accuracy"], "macro_f1": r["macro_f1"], "mcc": r["mcc"],
                                 "recall_DarkNexus": r["per_class"]["DarkNexus"]["recall"] if (y[mask] == "DarkNexus").any() else None,
                                 "recall_Mirai": r["per_class"]["Mirai"]["recall"] if (y[mask] == "Mirai").any() else None})
                    if tag == "test trong nhóm đa nhãn" and train_tag == "train đầy đủ" and name == "đầy đủ":
                        c = pd.crosstab(pd.Series(y[mask], name="nhãn thật"), pd.Series(p, name="dự đoán"))
                        cases = c.reset_index()
        out = pd.DataFrame(rows)
        report.save_csv(out, EXP, "multilabel_eval")
        report.save_csv(pd.DataFrame(cases), EXP, "multilabel_test_cases")
        return {"n_groups": int(len(grp)), "n_hash": int(len(ml)), "eval": out.round(4).to_dict("records")}


def grouped_seed_variance(seeds=(42, 7, 13, 29, 101, 202, 303, 404)) -> pd.DataFrame:
    """Dao động macro-F1 của mô hình đầy đủ khi chia theo nhóm bản ghi trùng với nhiều seed (chia trong bộ nhớ,
    không ghi đè split). So với chia theo Hash cùng các seed. Một lần chia nhóm bị chi phối bởi nhóm lớn rơi vào phần nào."""
    with threadpool_limits(limits=cfg.N_JOBS):
        df = data.aligned()
        X, y, info = data.get_xy(df, "family", "all")
        rows = []
        for mode, mk in (("theo nhóm bản ghi trùng", splits.make_group_split), ("theo Hash", splits.make_split)):
            for sd in seeds:
                sp = mk(df, sd)
                tr, va, te = splits.masks(info["Hash"], sp)
                keep = S._informative(X[tr])
                m = zoo.build("lgbm").fit(X.loc[tr, keep], y[tr])
                labels = sorted(set(y[te]) & set(y[tr]))
                p = m.predict(X.loc[te, keep])
                r = metrics.evaluate(y[te], p, labels)
                major = metrics.major_f1(y[te], p, labels)
                rows.append({"split": mode, "seed": sd, "n_test": int(te.sum()),
                             "n_DarkNexus_test": int((y[te] == "DarkNexus").sum()), "n_Gafgyt_test": int((y[te] == "Gafgyt").sum()),
                             "n_Generic_test": int((y[te] == "Generic").sum()), "macro_f1": r["macro_f1"],
                             "macro_f1_lop_lon": major, "recall_DarkNexus": r["per_class"]["DarkNexus"]["recall"],
                             "mcc": r["mcc"]})
                print(f"[select_sens] {mode} seed {sd}: macro-F1 {r['macro_f1']:.3f} lớp lớn {major:.3f}")
        out = pd.DataFrame(rows)
        report.save_csv(out, EXP, "grouped_seed_variance")
        return out


def run() -> dict:
    t0 = time.time()
    with threadpool_limits(limits=cfg.N_JOBS):
        full = features.load_full()
        df = data.aligned(full)
        split = splits.get_split(df)

        # ---- A. tiền xử lý
        report.save_csv(_dropped_bias(full, df), EXP, "dropped_bias")
        by, dsum, ml_sigs, tr_sigs = _dup_groups(df, split)
        report.save_csv(by, EXP, "dup_groups")

        X, y, info = data.get_xy(df, "family", "all")
        tr, va, te = splits.masks(info["Hash"], split)
        labels = sorted(set(y))
        keep = S._informative(X[tr])
        X = X[keep]
        Xtr, ytr, Xva, yva = X[tr], y[tr], X[va], y[va]
        sig = info["Hash"].map(df.set_index("Hash")["strace_sig"])
        te_sig = sig[te].reset_index(drop=True)
        sel_json = json.load(open(os.path.join(cfg.OFFLINE_RESULTS_DIR, "select", "selected_features.json"),
                                  encoding="utf-8"))
        sel = [c for c in sel_json["selected_features"] if c in X.columns]
        kw = {k: int(v) for k, v in sel_json["compact_config"].items()}
        Xte, yte = X[te].reset_index(drop=True), y[te]
        masks = {"toàn bộ test": np.ones(len(yte), bool),
                 "bỏ Hash trùng bản ghi với train": ~te_sig.isin(tr_sigs).to_numpy(),
                 "bỏ Hash thuộc nhóm đa nhãn": ~te_sig.isin(ml_sigs).to_numpy()}
        rows = []
        for name, cols, mk in (("gọn K*=100", sel, kw), ("đầy đủ", list(X.columns), {})):
            m = zoo.build("lgbm", **mk).fit(Xtr[cols], ytr)
            rows += [_subset_row(name, m, cols, Xte, yte, labels, mask, tag) for tag, mask in masks.items()]
        dup_test = pd.DataFrame(rows)
        report.save_csv(dup_test, EXP, "dup_test")
        print(f"[select_sens] A xong ({time.time() - t0:.0f}s)\n{dup_test.round(4).to_string(index=False)}")

        # ---- B. độ nhạy chọn đặc trưng
        base_folds = splits.kfold(ytr)
        groups = sig[tr].to_numpy()
        grp_folds = list(StratifiedGroupKFold(5, shuffle=True, random_state=cfg.OFFLINE_SEED)
                         .split(np.zeros(len(ytr)), ytr, groups))
        vrows, curves, orders = [], [], {}
        for name, folds, opt in (("V0 tái hiện exp_select", base_folds, {}),
                                 ("V1 fold theo nhóm bản ghi trùng", grp_folds, {}),
                                 ("V2 MI có chỉ báo thiếu + SHAP phân tầng", base_folds,
                                  {"mi_isna": True, "strat_shap": True})):
            r, c, o = _variant(name, X, y, Xtr, ytr, Xva, yva, labels, folds, sel, **opt)
            vrows.append(r), curves.append(c)
            orders[name] = o
            print(f"[select_sens] {name}: {r} ({time.time() - t0:.0f}s)")
        report.save_csv(pd.DataFrame(vrows), EXP, "variants")
        report.save_csv(pd.concat(curves, ignore_index=True), EXP, "k_curve_variants")

        # nhiễu theo seed của LightGBM trên thứ hạng V0
        o0 = orders["V0 tái hiện exp_select"]
        noise = []
        for k in S.K_GRID:
            f = [S._f1(yva, zoo.build("lgbm", seed=s, **S.FAST).fit(Xtr[o0[:k]], ytr).predict(Xva[o0[:k]]), labels)
                 for s in SEEDS]
            noise.append({"K": k, "mean": np.mean(f), "sd": np.std(f, ddof=1), "min": np.min(f), "max": np.max(f)})
        report.save_csv(pd.DataFrame(noise), EXP, "k_seed_noise")

        # đường K có tỉa cho mi / gain / shap (V0)
        rng = np.random.default_rng(cfg.OFFLINE_SEED)
        fr = _fold_rankings(Xtr, ytr, rng, base_folds)
        pr = {}
        for k, v in fr.items():
            pr[k + "_da_tia"] = S._prune(list(pd.concat(v, axis=1).mean(axis=1).sort_values().index), Xtr, rng)
        report.save_csv(S._k_curve(pr, Xtr, ytr, Xva, yva, labels, X.shape[1]), EXP, "k_curve_pruned")

    out = {"dup": dsum, "variants": vrows, "dup_test": dup_test.round(4).to_dict("records"),
           "k_seed_noise": noise, "runtime_s": round(time.time() - t0, 1),
           "caveats": ["Không dùng test để chọn gì: dup_test chỉ đánh giá lại mô hình đã chọn trên các tập con của test.",
                       "V0 dùng cùng seed và thứ tự rút mẫu nên phải trùng tập đã chọn của exp_select (Jaccard = 1).",
                       "Quy tắc 1 sai số chuẩn dùng SE bootstrap của val ở K tốt nhất; val chỉ có ~10 Hash lớp hiếm.",
                       "Các biến thể dùng LightGBM nhanh (FAST) như exp_select."]}
    report.save_json(out, EXP, "summary")
    return out
