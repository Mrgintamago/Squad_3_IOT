"""Bảng so với dataset qua MỌI lần chạy, cùng 1 cách tính cho strace / sar / pcap (để thấy quyết định nào cải thiện gì).
python -I -X utf8 numbers_table.py <thư mục kéo về như dist.py> <dataset> <file lần chạy> > numbers_table.md

File lần chạy (# là chú thích): chip | nhãn | từ (ISO, vd 2026-10-27T01:22) | đến | đổi gì
Mỗi lần chạy: hash chạy nhiều lần trong khung lấy lượt mới nhất; so với dataset cùng các hash đó.
- KS-D TB từng bảng (cùng bộ đặc trưng với dist.py: 15 syscall nhiều nhất trong dataset của các hash, 13 cột sar, 18 cột pcap)
- chỉ số chính, % lệch so với dataset (TB mỗi hash cho strace / pcap; TB mỗi giây cho sar).
"""
import json
import os
import sys

import numpy as np
import pandas as pd
import pyarrow.parquet as pq
from scipy.stats import ks_2samp

sys.stdout.reconfigure(newline="\n")   # Windows: print ra file mặc định CRLF → luôn LF (gửi sang Ubuntu / git)

SRC, DS, RUNS = sys.argv[1:4]
SAR = ["cpu-load[0].usr", "cpu-load[0].sys", "cpu-load[0].idle", "queue.ldavg-1", "queue.runq-sz",
       "process-and-context-switch.proc", "process-and-context-switch.cswch", "memory.memused-percent", "paging.fault",
       "network.net-dev[0].rxpck", "network.net-dev[0].txpck", "network.net-dev[1].rxpck", "network.net-dev[1].txpck"]
PCAP = ["Header_Length", "Protocol Type", "Time_To_Live", "Rate", "syn_flag_number", "rst_flag_number",
        "ack_flag_number", "TCP", "UDP", "DNS", "Telnet", "HTTP", "ICMP", "Tot sum", "AVG", "Std", "IAT", "Number"]
idx = [json.loads(l) for l in open(os.path.join(SRC, "index.jsonl"), encoding="utf8")]
runs = [[x.strip() for x in l.split("|")] for l in open(RUNS, encoding="utf8") if l.strip() and not l.startswith("#")]


def num(s):
    return pd.to_numeric(s, errors="coerce").dropna()


def ks(a, b):
    a, b = num(a), num(b)
    return ks_2samp(a, b).statistic if len(a) >= 5 and len(b) >= 5 else np.nan


def pct(a, b):
    return (a - b) / b * 100 if b else np.nan


def load(chip, sel, tab):
    parts = []
    for r in sel.values():
        p = os.path.join(SRC, "runs", chip, r["run"], "features", tab + ".parquet")
        if os.path.isfile(p):
            parts.append(pd.read_parquet(p))
    return pd.concat(parts, ignore_index=True) if parts else pd.DataFrame()


ds_cache = {}


def dataset(chip, hs):
    key = (chip, tuple(sorted(hs)))
    if key not in ds_cache:
        out = {}
        for tab in ("strace", "sar", "pcap"):
            path = os.path.join(DS, chip, tab + ".parquet")
            have = pq.read_schema(path).names
            cols = [c for c in have if c.startswith("Call_")] if tab == "strace" else \
                [c for c in (SAR if tab == "sar" else PCAP) if c in have]
            out[tab] = pq.read_table(path, columns=["Hash"] + cols, filters=[("Hash", "in", sorted(hs))]).to_pandas()
        st = out["strace"].drop(columns="Hash")
        out["calls"] = list(st.sum().sort_values(ascending=False).index[:15])
        ds_cache[key] = out
    return ds_cache[key]


rows = []
for chip, lab, a, b, what in runs:
    sel = {}
    for r in sorted(idx, key=lambda r: r["started"]):
        if r["chip"] == chip and r.get("has_features") and a <= r["started"][:16] < b:
            sel[r["sha"]] = r
    if not sel:
        continue
    d = dataset(chip, sel)
    n = len(sel)
    sb = {t: load(chip, sel, t) for t in ("strace", "sar", "pcap")}
    k = {}
    for tab, cols in (("strace", d["calls"]), ("sar", SAR), ("pcap", PCAP)):
        v = [ks(sb[tab][c], d[tab][c]) for c in cols if c in sb[tab] and c in d[tab]]
        k[tab] = np.nanmean(v)
    st, ss = sb["strace"], d["strace"]
    m = {
        "strace cửa sổ": pct(len(st) / n, len(ss) / n),
        "sendto": pct(st["Call_sendto"].sum() / n, ss["Call_sendto"].sum() / n),
        "recvfrom": pct(st["Call_recvfrom"].sum() / n, ss["Call_recvfrom"].sum() / n),
        "sar nhận": pct(num(sb["sar"]["network.net-dev[1].rxpck"]).mean(), num(d["sar"]["network.net-dev[1].rxpck"]).mean()),
        "sar gửi": pct(num(sb["sar"]["network.net-dev[1].txpck"]).mean(), num(d["sar"]["network.net-dev[1].txpck"]).mean()),
        "sar proc": pct(num(sb["sar"]["process-and-context-switch.proc"]).mean(),
                        num(d["sar"]["process-and-context-switch.proc"]).mean()),
        "pcap cửa sổ": pct(len(sb["pcap"]) / n, len(d["pcap"]) / n),
        "RST": (num(sb["pcap"]["rst_flag_number"]).mean(), num(d["pcap"]["rst_flag_number"]).mean()),
        "ACK": (num(sb["pcap"]["ack_flag_number"]).mean(), num(d["pcap"]["ack_flag_number"]).mean()),
        "ICMP": (num(sb["pcap"]["ICMP"]).mean(), num(d["pcap"]["ICMP"]).mean()),
    }
    rows.append((chip, lab, what, n, k, m))

for chip in dict.fromkeys(r[0] for r in rows):
    print(f"\n## {chip.upper()}\n")
    print("KS-D TB (0 = trùng dataset):\n")
    print("| # | Lần chạy | Đổi gì | hash | strace | sar | pcap |\n|---|---|---|---|---|---|---|")
    for i, (c, lab, what, n, k, m) in enumerate(r for r in rows if r[0] == chip):
        print(f"| {i + 1} | {lab} | {what} | {n} | {k['strace']:.3f} | {k['sar']:.3f} | {k['pcap']:.3f} |")
    print("\nChỉ số chính, lệch so với dataset (cờ pcap: % cửa sổ sandbox / dataset):\n")
    print("| # | Lần chạy | strace cửa sổ | `sendto` | `recvfrom` | sar nhận | sar gửi | sar tiến trình | pcap cửa sổ | RST | ACK | ICMP |")
    print("|---|---|---|---|---|---|---|---|---|---|---|---|")
    for i, (c, lab, what, n, k, m) in enumerate(r for r in rows if r[0] == chip):
        f = lambda x: "–" if x is None or np.isnan(x) else f"{x:+.0f} %"
        g = lambda t: f"{t[0] * 100:.1f} / {t[1] * 100:.1f}"
        print(f"| {i + 1} | {lab} | {f(m['strace cửa sổ'])} | {f(m['sendto'])} | {f(m['recvfrom'])} | {f(m['sar nhận'])} | "
              f"{f(m['sar gửi'])} | {f(m['sar proc'])} | {f(m['pcap cửa sổ'])} | {g(m['RST'])} | {g(m['ACK'])} | {g(m['ICMP'])} |")
