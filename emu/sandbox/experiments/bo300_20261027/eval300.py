"""Bộ 300 có đại diện cho dataset không? So 75 hash / chip với MỌI hash mã độc của dataset cùng chip, theo số đo từng
hash trong dataset (số cửa sổ strace / pcap / sar, tổng sendto), bằng KS-D; đặt cạnh KS-D của REPS bộ 75 bốc ngẫu nhiên
cùng tỉ lệ họ với bộ 300 (seed cố định, duyệt theo thứ tự sắp xếp → lặp lại được). Kèm: hash "chết" (gần như không làm gì
trong dataset), trùng với hashes10.
python -I -X utf8 eval300.py <dataset> hashes300.txt ../net_silent_20261026/hashes10.txt > eval300.md
"""
import collections
import random
import sys

import numpy as np
import pandas as pd
import pyarrow.parquet as pq
from scipy.stats import ks_2samp

sys.stdout.reconfigure(newline="\n")   # Windows: print ra file mặc định CRLF → luôn LF (gửi sang Ubuntu / git)

DS, SET, H10 = sys.argv[1:4]
REPS = 200
pick = collections.defaultdict(list)
for line in open(SET, encoding="utf8"):
    if line.strip() and not line.startswith("#"):
        c, h = line.split()[:2]
        pick[c].append(h)
h10 = {l.split()[1] for l in open(H10, encoding="utf8") if l.strip() and not l.startswith("#")}


def per_hash(chip):
    st = pq.read_table(f"{DS}/{chip}/strace.parquet", columns=["Hash", "MalwareFamily", "Call_sendto"]).to_pandas()
    st = st[st.MalwareFamily.astype(str) != "Benign"]
    d = st.groupby("Hash").agg(fam=("MalwareFamily", "first"), strace=("Hash", "size"), sendto=("Call_sendto", "sum"))
    for t in ("pcap", "sar"):
        d[t] = pq.read_table(f"{DS}/{chip}/{t}.parquet", columns=["Hash"]).to_pandas().groupby("Hash").size()
    d["fam"] = d.fam.astype(str)
    return d.fillna(0)


print("# Bộ 300 hash có đại diện cho dataset không?\n")
print(f"KS-D giữa bộ chọn và mọi hash mã độc của dataset (cùng chip), theo số đo từng hash. **Ngẫu nhiên** = KS-D của "
      f"{REPS} bộ cùng cỡ, cùng tỉ lệ họ bốc ngẫu nhiên từ dataset: trung vị [p95]. Bộ chọn ≤ p95 ngẫu nhiên → "
      "không lệch hơn một bộ ngẫu nhiên.\n")
COLS = ["strace", "pcap", "sar", "sendto"]
for chip in ("arm", "mips", "mipsel", "x86"):
    d = per_hash(chip)
    hs = [h for h in pick[chip] if h in d.index]
    sel = d.loc[hs]
    want = collections.Counter(sel.fam)
    pools = {f: sorted(d.index[d.fam == f]) for f in want}
    rng = random.Random(f"eval300:{chip}")
    rand = {c: [] for c in COLS}
    for _ in range(REPS):
        r = [h for f, n in sorted(want.items()) for h in rng.sample(pools[f], min(n, len(pools[f])))]
        for c in COLS:
            rand[c].append(ks_2samp(d.loc[r, c], d[c]).statistic)
    print(f"## {chip}: {len(hs)} / {len(pick[chip])} hash có trong dataset (dataset {len(d)} hash mã độc)\n")
    print("| số đo / hash | bộ chọn: trung vị | dataset: trung vị | KS-D bộ chọn | ngẫu nhiên: trung vị [p95] | |")
    print("|---|---|---|---|---|---|")
    for c in COLS:
        k = ks_2samp(sel[c], d[c]).statistic
        m, p95 = np.median(rand[c]), np.percentile(rand[c], 95)
        print(f"| {c} | {sel[c].median():.0f} | {d[c].median():.0f} | {k:.3f} | {m:.3f} [{p95:.3f}] | "
              f"{'✅' if k <= p95 else '❌'} |")
    dead = sel[(sel.pcap <= 2) | (sel.strace <= 20)]
    print(f"\nHọ: " + ", ".join(f"{f} {n}" for f, n in want.most_common()) +
          f". Hash 'chết' (pcap ≤ 2 cửa sổ hoặc strace ≤ 20): {len(dead)} (dataset: "
          f"{((d.pcap <= 2) | (d.strace <= 20)).mean() * 100:.0f} % hash). Trùng hashes10: {len(set(hs) & h10)}.\n")
