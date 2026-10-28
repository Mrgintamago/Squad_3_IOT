"""sar: trung bình mỗi cột (theo giây) của các lần chạy cùng cấu hình vs dataset cùng hash, kèm % lệch và KS-D.
python -I -X utf8 sar_numbers.py <thư mục kéo về như dist.py> <dataset> <chip> <HH:MM-HH:MM> [HH:MM-HH:MM …] > sar_so_<chip>.md
Mỗi khung giờ = 1 lần chạy (hash chạy nhiều lần trong khung lấy lượt mới nhất); các lần gộp lại so với dataset.
"""
import json
import os
import sys

import numpy as np
import pandas as pd
import pyarrow.parquet as pq
from scipy.stats import ks_2samp

sys.stdout.reconfigure(newline="\n")   # Windows: print ra file mặc định CRLF → luôn LF (gửi sang Ubuntu / git)

SRC, DS, CHIP = sys.argv[1:4]
WIN = [w.split("-") for w in sys.argv[4:]]
SAR = [("cpu-load[0].usr", "CPU user %"), ("cpu-load[0].sys", "CPU system %"), ("cpu-load[0].idle", "CPU rảnh %"),
       ("queue.ldavg-1", "tải TB 1 phút"), ("queue.runq-sz", "hàng đợi chạy"),
       ("process-and-context-switch.proc", "tiến trình mới / s"), ("process-and-context-switch.cswch", "đổi ngữ cảnh / s"),
       ("memory.memused-percent", "RAM dùng %"), ("paging.fault", "lỗi trang / s"),
       ("network.net-dev[0].rxpck", "card 0 nhận gói/s"), ("network.net-dev[0].txpck", "card 0 gửi gói/s"),
       ("network.net-dev[1].rxpck", "card 1 nhận gói/s"), ("network.net-dev[1].txpck", "card 1 gửi gói/s")]
idx = [json.loads(l) for l in open(os.path.join(SRC, "index.jsonl"), encoding="utf8")]
parts, hs = [], set()
for a, b in WIN:
    sel = {}
    for r in sorted(idx, key=lambda r: r["started"]):
        if r["chip"] == CHIP and r.get("has_features") and a <= r["started"][11:16] < b:
            sel[r["sha"]] = r
    for h, r in sel.items():
        p = os.path.join(SRC, "runs", CHIP, r["run"], "features", "sar.parquet")
        if os.path.isfile(p):
            parts.append(pd.read_parquet(p))
            hs.add(h)
sb = pd.concat(parts, ignore_index=True)
cols = [c for c, _ in SAR if c in sb]
ds = pq.read_table(os.path.join(DS, CHIP, "sar.parquet"), columns=["Hash"] + cols,
                   filters=[("Hash", "in", sorted(hs))]).to_pandas()
iface = {}
for i in (0, 1):
    n = f"network.net-dev[{i}].iface"
    if n in pq.read_schema(os.path.join(DS, CHIP, "sar.parquet")).names:
        iface[i] = pq.read_table(os.path.join(DS, CHIP, "sar.parquet"), columns=[n], filters=[("Hash", "in", sorted(hs))]
                                 ).to_pandas()[n].dropna().astype(str).mode().iloc[0]
print(f"# sar {CHIP}: {len(WIN)} lần chạy, {len(hs)} hash, {len(sb)} giây sandbox vs {len(ds)} giây dataset\n")
print("Card: " + ", ".join(f"card {i} = `{v}`" for i, v in iface.items()) + "\n")
print("| Cột sar | sandbox TB | dataset TB | lệch | KS-D |\n|---|---|---|---|---|")
for c, name in SAR:
    if c not in sb or c not in ds:
        continue
    a = pd.to_numeric(sb[c], errors="coerce").dropna()
    b = pd.to_numeric(ds[c], errors="coerce").dropna()
    d = (a.mean() - b.mean()) / b.mean() * 100 if b.mean() else np.nan
    print(f"| {name} (`{c}`) | {a.mean():.2f} | {b.mean():.2f} | {d:+.0f} % | {ks_2samp(a, b).statistic:.3f} |")
