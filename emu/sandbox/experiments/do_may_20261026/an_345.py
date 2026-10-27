"""So 3 / 4 / 5 máy mỗi chip (theo đợt từng chip, 10 mẫu thật / chip, INetSim, realtime 0,5 s)."""
import glob, json, os, re, statistics as st
from collections import defaultdict
from datetime import datetime

V = os.path.expanduser("~/sandbox_var")
T = datetime.fromisoformat
W = {"3 máy · 4 vCPU": (3, T("2026-10-26T09:13:04"), T("2026-10-26T09:59:38")),
     "5 máy · 8 vCPU": (5, T("2026-10-26T11:04:00"), T("2026-10-26T11:33:31")),
     "4 máy · 8 vCPU": (4, T("2026-10-26T11:41:30"), T("2026-10-26T12:21:51"))}
med = lambda x: round(st.median(x), 1) if x else None
def q(x, p):
    x = sorted(x); return round(x[min(len(x) - 1, int(p * (len(x) - 1) + .5))], 1) if x else None

runs = defaultdict(list)
for f in glob.glob(f"{V}/runs/*/*/run.json"):
    r = json.load(open(f))
    if r.get("kind") != "sample" or not r.get("started"):
        continue
    for k, (n, a, b) in W.items():
        if a <= T(r["started"]) < b:
            runs[k].append(r)

print("cấu hình | lượt đạt | phút | lượt/giờ (đo, gồm đuôi) | lượt/giờ khi đủ máy | lượt trung vị: lần đầu chip / các lần sau | p90 | trễ strace trung vị / p99 | strace / sar / pcap tới sau | realtime đủ | hỏng")
for k, (n, a, b) in W.items():
    rs = [r for r in runs[k] if r["status"] == "done"]
    mins = (b - a).total_seconds() / 60
    first, later = [], []
    for c in {r["chip"] for r in rs}:
        cr = sorted((r for r in rs if r["chip"] == c), key=lambda r: r["started"])
        first += cr[:n]; later += cr[n:]
    rt = [r.get("realtime") or {} for r in rs]
    lag = [x["lag_s"]["median"] for x in rt if x.get("lag_s")]
    p99 = [x["lag_s"]["p99"] for x in rt if x.get("lag_s")]
    ae = defaultdict(list)
    for x in rt:
        for s_, v in ((x.get("edge") or {}).get("after_exec_s") or {}).items():
            if v is not None:
                ae[s_].append(v)
    bad = sum(1 for r in rs if r.get("strace_nul_tail_bytes") or r.get("guest_damaged") or r.get("phase2_errors"))
    full = round(n * 3600 / st.median([r["seconds"] for r in later]), 1) if later else None
    print(k, "|", len(rs), "|", round(mins, 1), "|", round(len(rs) / mins * 60, 1), "|", full, "|",
          med([r["seconds"] for r in first]), "/", med([r["seconds"] for r in later]), "|", q([r["seconds"] for r in rs], .9), "|",
          med(lag), "/", med(p99), "|", med(ae["strace"]), "/", med(ae["sar"]), "/", med(ae["pcap_window"]), "|",
          sum(1 for x in rt if x.get("complete")), "|", bad)

row = re.compile(r"^(\d\d:\d\d:\d\d [AP]M)\s+\d+\s+(\d+)\s+[\d.]+\s+[\d.]+\s+[\d.]+\s+[\d.]+\s+([\d.]+)\s+\d+\s+(.*)$")
def cat(c):
    if "qemu-system" in c.split()[0]: return "qemu"
    if "realtime.py" in c: return "reader"
    return "other"
snap = defaultdict(lambda: defaultdict(float))
for f in sorted(glob.glob(f"{V}/logs/pidstat_20261026_*.log")):
    for line in open(f, errors="replace"):
        m = row.match(line.rstrip("\n"))
        if m:
            t = datetime.combine(datetime(2026, 10, 26).date(), datetime.strptime(m.group(1), "%I:%M:%S %p").time())
            snap[t][cat(m.group(4))] += float(m.group(3))
hu = []
for f in sorted(glob.glob(f"{V}/logs/host_usage_20261026_*.log")):
    for line in open(f):
        p = line.split()
        if len(p) == 22:
            hu.append((T(p[0]), float(p[13]), float(p[14]), float(p[15]), float(p[1])))
print("\ncấu hình | QEMU mỗi máy % | bộ đọc mỗi máy % | khác % | CPU rảnh % | chờ CPU / vCPU")
for k, (n, a, b) in W.items():
    xs = [g for t, g in snap.items() if a <= t < b]
    h = [x for x in hu if a <= x[0] < b]
    vc = 4 if "4 vCPU" in k else 8
    print(k, "|", round(sum(g["qemu"] for g in xs) / len(xs) / n, 1), "|", round(sum(g["reader"] for g in xs) / len(xs) / n, 1), "|",
          round(sum(g["other"] for g in xs) / len(xs), 1), "|", round(sum(x[3] for x in h) / len(h), 1), "|",
          round(sum(x[4] for x in h) / len(h), 1), "/", vc)
