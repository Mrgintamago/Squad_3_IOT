"""Lành tính cùng hash ở 3 điều kiện (cô lập 24–26/10, INetSim 24–26/10, Phần I 29/10) so với lớp Benign của dataset
(chỉ hash train + val, D16): KS-D trung bình từng bảng + các đặc trưng lệch nhất, cùng 10 hash / chip.
python -I -X utf8 benign_compare.py <thư mục features Phần I (_model-claude-haiku-5-5+silent…)> > benign_compare.md
"""
import glob
import json
import sys

import pandas as pd
from scipy.stats import ks_2samp

sys.stdout.reconfigure(newline="\n")
ROOT = "../../../.."
OLD = f"{ROOT}/outputs/results/sandbox/20261027/benign/model-claude-haiku-5-5"
new_dir = sys.argv[1]
split = json.load(open(f"{ROOT}/outputs/results/offline/split_offline.json", encoding="utf-8"))
seen = set(split["train"]) | set(split["val"])
mine = {l.split()[1]: l.split()[0] for l in open("benign40.txt", encoding="utf8") if l.strip() and not l.startswith("#")}
META = {"Hash", "MalwareFamily", "Arch"}

print("# Lành tính cùng hash: cô lập / INetSim (24–26/10) / Phần I (29/10) so với Benign dataset (train + val)\n")
print("KS-D trung bình trên mọi cột số chung (cửa sổ gộp của 10 hash / chip); số trong ngoặc = số cửa sổ.\n")
for chip in ["arm", "mips", "mipsel", "x86"]:
    hs = {h for h, c in mine.items() if c == chip}
    print(f"## {chip}\n\n| Bảng | dataset Benign | cô lập | INetSim | Phần I | 5 cột lệch nhất ở Phần I (KS-D, cô lập → Phần I) |\n|---|---|---|---|---|---|")
    for t in ["strace", "sar", "pcap"]:
        ds = pd.read_parquet(f"{ROOT}/dataset/{chip}/{t}.parquet")
        ds = ds[(ds.MalwareFamily == "Benign") & ds.Hash.isin(seen)]
        cols = [c for c in ds.columns if c not in META and pd.api.types.is_numeric_dtype(ds[c])]
        conds = {"iso": f"{OLD}/{chip}/{t}.parquet", "inet": f"{OLD}+inetsim/{chip}/{t}.parquet",
                 # x86 có 2 tập Phần I: ưu tiên tập không hàng xóm (1 máy, cấu hình chốt D17)
                 "p1": sorted(glob.glob(f"{new_dir}/*/{chip}/{t}.parquet"), key=lambda p: "+nb-" in p)}
        res, ks = {}, {}
        for k, p in conds.items():
            p = p[0] if isinstance(p, list) and p else p
            try:
                d = pd.read_parquet(p)
            except Exception:
                res[k] = "—"
                continue
            d = d[d.Hash.isin(hs)]
            if d.empty:
                res[k] = "—"
                continue
            ks[k] = {c: ks_2samp(d[c].dropna(), ds[c].dropna()).statistic for c in cols
                     if c in d and d[c].notna().any() and ds[c].notna().any()}
            res[k] = f"{sum(ks[k].values()) / len(ks[k]):.3f} ({len(d)}, {d.Hash.nunique()} hash)"
        top = sorted(ks.get("p1", {}).items(), key=lambda x: -x[1])[:5]
        worst = ", ".join(f"{c} {ks.get('iso', {}).get(c, float('nan')):.2f}→{v:.2f}" for c, v in top)
        print(f"| {t} | {len(ds)} cửa sổ | {res['iso']} | {res['inet']} | {res['p1']} | {worst} |")
    print()
