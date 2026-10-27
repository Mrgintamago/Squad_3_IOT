"""Dataset có lưu lượng TẤN CÔNG (C2 ra lệnh flood) mà sandbox không có không? → quyết định có cần dịch ngược C2 không.
python -I -X utf8 tan_cong.py <thư mục kéo về như dist.py> <dataset> <hashes10.txt> > tan_cong.md

Cửa sổ pcap = 10 gói (cả hai chiều, bắt ở máy chủ). Dấu hiệu flood trong 1 cửa sổ: Rate (gói/s) rất cao và một giao thức
chiếm hết (UDP không phải DNS, hoặc TCP mà không phải SYN quét). Ngưỡng Rate = p99 Rate của mọi lượt sandbox (sandbox
không có C2 nên không flood) → cửa sổ dataset vượt ngưỡng đó là "nhanh hơn mọi thứ sandbox từng thấy".
1) Mọi hash mã độc dataset theo chip: bao nhiêu % hash có ≥ 10 cửa sổ kiểu flood.
2) Từng hash của hashes10: dataset vs lượt sandbox mới nhất cùng hash.
"""
import json
import os
import sys

import numpy as np
import pandas as pd
import pyarrow.parquet as pq

sys.stdout.reconfigure(newline="\n")   # Windows: print ra file mặc định CRLF → luôn LF (gửi sang Ubuntu / git)

SRC, DS, H10 = sys.argv[1:4]
COLS = ["Rate", "UDP", "DNS", "TCP", "syn_flag_number", "ack_flag_number", "ICMP", "Tot sum"]
idx = [json.loads(l) for l in open(os.path.join(SRC, "index.jsonl"), encoding="utf8")]
h10 = [l.split()[:2] for l in open(H10, encoding="utf8") if l.strip() and not l.startswith("#")]


def flood(d, thr):
    fast = d.Rate > thr
    udp = (d.UDP >= 0.99) & (d.DNS <= 0.01)
    tcp = (d.TCP >= 0.99) & (d.syn_flag_number < 0.5)
    return fast & (udp | tcp), fast & udp, fast & tcp


print("# Dataset có lưu lượng tấn công không?\n")
for chip in ("arm", "mips"):
    sb = []
    latest = {}
    for r in sorted((r for r in idx if r["chip"] == chip and r.get("has_features")), key=lambda r: r["started"]):
        p = os.path.join(SRC, "runs", chip, r["run"], "features", "pcap.parquet")
        if os.path.isfile(p):
            d = pd.read_parquet(p, columns=COLS)
            d["run"] = r["run"]
            sb.append(d)
            latest[r["sha"]] = d
    sb = pd.concat(sb, ignore_index=True)
    thr = float(np.percentile(pd.to_numeric(sb.Rate, errors="coerce").dropna(), 99))
    t = pq.read_table(os.path.join(DS, chip, "pcap.parquet"), columns=["Hash", "MalwareFamily"] + COLS).to_pandas()
    t = t[t.MalwareFamily.astype(str) != "Benign"]
    for c in COLS:
        t[c] = pd.to_numeric(t[c], errors="coerce")
    f_all, f_udp, f_tcp = flood(t, thr)
    t["f"], t["fu"], t["ft"] = f_all, f_udp, f_tcp
    per = t.groupby("Hash").agg(fam=("MalwareFamily", "first"), n=("Rate", "size"), f=("f", "sum"), fu=("fu", "sum"),
                                ft=("ft", "sum"), rmax=("Rate", "max"))
    per["fam"] = per.fam.astype(str)
    print(f"## {chip}: {len(per)} hash mã độc, ngưỡng Rate = p99 sandbox = {thr:,.0f} gói/s "
          f"({len(sb)} cửa sổ sandbox, {sb.run.nunique()} lượt)\n")
    has = per[per.f >= 10]
    print(f"- Hash có ≥ 10 cửa sổ kiểu flood: **{len(has)} / {len(per)} ({len(has) / len(per) * 100:.1f} %)** "
          f"(UDP {int((per.fu >= 10).sum())}, TCP không SYN {int((per.ft >= 10).sum())}); "
          f"cửa sổ flood = {t.f.mean() * 100:.2f} % mọi cửa sổ dataset.")
    if len(has):
        print("- Theo họ: " + ", ".join(f"{f} {n}/{m}" for f, n, m in
                                       ((f, int((has.fam == f).sum()), int((per.fam == f).sum()))
                                        for f in per.fam.value_counts().index) if n))
    sf = flood(sb.apply(pd.to_numeric, errors="coerce"), thr)[0]
    print(f"- Sandbox: cửa sổ kiểu flood {sf.mean() * 100:.2f} % (theo định nghĩa ≤ 1 % vì ngưỡng là p99).\n")
    print("| hash | họ | dataset: cửa sổ / flood / Rate max | sandbox mới nhất: cửa sổ / flood / Rate max |\n|---|---|---|---|")
    for c, h in h10:
        if c != chip or h not in per.index:
            continue
        p = per.loc[h]
        s = latest.get(h)
        sv = "–" if s is None else (f"{len(s)} / {int(flood(s.apply(pd.to_numeric, errors='coerce'), thr)[0].sum())} / "
                                    f"{pd.to_numeric(s.Rate, errors='coerce').max():,.0f}")
        print(f"| {h[:8]} | {p.fam} | {int(p.n)} / {int(p.f)} / {p.rmax:,.0f} | {sv} |")
    print()
    del t
