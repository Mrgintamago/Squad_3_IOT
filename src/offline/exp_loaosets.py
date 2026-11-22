"""
LOAO cho các bộ cột đã chọn, cơ chế của nhóm cột SAR môi trường, và loại từng nhóm môi trường.

  1. LOAO (cả 4 kiến trúc, LightGBM mặc định) cho: tất cả cột; K* = 100 (bản chính); K* = 200 (offline_noenv).
     LƯU Ý: hai bộ K* được chọn trên train/val của split chính, trong đó đã có dữ liệu của kiến trúc bị giữ lại, nên LOAO
     dùng cột cố định như vậy là LẠC QUAN; phép thử đúng cần chọn lại K* trong từng lần giữ lại (chưa làm).
  2. Kiểm định KS (ARM so với ba kiến trúc còn lại, không dùng nhãn) cho từng cột SAR: nhóm môi trường so với nhóm còn lại.
  3. LOAO giữ lại ARM khi bỏ riêng từng nhóm môi trường (để tìm nhóm gây sụp đổ).

Kết quả: outputs/results/offline/loaosets/{loao_sets,ks_by_group,ks_columns,drop_group_arm}.csv, summary.json
"""

import json
import os
import time

import numpy as np
import pandas as pd
from scipy.stats import ks_2samp
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, metrics, report, splits, zoo
from offline.exp_validity4 import ENV_RE

EXP = "loaosets"
N_CI = 500


def _fit_eval(X, y, trm, tem, cols):
    mdl = zoo.build("lgbm").fit(X[cols][trm], y[trm])
    p = mdl.predict(X[cols][tem])
    labels = sorted(set(y[tem]) & set(y[trm]))
    r = metrics.evaluate(y[tem], p, labels)
    lo, hi = metrics.bootstrap_ci(y[tem], p, n=N_CI, labels=labels)
    bn = y[tem] == "Benign"
    return {"n_features": len(cols), "macro_f1": r["macro_f1"], "ci_lo": lo, "ci_hi": hi, "mcc": r["mcc"],
            "benign_bao_nham": float((p[bn] != "Benign").mean()) if bn.any() else float("nan")}


def run() -> dict:
    t0 = time.time()
    out = {}
    with threadpool_limits(limits=cfg.N_JOBS):
        df = data.aligned()
        sub, _ = data.task_frame(df, "family")
        X, y, info = data.get_xy(df, "family", "all")
        base = os.path.dirname(cfg.OFFLINE_RESULTS_DIR)
        k100 = json.load(open(os.path.join(base, "offline", "select", "selected_features.json"), encoding="utf-8"))["selected_features"]
        k200 = json.load(open(os.path.join(base, "offline_noenv", "select", "selected_features.json"), encoding="utf-8"))["selected_features"]
        sets = {"tất cả cột": list(X.columns), "K* = 100 (bản chính)": [c for c in k100 if c in X.columns],
                "K* = 200 (bỏ cột SAR môi trường)": [c for c in k200 if c in X.columns]}
        rows = []
        for ar in ("ARM", "MIPS", "MIPSEL", "x86"):
            tr, _, te = splits.masks(info["Hash"], splits.loao(df, ar))
            for nm, cols in sets.items():
                r = {"giu_lai": ar, "bo_cot": nm, **_fit_eval(X, y, tr, te, cols)}
                rows.append(r)
                print(f"[loaosets] {ar} | {nm}: {r['macro_f1']:.3f} [{r['ci_lo']:.3f}, {r['ci_hi']:.3f}] benign báo nhầm {r['benign_bao_nham']:.3f}")
        report.save_csv(pd.DataFrame(rows), EXP, "loao_sets")
        out["loao_sets"] = pd.DataFrame(rows).round(4).to_dict("records")

        # ---- KS: ARM so với phần còn lại
        arch = sub["Arch"].to_numpy()
        sar = [c for c in X.columns if c.startswith("sar_")]
        rows = []
        for c in sar:
            a = X.loc[arch == "ARM", c].dropna().to_numpy()
            b = X.loc[arch != "ARM", c].dropna().to_numpy()
            if len(a) < 30 or len(b) < 30:
                rows.append({"cot": c, "ks": np.nan, "arm_ngoai_p5_p95": np.nan, "thieu_o_arm": float(X.loc[arch == "ARM", c].isna().mean())})
                continue
            p5, p95 = np.percentile(b, [5, 95])
            rows.append({"cot": c, "ks": float(ks_2samp(a, b).statistic), "arm_ngoai_p5_p95": float(np.mean((a < p5) | (a > p95))),
                         "thieu_o_arm": float(X.loc[arch == "ARM", c].isna().mean())})
        kc = pd.DataFrame(rows)
        kc["nhom"] = kc["cot"].map(lambda c: "_".join(c.split("_")[:2]))
        kc["moi_truong"] = kc["cot"].map(lambda c: bool(ENV_RE.match(c)))
        report.save_csv(kc, EXP, "ks_columns")
        g = kc.groupby(["moi_truong", "nhom"]).agg(n_cot=("cot", "size"), ks_trung_vi=("ks", "median"), ks_ge_0_5=("ks", lambda s: float((s >= 0.5).mean())),
                                                  arm_ngoai_p5_p95_trung_vi=("arm_ngoai_p5_p95", "median")).reset_index()
        report.save_csv(g, EXP, "ks_by_group")
        out["ks_by_group"] = g.round(3).to_dict("records")
        e, ne = kc[kc["moi_truong"]], kc[~kc["moi_truong"]]
        out["ks_summary"] = {"env_median_ks": float(e["ks"].median()), "nonenv_median_ks": float(ne["ks"].median()),
                             "env_frac_ks_ge_0.5": float((e["ks"] >= 0.5).mean()), "nonenv_frac_ks_ge_0.5": float((ne["ks"] >= 0.5).mean())}

        # ---- loại từng nhóm môi trường, LOAO ARM
        tr, _, te = splits.masks(info["Hash"], splits.loao(df, "ARM"))
        env_groups = sorted({"_".join(c.split("_")[:2]) for c in sar if ENV_RE.match(c)})
        rows = []
        for gname in env_groups:
            drop = {c for c in sar if "_".join(c.split("_")[:2]) == gname}
            cols = [c for c in X.columns if c not in drop]
            r = {"nhom_bi_bo": gname, "n_cot_bo": len(drop), **_fit_eval(X, y, tr, te, cols)}
            rows.append(r)
            print(f"[loaosets] ARM bỏ {gname} ({len(drop)} cột): {r['macro_f1']:.3f} benign báo nhầm {r['benign_bao_nham']:.3f}")
        report.save_csv(pd.DataFrame(rows), EXP, "drop_group_arm")
        out["drop_group_arm"] = pd.DataFrame(rows).round(4).to_dict("records")
    out["runtime_s"] = round(time.time() - t0, 1)
    report.save_json(out, EXP, "summary")
    return out
