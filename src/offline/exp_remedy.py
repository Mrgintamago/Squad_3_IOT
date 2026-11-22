"""
Thử các cách khắc phục sự sụp đổ khi giữ lại một kiến trúc (LOAO), mỗi cách có thể áp dụng khi triển khai, không dùng nhãn của kiến trúc đích:

  A. Bộ lọc lệch miền KHÔNG DÙNG NHÃN: với kiến trúc đích chỉ có dữ liệu không nhãn, tính KS từng cột giữa train (ba kiến trúc còn lại)
     và đích; bỏ cột có KS >= tau hoặc lệch tỉ lệ thiếu > 0,5, rồi huấn luyện lại (tau cố định trước: 0,95; 0,8; 0,6).
  B. Tách vai trò PCAP: trên bộ K* = 100 bỏ SAR (giống bundle không SAR), so strace + pcap, chỉ strace, chỉ pcap.
  C. Học thêm ít mẫu có nhãn của kiến trúc đích (0,5%, 1%, 2%; 3 lần lấy mẫu): strace tiền tố 100 (nhân quả) và strace dùng chung toàn bản ghi.

LightGBM mặc định. Kết quả: outputs/results/offline/remedy/{ks_filter,pcap_role,fewshot}.csv, summary.json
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

EXP = "remedy"
N_CI = 500
TAUS = (0.95, 0.8, 0.6)
FRACS = (0.005, 0.01, 0.02)
SEEDS = (1, 2, 3)
ARCHS = ("ARM", "MIPS", "MIPSEL", "x86")


def _eval(X, y, trm, tem, cols, ci=True):
    mdl = zoo.build("lgbm").fit(X[cols][trm], y[trm])
    p = mdl.predict(X[cols][tem])
    labels = sorted(set(y[tem]) & set(y[trm]))
    r = metrics.evaluate(y[tem], p, labels)
    lo, hi = metrics.bootstrap_ci(y[tem], p, n=N_CI, labels=labels) if ci else (np.nan, np.nan)
    bn = y[tem] == "Benign"
    return {"n_features": len(cols), "macro_f1": r["macro_f1"], "ci_lo": lo, "ci_hi": hi,
            "benign_bao_nham": float((p[bn] != "Benign").mean()) if bn.any() else float("nan")}


def _shift(X, trm, tem, cols):
    ks = {}
    for c in cols:
        a, b = X.loc[trm, c], X.loc[tem, c]
        ma, mb = a.isna().mean(), b.isna().mean()
        a, b = a.dropna().to_numpy(), b.dropna().to_numpy()
        if abs(ma - mb) > 0.5:
            ks[c] = 1.0
        elif len(a) < 30 or len(b) < 30:
            ks[c] = 0.0
        else:
            ks[c] = float(ks_2samp(a, b).statistic)
    return pd.Series(ks)


def run() -> dict:
    t0 = time.time()
    out = {}
    with threadpool_limits(limits=cfg.N_JOBS):
        df = data.aligned()
        X, y, info = data.get_xy(df, "family", "all")
        allc = list(X.columns)
        folds = {a: (lambda m: (m[0], m[2]))(splits.masks(info["Hash"], splits.loao(df, a))) for a in ARCHS}

        # ---- A. bộ lọc lệch miền không nhãn
        rows = []
        for a, (tr, te) in folds.items():
            ks = _shift(X, tr, te, allc)
            base = {"giu_lai": a, "bien_the": "không lọc", "tau": np.nan, "n_cot_bo": 0, "co_bo_avgqu": False, **_eval(X, y, tr, te, allc)}
            rows.append(base)
            for tau in TAUS:
                drop = set(ks.index[ks >= tau])
                cols = [c for c in allc if c not in drop]
                r = {"giu_lai": a, "bien_the": f"bỏ cột KS >= {tau}", "tau": tau, "n_cot_bo": len(drop),
                     "co_bo_avgqu": "sar_disk_0_avgqu_sz_mean" in drop, "n_sar_bo": sum(c.startswith("sar_") for c in drop),
                     "n_strace_bo": sum(c.startswith("strace_") for c in drop), "n_pcap_bo": sum(c.startswith("pcap_") for c in drop), **_eval(X, y, tr, te, cols)}
                rows.append(r)
                print(f"[remedy] {a} | KS>={tau}: bỏ {len(drop)} cột -> {r['macro_f1']:.3f} benign báo nhầm {r['benign_bao_nham']:.3f} (avgqu bị bỏ: {r['co_bo_avgqu']})")
        ka = pd.DataFrame(rows)
        report.save_csv(ka, EXP, "ks_filter")
        out["ks_filter"] = ka.round(4).to_dict("records")

        # ---- B. vai trò PCAP trên bộ K* = 100 không SAR
        k100 = json.load(open(os.path.join(os.path.dirname(cfg.OFFLINE_RESULTS_DIR), "offline", "select", "selected_features.json"), encoding="utf-8"))["selected_features"]
        k100 = [c for c in k100 if c in X.columns]
        sets = {"K* trừ SAR (strace + pcap)": [c for c in k100 if not c.startswith("sar_")],
                "chỉ strace (K*)": [c for c in k100 if c.startswith("strace_")],
                "chỉ pcap (K*)": [c for c in k100 if c.startswith("pcap_")],
                "K* đủ ba nguồn": k100}
        rows = []
        for a in ("ARM", "x86"):
            tr, te = folds[a]
            for nm, cols in sets.items():
                r = {"giu_lai": a, "bo_cot": nm, **_eval(X, y, tr, te, cols)}
                rows.append(r)
                print(f"[remedy] {a} | {nm} ({len(cols)}): {r['macro_f1']:.3f} benign báo nhầm {r['benign_bao_nham']:.3f}")
        pr = pd.DataFrame(rows)
        report.save_csv(pr, EXP, "pcap_role")
        out["pcap_role"] = pr.round(4).to_dict("records")

        # ---- C. học thêm ít mẫu có nhãn của ARM
        hs = pd.DataFrame({"Hash": info["Hash"]})
        pre = pd.read_parquet(os.path.join(cfg.CACHE_DIR, "prefix", "strace_100.parquet"))
        pc = [c for c in pre.columns if c.startswith("strace_sem_")]
        Xp = hs.merge(pre[["Hash"] + pc], on="Hash", how="left")[pc]
        Xp.index = X.index
        sc = [c for c in allc if c.startswith("strace_sem_")]
        tr, te = folds["ARM"]
        idx_te = np.flatnonzero(np.asarray(te))
        rows = []
        for nm, Xs in (("strace tiền tố 100 (nhân quả)", Xp), ("strace toàn bản ghi", X[sc])):
            cols = list(Xs.columns)
            for f in (0.0,) + FRACS:
                vals = []
                for sd in (SEEDS if f > 0 else (0,)):
                    rng = np.random.default_rng(sd)
                    add = np.zeros(len(y), dtype=bool)
                    if f > 0:
                        # lấy mẫu phân tầng theo nhãn trong ARM; mỗi lớp ít nhất 1 mẫu
                        for lab in sorted(set(y[idx_te])):
                            ids = idx_te[y[idx_te] == lab]
                            k = max(1, int(round(f * len(ids))))
                            add[rng.choice(ids, size=min(k, len(ids)), replace=False)] = True
                    trm = np.asarray(tr) | add
                    tem = np.asarray(te) & ~add
                    r = _eval(Xs, y, trm, tem, cols, ci=False)
                    vals.append(r)
                rows.append({"bo_dac_trung": nm, "ty_le_arm_them": f,
                             "macro_f1_tb": float(np.mean([v["macro_f1"] for v in vals])), "macro_f1_min": float(np.min([v["macro_f1"] for v in vals])),
                             "macro_f1_max": float(np.max([v["macro_f1"] for v in vals])),
                             "benign_bao_nham_tb": float(np.mean([v["benign_bao_nham"] for v in vals]))})
                print(f"[remedy] ARM học thêm {f:.3f} | {nm}: {rows[-1]['macro_f1_tb']:.3f} benign báo nhầm {rows[-1]['benign_bao_nham_tb']:.3f}")
        fs = pd.DataFrame(rows)
        report.save_csv(fs, EXP, "fewshot")
        out["fewshot"] = fs.round(4).to_dict("records")
    out["runtime_s"] = round(time.time() - t0, 1)
    report.save_json(out, EXP, "summary")
    return out
