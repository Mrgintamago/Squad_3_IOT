"""
Kiểm tra bổ sung sau phản biện lần 3 (không đổi kết quả chính).
  P1 label_month_arch.csv      bảng chéo nhãn x tháng thu x kiến trúc cho mã độc (họ và đợt thu có lẫn nhau không)
  P2 presence_top10.csv        tỉ lệ Hash có giá trị > 0 của top-10 SHAP theo nhãn (dấu vân tay liên kết động?)
  P3 shap_malfam_nogroup.csv   SHAP cân bằng: family và malfam, có và không có nhóm 71 Hash (49 DarkNexus nhân bản)
  P4 malfam_selection.csv      chọn K trên malfam (không có Benign) và số đặc trưng SAR/PCAP/strace trong top-100
  P5 k_standardized.csv        K* theo từng thước đo với dung sai chuẩn hóa theo sai số bootstrap của chính thước đo đó
  P6 design_2x2.csv            số đặc trưng (100 / tất cả) x cấu hình (50 cây sâu 4 / 300 cây sâu 8) trên test, gồm log-loss, Brier, ECE
  P7 shapstab_methods.csv      độ biến thiên bootstrap của gain, SHAP và Jaccard SHAP~gain trong cùng bản sao
  P8 meta.json                 đếm cột (561 cột có NaN, cột chung, cột chỉ có ở một số kiến trúc điền 0)
Các số P6 chỉ mô tả lại mô hình đã chọn trên tập test (không dùng để chọn gì).
"""

import json
import os
import time

import numpy as np
import pandas as pd
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, metrics, report, splits, zoo
from offline import exp_explain as EX
from offline import exp_select as S
from offline import exp_select_sens as SS
from offline import exp_shapstab as SH

EXP = "validity3"
N_CI = 500
CL = ["Benign", "Mirai", "DarkNexus", "Gafgyt", "Generic"]
MAJOR3 = ["Benign", "Mirai", "DarkNexus"]


def _top(s, k):
    return list(s.sort_values(ascending=False).index[:k])


def _jac(a, b):
    a, b = set(a), set(b)
    return len(a & b) / len(a | b) if (a | b) else np.nan


def _shap_table(X, y, tr, te, name, excl=None):
    """Huấn luyện LightGBM mặc định, SHAP cân bằng trên mẫu test; trả (Series balanced, DataFrame theo lớp, recall DarkNexus)."""
    Xtr, ytr, Xte, yte = X[tr], y[tr], X[te], y[te]
    m = zoo.build("lgbm").fit(Xtr, ytr)
    idx = EX._sample(Xte.reset_index(drop=True), yte, 2000)
    sv = EX._shap_values(m, Xte.iloc[idx])
    pc = EX._per_class(sv, yte[idx], m.classes_, X.columns)
    labs = sorted(set(yte) & set(ytr))
    p = m.predict(Xte)
    rec = metrics.evaluate(yte, p, labs)["per_class"].get("DarkNexus", {}).get("recall")
    print(f"[validity3] SHAP {name}: n_test={int(te.sum())} recall DarkNexus={rec}")
    return pc["balanced"], pc, rec


def _conf_metrics(yt, yp, k):
    m = np.bincount(yt * k + yp, minlength=k * k).reshape(k, k)
    tp = np.diag(m).astype(float)
    den = m.sum(0) + m.sum(1)
    f1 = np.divide(2 * tp, den, out=np.zeros(k), where=den > 0)
    s = m.sum()
    c = np.trace(m)
    pk, tk = m.sum(0), m.sum(1)
    mcc = (c * s - (pk * tk).sum()) / max(np.sqrt((s ** 2 - (pk ** 2).sum()) * (s ** 2 - (tk ** 2).sum())), 1e-12)
    return f1, mcc


