"""
Bộ lọc cột bất biến theo kiến trúc, KHÔNG dùng nhãn (khắc phục sự sụp đổ khi giữ lại kiến trúc).

Với mỗi cột, KS của từng kiến trúc so với phần còn lại (một-so-với-còn-lại), lấy giá trị lớn nhất; nếu một phía thiếu giá trị
hơn phía kia trên 50% thì coi là lệch hoàn toàn. Bỏ cột có KS lớn nhất >= cfg.ARCHINV_TAU (0,8). Chỉ dùng phân phối đặc trưng
của dữ liệu không nhãn (kể cả kiến trúc đích khi triển khai), không dùng nhãn nào.
Ghi danh sách cột bỏ vào outputs/cache/archinv_drop.json (để IOT_OFFLINE_FEATURES=archinv dùng) và bản sao vào kết quả.
Đánh giá LightGBM mặc định: split chính và LOAO bốn kiến trúc, bộ đầy đủ so với bộ đã lọc.

Ngưỡng 0,8 chọn trong {0,95; 0,8; 0,6} sau khi thấy ở exp_remedy rằng 0,8 và 0,6 hiệu quả còn 0,95 thì không; chưa tinh chỉnh thêm.
Kết quả: outputs/results/offline/archinv/{ks_by_column,drop_summary,eval}.csv, summary.json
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

EXP = "archinv"
N_CI = 500
ARCHS = ("ARM", "MIPS", "MIPSEL", "x86")


def _ks_col(v: pd.Series, mask: np.ndarray) -> float:
    a, b = v[mask], v[~mask]
    if abs(a.isna().mean() - b.isna().mean()) > 0.5:
        return 1.0
    a, b = a.dropna().to_numpy(), b.dropna().to_numpy()
    if len(a) < 30 or len(b) < 30:
        return 0.0
    return float(ks_2samp(a, b).statistic)


def _eval(X, y, trm, tem, cols):
    mdl = zoo.build("lgbm").fit(X[cols][trm], y[trm])
    p = mdl.predict(X[cols][tem])
    labels = sorted(set(y[tem]) & set(y[trm]))
    r = metrics.evaluate(y[tem], p, labels)
    lo, hi = metrics.bootstrap_ci(y[tem], p, n=N_CI, labels=labels)
    bn = y[tem] == "Benign"
    return {"n_features": len(cols), "macro_f1": r["macro_f1"], "ci_lo": lo, "ci_hi": hi, "mcc": r["mcc"],
            "macro_f1_lop_lon": metrics.major_f1(y[tem], p, labels),
            "benign_bao_nham": float((p[bn] != "Benign").mean()) if bn.any() else float("nan")}


def run() -> dict:
    t0 = time.time()
    tau = cfg.ARCHINV_TAU
    with threadpool_limits(limits=cfg.N_JOBS):
        df = data.aligned()
        sub, _ = data.task_frame(df, "family")
        X, y, info = data.get_xy(df, "family", "all")
        arch = sub["Arch"].to_numpy()
        allc = list(X.columns)
        rows = []
        for c in allc:
            ks = {a: _ks_col(X[c], arch == a) for a in ARCHS}
            worst = max(ks, key=ks.get)
            rows.append({"cot": c, "ks_max": ks[worst], "kien_truc_lech_nhat": worst, **{f"ks_{a}": v for a, v in ks.items()}})
        kc = pd.DataFrame(rows)
        report.save_csv(kc, EXP, "ks_by_column")
        drop = kc.loc[kc["ks_max"] >= tau, "cot"].tolist()
        os.makedirs(os.path.dirname(cfg.ARCHINV_DROP_PATH), exist_ok=True)
        with open(cfg.ARCHINV_DROP_PATH, "w", encoding="utf-8") as f:
            json.dump({"tau": tau, "n_total": len(allc), "drop": drop}, f, ensure_ascii=False)
        src = lambda c: c.split("_")[0]  # noqa: E731
        ds = pd.DataFrame({"nguon": [src(c) for c in allc], "bo": [c in set(drop) for c in allc], "moi_truong": [bool(ENV_RE.match(c)) for c in allc]})
        summ = ds.groupby("nguon").agg(n_cot=("bo", "size"), n_bo=("bo", "sum")).reset_index()
        summ["ty_le_bo"] = summ["n_bo"] / summ["n_cot"]
        e = ds[ds["moi_truong"]]
        env_row = pd.DataFrame([{"nguon": "sar (cột môi trường)", "n_cot": len(e), "n_bo": int(e["bo"].sum()), "ty_le_bo": float(e["bo"].mean())}])
        summ = pd.concat([summ, env_row], ignore_index=True)
        report.save_csv(summ, EXP, "drop_summary")
        print(f"[archinv] tau={tau}: bỏ {len(drop)}/{len(allc)} cột; avgqu bị bỏ: {'sar_disk_0_avgqu_sz_mean' in drop} ({time.time() - t0:.0f}s)")

        keep = [c for c in allc if c not in set(drop)]
        tr, va, te = splits.masks(info["Hash"], splits.get_split(df))
        evals = [("split chính", tr, te)] + [(f"LOAO giữ lại {a}", *(lambda m: (m[0], m[2]))(splits.masks(info["Hash"], splits.loao(df, a)))) for a in ARCHS]
        rows = []
        for ev, trm, tem in evals:
            for nm, cols in (("đầy đủ", allc), (f"bỏ cột KS >= {tau}", keep)):
                r = {"eval": ev, "bo_cot": nm, **_eval(X, y, trm, tem, cols)}
                rows.append(r)
                print(f"[archinv] {ev} | {nm} ({len(cols)}): {r['macro_f1']:.3f} [{r['ci_lo']:.3f}, {r['ci_hi']:.3f}] benign báo nhầm {r['benign_bao_nham']:.3f}")
        ev_df = pd.DataFrame(rows)
        report.save_csv(ev_df, EXP, "eval")
        out = {"tau": tau, "n_drop": len(drop), "n_total": len(allc), "avgqu_bi_bo": "sar_disk_0_avgqu_sz_mean" in drop,
               "drop_summary": summ.round(4).to_dict("records"), "eval": ev_df.round(4).to_dict("records")}
    out["runtime_s"] = round(time.time() - t0, 1)
    report.save_json(out, EXP, "summary")
    return out
