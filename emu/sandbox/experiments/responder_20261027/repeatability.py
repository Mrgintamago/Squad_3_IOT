"""Nhiễu lặp lại: chạy lại CÙNG cấu hình, cùng hash, lệch nhau bao nhiêu — đặt cạnh lệch sandbox vs dataset.
python -I -X utf8 repeatability.py <thư mục kéo về như dist.py> <dataset> <chip> <nhãn=HH:MM-HH:MM> [nhãn=…] > repeatability_<chip>.md

Mỗi nhãn = 1 lần chạy, chọn theo khung giờ bắt đầu (lấy từ log run_resp.sh; dist.py gom theo khoảng nghỉ 30 phút nên gộp
nhầm các lần chạy liền nhau). Hash chạy nhiều lần trong khung lấy lượt mới nhất. Cùng bộ đặc trưng với dist.py (15 syscall
nhiều nhất trong dataset của các hash này, SAR, PCAP). Mỗi đặc trưng:
- **lặp lại** = trung vị KS-D giữa từng cặp lần chạy (mức "chạy lại y nguyên vẫn lệch chừng này");
- **vs dataset** = KS-D của từng lần với dataset (trung bình) và của cả các lần gộp lại;
- lệch / lặp lại ≤ 1: sandbox khác dataset không hơn khác chính nó → không còn sửa được bằng cấu hình.
"""
import itertools
import json
import os
import sys

import numpy as np
import pandas as pd
import pyarrow.parquet as pq
from scipy.stats import ks_2samp

sys.stdout.reconfigure(newline="\n")   # Windows: print ra file mặc định CRLF → luôn LF (gửi sang Ubuntu / git)

SRC, DS, CHIP = sys.argv[1:4]
WIN = [a.split("=", 1) for a in sys.argv[4:]]
SAR = ["cpu-load[0].usr", "cpu-load[0].sys", "cpu-load[0].idle", "queue.ldavg-1", "queue.runq-sz",
       "process-and-context-switch.proc", "process-and-context-switch.cswch", "memory.memused-percent", "paging.fault",
       "network.net-dev[0].rxpck", "network.net-dev[0].txpck", "network.net-dev[1].rxpck", "network.net-dev[1].txpck"]
PCAP = ["Header_Length", "Protocol Type", "Time_To_Live", "Rate", "syn_flag_number", "rst_flag_number",
        "ack_flag_number", "TCP", "UDP", "DNS", "Telnet", "HTTP", "ICMP", "Tot sum", "AVG", "Std", "IAT", "Number"]

idx = [json.loads(l) for l in open(os.path.join(SRC, "index.jsonl"), encoding="utf8")]
runs = {}
for lab, w in WIN:
    a, b = w.split("-")
    sel = {}
    for r in sorted(idx, key=lambda r: r["started"]):
        if r["chip"] == CHIP and r.get("has_features") and a <= r["started"][11:16] < b:
            sel[r["sha"]] = r
    runs[lab] = sel
common = sorted(set.intersection(*(set(v) for v in runs.values())))


def read_sb(lab, tab):
    parts = []
    for h in common:
        p = os.path.join(SRC, "runs", CHIP, runs[lab][h]["run"], "features", tab + ".parquet")
        if os.path.isfile(p):
            parts.append(pd.read_parquet(p))
    return pd.concat(parts, ignore_index=True)


def ks(a, b):
    a = pd.to_numeric(a, errors="coerce").dropna().to_numpy(float)
    b = pd.to_numeric(b, errors="coerce").dropna().to_numpy(float)
    return ks_2samp(a, b).statistic if len(a) >= 5 and len(b) >= 5 else np.nan


print(f"# Nhiễu lặp lại · {CHIP} · {len(common)} hash chung · "
      + ", ".join(f"{lab} ({len(runs[lab])} lượt)" for lab, _ in WIN) + "\n")
print("| Bảng | Đặc trưng | lặp lại (trung vị cặp) | vs dataset (TB từng lần) | vs dataset (gộp) | lệch / lặp lại |")
print("|---|---|---|---|---|---|")
summ = {}
for tab in ("strace", "sar", "pcap"):
    path = os.path.join(DS, CHIP, tab + ".parquet")
    have = pq.read_schema(path).names
    if tab == "strace":
        calls = [c for c in have if c.startswith("Call_")]
        d0 = pq.read_table(path, columns=calls, filters=[("Hash", "in", common)]).to_pandas()
        cols = list(d0.sum().sort_values(ascending=False).index[:15])
    else:
        cols = [c for c in (SAR if tab == "sar" else PCAP) if c in have]
        d0 = pq.read_table(path, columns=cols, filters=[("Hash", "in", common)]).to_pandas()
    sb = {lab: read_sb(lab, tab) for lab, _ in WIN}
    pool = pd.concat(sb.values(), ignore_index=True)
    rows = []
    for c in cols:
        if not all(c in s for s in sb.values()):
            continue
        rep = np.nanmedian([ks(sb[x][c], sb[y][c]) for x, y in itertools.combinations(sb, 2)])
        vs = np.nanmean([ks(s[c], d0[c]) for s in sb.values()])
        vp = ks(pool[c], d0[c])
        r = vs / rep if rep and rep > 0 else np.nan
        mark = "" if np.isnan(r) else (" ✅" if r <= 1 else (" ⚠️" if r <= 2 else " ❌"))
        print(f"| {tab} | {c} | {rep:.3f} | {vs:.3f} | {vp:.3f} | {r:.1f}{mark} |")
        rows.append((rep, vs, vp, r))
    a = np.array(rows, float)
    summ[tab] = (np.nanmean(a[:, 0]), np.nanmean(a[:, 1]), np.nanmean(a[:, 2]),
                 int(np.sum(a[:, 3] <= 1)), int(np.sum((a[:, 3] > 1) & (a[:, 3] <= 2))), int(np.sum(a[:, 3] > 2)))
print("\n## Tóm tắt\n\n| Bảng | KS-D lặp lại TB | KS-D vs dataset TB (từng lần) | vs dataset (gộp) | ✅ / ⚠️ / ❌ |\n|---|---|---|---|---|")
for tab, (rp, vs, vp, g, w, b) in summ.items():
    print(f"| {tab} | {rp:.3f} | {vs:.3f} | {vp:.3f} | {g} / {w} / {b} |")
