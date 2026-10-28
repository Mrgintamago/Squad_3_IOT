"""Đợt đo ngắn 26/10: A RT_INTERVAL=0.5 (09:13:04-09:59:38) vs B 1 s (09:59:39-10:48:09), cùng 40 hash, 3 máy."""
import glob, json, os, re, statistics as st
from collections import defaultdict
from datetime import datetime

V = os.path.expanduser("~/sandbox_var")
T = datetime.fromisoformat
W = {"A 0.5s": (T("2026-10-26T09:13:04"), T("2026-10-26T09:59:38")), "B 1s": (T("2026-10-26T09:59:39"), T("2026-10-26T10:48:09"))}
med = lambda x: round(st.median(x), 2) if x else None
def q(x, p):
    x = sorted(x); return round(x[min(len(x) - 1, int(p * (len(x) - 1) + .5))], 2) if x else None

runs = defaultdict(list)
for f in glob.glob(f"{V}/runs/*/*/run.json"):
    r = json.load(open(f))
    if r.get("kind") != "sample" or not r.get("started"):
        continue
    s = T(r["started"])
    for k, (a, b) in W.items():
        if a <= s < b:
            runs[k].append(r)
print("cấu hình | lượt | đạt | phút | lượt/giờ | thời gian lượt trung vị | lag strace trung vị (trung vị các lượt) | p99 | max | strace tới sau (s) | sar | pcap | complete | rớt edge | rt_interval")
hashes = {}
for k, rs in list(runs.items()):
    a, b = W[k]; mins = (b - a).total_seconds() / 60
    ok = [r for r in rs if r["status"] == "done"]
    rt = [r.get("realtime") or {} for r in ok]
    lag = [x["lag_s"]["median"] for x in rt if x.get("lag_s")]
    p99 = [x["lag_s"]["p99"] for x in rt if x.get("lag_s")]
    mx = [x["lag_s"]["max"] for x in rt if x.get("lag_s")]
    ae = defaultdict(list)
    for x in rt:
        for s_, v in ((x.get("edge") or {}).get("after_exec_s") or {}).items():
            if v is not None:
                ae[s_].append(v)
    drop = sum(((x.get("edge") or {}).get("dropped") or 0) for x in rt)
    comp = sum(1 for x in rt if x.get("complete"))
    iv = {str((r.get("dispatch") or {}).get("rt_interval")) for r in ok}
    print(k, len(rs), len(ok), round(mins, 1), round(len(ok) / mins * 60, 1), med([r["seconds"] for r in ok]), med(lag), med(p99), q(mx, 1),
          med(ae["strace"]), med(ae["sar"]), med(ae["pcap_window"]), comp, drop, iv)
    hs = {r["sha256"] for r in ok}
    hashes[k] = hs
print("cùng bộ hash:", hashes.get("A 0.5s") == hashes.get("B 1s"), {k: len(v) for k, v in hashes.items()})

# pidstat theo nhóm
row = re.compile(r"^(\d\d:\d\d:\d\d [AP]M)\s+\d+\s+(\d+)\s+[\d.]+\s+[\d.]+\s+[\d.]+\s+[\d.]+\s+([\d.]+)\s+\d+\s+(.*)$")
def cat(c):
    if "qemu-system" in c.split()[0]: return "qemu"
    if "realtime.py" in c: return "reader"
    return "other"
snap = defaultdict(lambda: defaultdict(float))
for line in open(sorted(glob.glob(f"{V}/logs/pidstat_20261026_0825.log"))[0], errors="replace"):
    m = row.match(line.rstrip("\n"))
    if m:
        t = datetime.combine(datetime(2026, 10, 26).date(), datetime.strptime(m.group(1), "%I:%M:%S %p").time())
        snap[t][cat(m.group(4))] += float(m.group(3))
print("\ncấu hình | QEMU % | bộ đọc % | khác % | tổng % (thang 400)")
for k, (a, b) in W.items():
    xs = [g for t, g in snap.items() if a <= t < b]
    avg = lambda key: round(sum(g.get(key, 0) for g in xs) / len(xs), 1)
    print(k, avg("qemu"), avg("reader"), avg("other"), round(sum(sum(g.values()) for g in xs) / len(xs), 1))
# vmstat
hu = defaultdict(list)
for line in open(f"{V}/logs/host_usage_20261026_0825.log"):
    p = line.split()
    if len(p) != 22: continue
    t = T(p[0])
    for k, (a, b) in W.items():
        if a <= t < b: hu[k].append((float(p[13]), float(p[14]), float(p[15]), float(p[1])))
print("\ncấu hình | us | sy | id | hàng đợi r")
for k, v in hu.items():
    print(k, *[round(sum(x[i] for x in v) / len(v), 1) for i in range(4)])