def run() -> dict:
    t0 = time.time()
    out = {}
    with threadpool_limits(limits=cfg.N_JOBS):
        df = data.aligned()
        split = splits.get_split(df)
        sub, _ = data.task_frame(df, "family")
        X, y, info = data.get_xy(df, "family", "all")
        tr, va, te = splits.masks(info["Hash"], split)
        top10 = list(pd.read_csv(f"{cfg.OFFLINE_RESULTS_DIR}/explain/global_top.csv")["feature"][:10])

        # ---- P1
        t = pd.to_datetime(df["sar_t0"])
        d = df.assign(thang=t.dt.to_period("M").astype(str))
        d = d[d["MalwareFamily"].isin(["Mirai", "DarkNexus", "Gafgyt", "Generic"])]
        p1 = d.groupby(["thang", "Arch", "MalwareFamily"]).size().rename("n").reset_index()
        report.save_csv(p1, EXP, "label_month_arch")
        out["label_x_month"] = d.groupby(["MalwareFamily", "thang"]).size().unstack(fill_value=0).to_dict("index")
        print("[validity3] P1 xong")

        # ---- P2
        rows = []
        for grp, mask in (("tất cả", np.ones(len(X), bool)), ("ARM", sub["Arch"].to_numpy() == "ARM"), ("không phải ARM", sub["Arch"].to_numpy() != "ARM")):
            for lab in CL:
                mk = mask & (y == lab)
                if mk.sum() == 0:
                    continue
                for f in top10:
                    v = X.loc[mk, f].to_numpy(dtype=float)
                    rows.append({"nhom_kien_truc": grp, "label": lab, "feature": f, "n": int(mk.sum()),
                                 "frac_gt0": float(np.nanmean(np.nan_to_num(v) > 0))})
        report.save_csv(pd.DataFrame(rows), EXP, "presence_top10")
        print("[validity3] P2 xong")

        # nhóm 71 Hash (nhiều DarkNexus nhất trong các chữ ký đa nhãn)
        g = df.groupby("strace_sig")
        ml = g.filter(lambda x: x["MalwareFamily"].nunique() > 1)
        big_sig = ml[ml["MalwareFamily"] == "DarkNexus"].groupby("strace_sig").size().idxmax()
        big_hash = set(df.loc[df["strace_sig"] == big_sig, "Hash"])
        out["big_group"] = {"n_hash": len(big_hash), "labels": df[df["strace_sig"] == big_sig]["MalwareFamily"].value_counts().to_dict()}

        # ---- P3
        Xm, ym, im = data.get_xy(df, "malfam", "all")
        trm, vam, tem = splits.masks(im["Hash"], split)
        keepF = ~info["Hash"].isin(big_hash).to_numpy()
        keepM = ~im["Hash"].isin(big_hash).to_numpy()
        cases = {"family": (X, y, tr, te, None), "family bỏ nhóm 71 Hash": (X, y, tr & keepF, te & keepF, None),
                 "malfam": (Xm, ym, trm, tem, None), "malfam bỏ nhóm 71 Hash": (Xm, ym, trm & keepM, tem & keepM, None)}
        tabs, rec_rows, pcs = {}, [], {}
        for nm, (XX, yy, a, b_, _) in cases.items():
            bal, pc, rec = _shap_table(XX, yy, a, b_, nm)
            tabs[nm], pcs[nm] = bal, pc
            rec_rows.append({"case": nm, "recall_DarkNexus": rec, "n_test": int(b_.sum()),
                             "mmap_max_shap_DarkNexus": float(pc.loc["strace_sem_mmap_max", "DarkNexus"]) if "DarkNexus" in pc.columns else None,
                             "mmap_max_shap_balanced": float(bal["strace_sem_mmap_max"]), "top10": "|".join(_top(bal, 10)),
                             "so_dac_trung_sar_pcap_trong_top20": int(sum(not c.startswith("strace_") for c in _top(bal, 20)))})
        res3 = pd.DataFrame(rec_rows)
        base = tabs["family"]
        res3["jaccard_top20_voi_family"] = [_jac(_top(tabs[c], 20), _top(base, 20)) for c in res3["case"]]
        report.save_csv(res3, EXP, "shap_malfam_nogroup")
        out["shap_cases"] = res3.drop(columns=["top10"]).round(4).to_dict("records")
        print(f"[validity3] P3 xong ({time.time() - t0:.0f}s)")

        # ---- chuẩn bị cho P4-P6
        keep = S._informative(X[tr])
        Xk = X[keep]
        labels = sorted(set(y))
        sel_json = json.load(open(os.path.join(cfg.OFFLINE_RESULTS_DIR, "select", "selected_features.json"), encoding="utf-8"))
        sel = [c for c in sel_json["selected_features"] if c in Xk.columns]
        kw = {k: int(v) for k, v in sel_json["compact_config"].items()}
        src = lambda cols: pd.Series([c.split("_")[0] for c in cols]).value_counts().to_dict()  # noqa: E731

        # ---- P4
        keepm = S._informative(Xm[trm])
        Xmk = Xm[keepm]
        r4, c4, o4 = SS._variant("malfam", Xmk, ym, Xmk[trm], ym[trm], Xmk[vam], ym[vam], sorted(set(ym)), splits.kfold(ym[trm]), sel)
        r4 = {**r4, "n_sar_pcap_strace_top100": src(o4[:100]),
              "n_sar_pcap_strace_Kstar": src(o4[:int(r4["K_star_tol0.01"])]),
              "family_Kstar_sar_pcap_strace": src(sel)}
        pd.DataFrame([r4]).to_csv(os.path.join(report.result_dir(EXP), "malfam_selection.csv"), index=False)
        report.save_csv(c4, EXP, "malfam_k_curve")
        out["malfam_selection"] = {k: (v if not isinstance(v, float) else round(v, 4)) for k, v in r4.items()}
        print(f"[validity3] P4 xong ({time.time() - t0:.0f}s)")

        # ---- P5: dung sai chuẩn hóa theo sai số bootstrap của từng thước đo (family)
        Xtr, ytr, Xva, yva = Xk[tr], y[tr], Xk[va], y[va]
        _, _, order = SS._variant("V0", Xk, y, Xtr, ytr, Xva, yva, labels, splits.kfold(ytr), [])
        code = {l: i for i, l in enumerate(labels)}
        yt = np.array([code[v] for v in yva])
        k = len(labels)
        Kgrid = S.K_GRID + [Xk.shape[1]]
        preds, lls = {}, {}
        for K in Kgrid:
            cols = order[:K] if K < Xk.shape[1] else list(Xk.columns)
            m = zoo.build("lgbm", **S.FAST).fit(Xtr[cols], ytr)
            pr = np.clip(m.predict_proba(Xva[cols]), 1e-15, 1)
            preds[K] = pr.argmax(1)
            lls[K] = -np.log(pr[np.arange(len(yt)), yt])
        rng = np.random.default_rng(cfg.OFFLINE_SEED)
        bi = rng.integers(0, len(yt), size=(N_CI, len(yt)))
        maj_idx = [code[c] for c in MAJOR3]
        M = {nm: {K: np.empty(N_CI) for K in Kgrid} for nm in ("macro_f1_5", "macro_f1_lop_lon", "mcc", "log_loss")}
        for K in Kgrid:
            for r_, ii in enumerate(bi):
                f1, mcc = _conf_metrics(yt[ii], preds[K][ii], k)
                M["macro_f1_5"][K][r_] = f1.mean(); M["macro_f1_lop_lon"][K][r_] = f1[maj_idx].mean()
                M["mcc"][K][r_] = mcc; M["log_loss"][K][r_] = -lls[K][ii].mean()   # dấu âm để "lớn hơn = tốt hơn"
        rows = []
        for nm, d_ in M.items():
            mean = {K: d_[K].mean() for K in Kgrid}
            best = max(Kgrid, key=lambda K: mean[K])
            se = d_[best].std(ddof=1)
            k_1se = next(K for K in Kgrid if mean[K] >= mean[best] - se)
            ind = [K for K in Kgrid if np.percentile(d_[K] - d_[best], 2.5) <= 0 <= np.percentile(d_[K] - d_[best], 97.5) or K == best]
            rows.append({"thuoc_do": nm, "K_best": best, "SE_bootstrap": float(se), "K_star_1se": k_1se,
                         "K_star_khong_phan_biet_duoc_voi_best": min(ind)})
        p5 = pd.DataFrame(rows)
        report.save_csv(p5, EXP, "k_standardized")
        out["k_standardized"] = p5.round(4).to_dict("records")
        print(f"[validity3] P5 xong ({time.time() - t0:.0f}s)")

        # ---- P6: thiết kế 2x2 trên test
        Xte, yte = Xk[te], y[te]
        rows = []
        ci_mir = labels.index("Mirai")
        for fn, cols in (("100 đặc trưng", sel), ("tất cả đặc trưng", list(Xk.columns))):
            for cn, mk in (("50 cây, sâu 4", kw), ("300 cây, sâu 8", {})):
                m = zoo.build("lgbm", **mk).fit(Xtr[cols], ytr)
                pr = np.clip(m.predict_proba(Xte[cols]), 1e-15, 1)
                p = np.array(m.classes_)[pr.argmax(1)]
                labs = sorted(set(yte) & set(ytr))
                r = metrics.evaluate(yte, p, labs)
                lo, hi = metrics.bootstrap_ci(yte, p, n=N_CI, labels=labs)
                tcode = np.array([list(m.classes_).index(v) for v in yte])
                onehot = np.eye(len(m.classes_))[tcode]
                brier = float(((pr - onehot) ** 2).sum(1).mean())
                ll = float(-np.log(pr[np.arange(len(tcode)), tcode]).mean())
                pm, ym1 = pr[:, list(m.classes_).index("Mirai")], (yte == "Mirai").astype(float)
                bins = np.minimum((pm * 10).astype(int), 9)
                ece = float(sum(abs(pm[bins == b].mean() - ym1[bins == b].mean()) * (bins == b).mean() for b in range(10) if (bins == b).any()))
                lat = []
                for q in range(150):
                    t1 = time.perf_counter(); m.predict(Xte[cols].iloc[[q]]); lat.append((time.perf_counter() - t1) * 1e3)
                rows.append({"dac_trung": fn, "cau_hinh": cn, "n_features": len(cols), "size_kb": m.size_bytes() / 1024,
                             "macro_f1": r["macro_f1"], "ci_lo": lo, "ci_hi": hi, "macro_f1_lop_lon": metrics.major_f1(yte, p, labs),
                             "mcc": r["mcc"], "log_loss": ll, "brier": brier, "ece_mirai": ece,
                             "lat_p50_ms": float(np.percentile(lat, 50)), "lat_p99_ms": float(np.percentile(lat, 99))})
                print(f"[validity3] 2x2 {fn} | {cn}: macro-F1 {r['macro_f1']:.3f} log-loss {ll:.4f}")
        d2 = pd.DataFrame(rows)
        report.save_csv(d2, EXP, "design_2x2")
        out["design_2x2"] = d2.round(4).to_dict("records")

        # ---- P7: độ biến thiên bootstrap của gain, SHAP; SHAP~gain trong cùng bản sao
        Xtr_f, ytr_f = X[tr].reset_index(drop=True), y[tr]
        idx = EX._sample(X[te].reset_index(drop=True), y[te], EX.SHAP_ROWS)
        Xs, ys = X[te].reset_index(drop=True).iloc[idx], y[te][idx]
        rng = np.random.default_rng(cfg.OFFLINE_SEED)
        sh_s, ga_s = [], []
        for b in range(SH.B):
            bi_ = SH._boot_idx(ytr_f, rng)
            mb = zoo.build("lgbm").fit(Xtr_f.iloc[bi_], ytr_f[bi_])
            sh_s.append(EX._per_class(EX._shap_values(mb, Xs), ys, mb.classes_, X.columns)["balanced"])
            ga_s.append(pd.Series(mb.booster.booster_.feature_importance(importance_type="gain"), index=X.columns))
            print(f"[validity3] P7 bản sao {b + 1}/{SH.B}")
        pr_ = [(i_, j_) for i_ in range(SH.B) for j_ in range(i_ + 1, SH.B)]
        res7 = {"shap~shap (các bản sao)": np.mean([_jac(_top(sh_s[i_], 20), _top(sh_s[j_], 20)) for i_, j_ in pr_]),
                "gain~gain (các bản sao)": np.mean([_jac(_top(ga_s[i_], 20), _top(ga_s[j_], 20)) for i_, j_ in pr_]),
                "shap~gain (cùng bản sao)": np.mean([_jac(_top(sh_s[i_], 20), _top(ga_s[i_], 20)) for i_ in range(SH.B)]),
                "shap~gain (khác bản sao)": np.mean([_jac(_top(sh_s[i_], 20), _top(ga_s[j_], 20)) for i_, j_ in pr_])}
        p7 = pd.DataFrame([{"so_sanh": k_, "jaccard_top20_tb": v} for k_, v in res7.items()])
        report.save_csv(p7, EXP, "shapstab_methods")
        out["shapstab_methods"] = {k_: round(float(v), 3) for k_, v in res7.items()}

        # ---- P8
        na_cols = [c for c in X.columns if X[c].isna().any()]
        c_common = data.feature_columns(sub.columns, "all:common")
        notc = [c for c in X.columns if c not in set(c_common)]
        out["meta"] = {"n_cols": X.shape[1], "n_cols_co_NaN": len(na_cols), "n_cot_chung_4_kien_truc": len(c_common),
                       "n_cot_khong_chung": len(notc), "n_cot_khong_chung_khong_NaN": len([c for c in notc if c not in set(na_cols)]),
                       "nguon_cot_khong_chung_khong_NaN": src([c for c in notc if c not in set(na_cols)])}
    out["runtime_s"] = round(time.time() - t0, 1)
    report.save_json(out, EXP, "summary")
    return out
