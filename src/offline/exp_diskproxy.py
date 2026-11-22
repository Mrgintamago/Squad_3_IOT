"""
Cột sar_disk_0_avgqu_sz_mean có phải đại diện cho độ dài/vòng đời chương trình không, và 5 lời gọi đầu của ARM khác gì.

  1. Spearman với n_strace và AUC (lành tính so với Mirai) theo kiến trúc; AUC trong từng khoảng n_strace (ba kiến trúc không phải ARM).
  2. 5 lời gọi đầu (bảng tiền tố strace_5): các cột strace_sem_*_mean lớn nhất theo kiến trúc x nhãn.
Kết quả: outputs/results/offline/diskproxy/{auc_by_arch,auc_by_length,first5_by_arch_label}.csv, summary.json
"""

import os

import pandas as pd
from scipy.stats import spearmanr
from sklearn.metrics import roc_auc_score

import config as cfg
from offline import data, report

EXP = "diskproxy"
COL = "sar_disk_0_avgqu_sz_mean"


def run() -> dict:
    df = data.aligned()
    sub, _ = data.task_frame(df, "family")
    sub = sub[sub.MalwareFamily.isin(["Benign", "Mirai"])].copy()
    rows = []
    for ar in ("ARM", "MIPS", "MIPSEL", "x86"):
        g = sub[sub.Arch == ar]
        y = (g.MalwareFamily == "Benign").astype(int)
        v = g[COL].fillna(0)
        const = v.nunique() <= 1
        rows.append({"kien_truc": ar, "hang_so": const, "rho_n_strace": float("nan") if const else spearmanr(v, g["n_strace"])[0],
                     "auc_avgqu": float("nan") if const else roc_auc_score(y, v), "auc_n_strace": roc_auc_score(y, g["n_strace"])})
    a = pd.DataFrame(rows)
    report.save_csv(a, EXP, "auc_by_arch")
    g = sub[sub.Arch != "ARM"]
    rows = []
    for lo, hi in [(1, 34), (35, 1000), (1001, 10 ** 9)]:
        k = g[(g.n_strace >= lo) & (g.n_strace <= hi)]
        y = (k.MalwareFamily == "Benign").astype(int)
        ok = y.nunique() > 1 and len(k) > 50
        rows.append({"n_strace_tu": lo, "n_strace_den": hi, "n_hash": len(k), "n_benign": int(y.sum()), "auc_avgqu": roc_auc_score(y, k[COL].fillna(0)) if ok else float("nan")})
    b = pd.DataFrame(rows)
    report.save_csv(b, EXP, "auc_by_length")
    pre = pd.read_parquet(os.path.join(cfg.CACHE_DIR, "prefix", "strace_5.parquet"))
    cols = [x for x in pre.columns if x.startswith("strace_sem_") and x.endswith("_mean")]
    m = sub[["Hash", "Arch", "MalwareFamily"]].merge(pre[["Hash"] + cols], on="Hash", how="left")
    rows = []
    for ar in ("ARM", "MIPS", "MIPSEL", "x86"):
        for lab in ("Benign", "Mirai"):
            k = m[(m.Arch == ar) & (m.MalwareFamily == lab)]
            for rank, (name, val) in enumerate(k[cols].mean().sort_values(ascending=False).head(7).items(), 1):
                rows.append({"kien_truc": ar, "nhan": lab, "n_hash": len(k), "hang": rank, "loi_goi": name[len("strace_sem_"):-len("_mean")], "mean_5_cua_so_dau": float(val)})
    c = pd.DataFrame(rows)
    report.save_csv(c, EXP, "first5_by_arch_label")
    out = {"auc_by_arch": a.round(4).to_dict("records"), "auc_by_length": b.round(4).to_dict("records")}
    report.save_json(out, EXP, "summary")
    return out
