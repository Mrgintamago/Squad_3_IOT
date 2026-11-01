"""Hướng lệch (KS-D không cho biết lệch về phía nào): trung bình mỗi hash / mỗi cửa sổ của từng nhóm sandbox so với
dataset cùng hash. Nhóm như dist.py: tập convert + bản QEMU + phiên (2 lượt cách nhau > 30 phút là nhóm mới), hash chạy
nhiều lần trong nhóm lấy lượt mới nhất.
python -I -X utf8 direction.py <thư mục kéo về như dist.py> <dataset> [--qemu 6.2] > direction.md
"""
import collections
import datetime
import json
import os
import sys

import pandas as pd
import pyarrow.parquet as pq

sys.stdout.reconfigure(newline="\n")   # Windows: print ra file mặc định CRLF → luôn LF (gửi sang Ubuntu / git)

SRC, DS = sys.argv[1:3]
QEMU = sys.argv[sys.argv.index("--qemu") + 1] if "--qemu" in sys.argv else ""
GAP = datetime.timedelta(minutes=30)
PC = ["rst_flag_number", "ack_flag_number", "syn_flag_number", "ICMP", "DNS", "Time_To_Live"]
ST = ["Call_socket", "Call_connect", "Call_sendto", "Call_recvfrom", "Call_getpid", "Call_close"]

idx = [json.loads(l) for l in open(os.path.join(SRC, "index.jsonl"), encoding="utf8")]
groups = collections.defaultdict(dict)   # (chip, nhãn) -> {sha: thư mục features}
last = {}
for r in sorted(idx, key=lambda r: r["started"]):
    if not r.get("has_features") or not (r.get("qemu") or "").startswith(QEMU):
        continue
    t = datetime.datetime.fromisoformat(r["started"][:19])
    k = (r["chip"], r["subset"], r["qemu"])
    if k not in last or t - last[k][0] > GAP:
        last[k] = (t, f"{r['subset'].split('+')[-1]} q{r['qemu'][:3]} {t:%d/%m %H:%M}")
    last[k] = (t, last[k][1])
    groups[(r["chip"], last[k][1])][r["sha"]] = os.path.join(SRC, "runs", r["chip"], r["run"], "features")


def summ(st, sa, pc, nh):
    o = {"cửa sổ strace / hash": len(st) / nh, "cửa sổ pcap / hash": len(pc) / nh}
    for c in ST:
        if c in st:
            o[c + " / hash"] = st[c].sum() / nh
    for c in PC:
        o[c] = pc[c].mean()
    for i in (0, 1):
        for k in ("rxpck", "txpck"):
            c = f"network.net-dev[{i}].{k}"
            if c in sa:
                o[f"dev{i}.{k} (gói/s)"] = pd.to_numeric(sa[c], errors="coerce").mean()
    return o


for chip in sorted({c for c, _ in groups}):
    rows, H = {}, set()
    for (c, g), d in groups.items():
        if c != chip:
            continue
        H |= set(d)
        load = lambda t: pd.concat([pd.read_parquet(f"{p}/{t}.parquet") for p in d.values()
                                    if os.path.exists(f"{p}/{t}.parquet")])
        rows[g] = summ(load("strace"), load("sar"), load("pcap"), len(d))
    H = sorted(H)
    rd = lambda t, cols=None: pq.read_table(f"{DS}/{chip}/{t}.parquet", filters=[("Hash", "in", H)],
                                            columns=cols).to_pandas()
    stc = [c for c in pq.read_schema(f"{DS}/{chip}/strace.parquet").names if c in ST]
    rows["dataset"] = summ(rd("strace", stc + ["Hash"]), rd("sar"), rd("pcap", PC + ["Hash"]), len(H))
    print(f"\n## {chip} ({len(H)} hash)\n")
    print(pd.DataFrame(rows).round(3).to_markdown())
