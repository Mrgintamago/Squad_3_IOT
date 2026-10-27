"""Theo từng đợt chip (theo đợt từng chip như CIC): CPU rảnh / hàng đợi CPU trong đợt (host_usage), thời gian lượt lần đầu
vs các lần sau, trễ strace realtime. So lượt 4 máy không gap (11:41) với 4 máy RUN_GAP 25 s (17:20). Chạy trong Ubuntu."""
import glob, json, os, statistics as st
from datetime import datetime

V = os.path.expanduser("~/sandbox_var")
T = datetime.fromisoformat
W = {"4 máy, không gap": (4, T("2026-10-26T11:41:30"), T("2026-10-26T12:21:51")),
     "4 máy, gap 25 s": (4, T("2026-10-26T17:20:40"), T("2026-10-26T18:20:00"))}
med = lambda x: round(st.median(x), 1) if x else None
def q(x, p):
    x = sorted(x); return round(x[min(len(x) - 1, int(p * (len(x) - 1) + .5))], 1) if x else None

hu = []
for f in sorted(glob.glob(f"{V}/logs/host_usage_20261026_*.log")):
    for line in open(f):
        p = line.split()
        if len(p) == 22:
            hu.append((T(p[0]), float(p[15]), float(p[1])))     # (giờ, id %, r)
runs = [json.load(open(f)) for f in glob.glob(f"{V}/runs/*/*/run.json")]
for k, (n, a, b) in W.items():
    print(f"\n== {k}")
    print("chip | đợt (phút) | CPU rảnh TB / thấp nhất | hàng đợi CPU TB / cao nhất | lượt: lần đầu / sau | trễ strace p99 trung vị | strace tới sau")
    for c in ("arm", "mips", "mipsel", "x86"):
        rs = sorted((r for r in runs if r.get("kind") == "sample" and r.get("status") == "done" and r["chip"] == c
                     and a <= T(r["started"]) < b), key=lambda r: r["started"])
        if not rs:
            continue
        w0, w1 = T(rs[0]["started"]), max(T(r["finished"]) for r in rs)
        h = [x for x in hu if w0 <= x[0] < w1]
        rt = [r.get("realtime") or {} for r in rs]
        p99 = [x["lag_s"]["p99"] for x in rt if x.get("lag_s")]
        se = [((x.get("edge") or {}).get("after_exec_s") or {}).get("strace") for x in rt]
        print(c, "|", round((w1 - w0).total_seconds() / 60, 1), "|", round(sum(x[1] for x in h) / len(h), 1) if h else "-", "/",
              min(x[1] for x in h) if h else "-", "|", round(sum(x[2] for x in h) / len(h), 1) if h else "-", "/", max(x[2] for x in h) if h else "-",
              "|", med([r["seconds"] for r in rs[:n]]), "/", med([r["seconds"] for r in rs[n:]]), "|", med(p99), "|",
              med([x for x in se if x is not None]))
