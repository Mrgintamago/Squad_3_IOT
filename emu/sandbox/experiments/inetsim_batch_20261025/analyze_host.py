"""Phân tích host_usage (vmstat 10 s) + pidstat (CPU theo tiến trình) của đợt INetSim; trùng hash với đợt đêm."""
import glob, json, re, statistics as st
from collections import defaultdict, Counter
from datetime import datetime, timedelta

P = "D:/DATN/Squad_3_IOC/emu/sandbox/sandbox_pull/20261026_072450"
T = datetime.fromisoformat
PH = [("lanh1", T("2026-10-25T20:42:00"), T("2026-10-25T22:26:30")),
      ("that", T("2026-10-25T23:38:10"), T("2026-10-26T02:47:15")),
      ("lanh_bu", T("2026-10-26T02:49:50"), T("2026-10-26T03:15:05"))]
CHIP_REAL = [("arm", "23:38:07", "00:23:10"), ("mips", "00:23:13", "01:09:47"),
             ("mipsel", "01:09:51", "02:00:08"), ("x86", "02:00:11", "02:47:19")]


def ph(t):
    for n, a, b in PH:
        if a <= t < b:
            return n


def med(x):
    return round(st.median(x), 1) if x else None


def mean(x):
    return round(sum(x) / len(x), 1) if x else None


# vmstat: ts r b swpd free buff cache si so bi bo in cs us sy id wa st gu l1 l5 l15
cols = "r b swpd free buff cache si so bi bo in cs us sy id wa st gu l1 l5 l15".split()
hu = defaultdict(lambda: defaultdict(list))
for line in open(f"{P}/logs/host_usage_20261025_2042.log"):
    p = line.split()
    if len(p) != len(cols) + 1:
        continue
    t = T(p[0]); v = dict(zip(cols, map(float, p[1:])))
    n = ph(t)
    keys = [n] if n else []
    if n == "that":
        hh = t.strftime("%H:%M:%S")
        for c, a, b in CHIP_REAL:
            if (a <= hh < b) if a < b else (hh >= a or hh < b):
                keys.append("that/" + c)
    for k in keys:
        for c in cols:
            hu[k][c].append(v[c])
print("## A1/A2 vmstat theo pha (trung bình; free/swpd MB)")
print("pha | n | us | sy | id | wa | r (hàng đợi) | load1 | free MB (min) | swap dùng MB (max) | si/so (max) | bo KB/s (tb)")
for k in ["lanh1", "that", "that/arm", "that/mips", "that/mipsel", "that/x86", "lanh_bu"]:
    d = hu[k]
    if not d["us"]:
        continue
    print(k, len(d["us"]), mean(d["us"]), mean(d["sy"]), mean(d["id"]), mean(d["wa"]), mean(d["r"]), mean(d["l1"]),
          round(min(d["free"]) / 1024), round(max(d["swpd"]) / 1024), (max(d["si"]), max(d["so"])), mean(d["bo"]),
          "id=0 tỉ lệ", round(sum(1 for x in d["id"] if x == 0) / len(d["id"]), 2))

# pidstat -u -h -l 10: "HH:MM:SS AM UID PID %usr %system %guest %wait %CPU CPU Command..."
row = re.compile(r"^(\d\d:\d\d:\d\d [AP]M)\s+\d+\s+(\d+)\s+([\d.]+)\s+([\d.]+)\s+([\d.]+)\s+([\d.]+)\s+([\d.]+)\s+\d+\s+(.*)$")


def cat(cmd):
    if cmd.startswith("/usr/bin/qemu-system") or "qemu-system" in cmd.split()[0]:
        return "qemu"
    if "realtime.py" in cmd:
        return "realtime_reader"
    if "tshark" in cmd or "dumpcap" in cmd:
        return "tshark"
    if "inetsim" in cmd or "dnsmasq" in cmd:
        return "inetsim_dns"
    if "sandbox.py" in cmd:
        return "sandbox_run"
    if "server.py" in cmd or "worker" in cmd:
        return "worker"
    if "pidstat" in cmd or "vmstat" in cmd:
        return "logger"
    if cmd.startswith("sshd") or "ssh" in cmd.split()[0]:
        return "ssh"
    if cmd.startswith("kworker") or cmd.startswith("ksoftirq") or cmd.startswith("rcu") or cmd.startswith("kswapd"):
        return "kernel"
    return "khac"


day = datetime(2026, 10, 25); prev = None
snap = defaultdict(lambda: defaultdict(float))  # thời điểm -> nhóm -> %CPU
top_other = Counter()
for line in open(f"{P}/logs/pidstat_20261025_2330.log", encoding="utf-8", errors="replace"):
    m = row.match(line.rstrip("\n"))
    if not m:
        continue
    tt = datetime.strptime(m.group(1), "%I:%M:%S %p").time()
    if prev and tt < prev and prev.hour >= 12 and tt.hour < 12:
        day += timedelta(days=1)
    prev = tt
    t = datetime.combine(day.date(), tt)
    c = cat(m.group(8)); cpu = float(m.group(7))
    snap[t][c] += cpu
    if c == "khac":
        top_other[m.group(8).split()[0][:40]] += cpu
groups = ["qemu", "realtime_reader", "tshark", "inetsim_dns", "sandbox_run", "worker", "kernel", "ssh", "logger", "khac"]
agg = defaultdict(lambda: defaultdict(list))
for t, g in snap.items():
    n = ph(t)
    if not n:
        continue
    ks = [n]
    if n == "that":
        hh = t.strftime("%H:%M:%S")
        for c, a, b in CHIP_REAL:
            if (a <= hh < b) if a < b else (hh >= a or hh < b):
                ks.append("that/" + c)
    for k in ks:
        for gg in groups:
            agg[k][gg].append(g.get(gg, 0.0))
        agg[k]["TONG"].append(sum(g.values()))
print("\n## A1 pidstat: %CPU trung bình theo nhóm (4 nhân = 400 %)")
print("pha | n | " + " | ".join(groups) + " | TỔNG")
for k in ["that", "that/arm", "that/mips", "that/mipsel", "that/x86", "lanh_bu"]:
    a = agg[k]
    if a["TONG"]:
        print(k, len(a["TONG"]), " ".join(f"{g}={mean(a[g])}" for g in groups), "TONG", mean(a["TONG"]))
print("khác (top):", top_other.most_common(8))

# trùng hash mẫu thật: đêm (cô lập) vs đợt INetSim
by = defaultdict(lambda: defaultdict(set))
for f in glob.glob(f"{P}/runs/*/*/run.json"):
    r = json.load(open(f, encoding="utf-8"))
    if r.get("kind") != "sample" or r.get("status") != "done" or not r.get("started"):
        continue
    s = T(r["started"])
    if T("2026-10-25T02:13") <= s < T("2026-10-25T07:58"):
        by[r["chip"]]["dem"].add(r["sha256"])
    elif T("2026-10-25T23:37") <= s < T("2026-10-26T02:48"):
        by[r["chip"]]["inet"].add(r["sha256"])
        if r["chip"] == "arm":
            by["arm"]["inet_sys"].add((r["sha256"][:12], r["convert"]["strace"]["syscalls"] if r.get("convert") else None, (r.get("convert") or {}).get("label")))
print("\n## Trùng hash mẫu thật đêm vs INetSim")
for c in ("arm", "mips", "mipsel", "x86"):
    print(c, "đêm", len(by[c]["dem"]), "INetSim", len(by[c]["inet"]), "chung", len(by[c]["dem"] & by[c]["inet"]))
arm = sorted(by["arm"]["inet_sys"], key=lambda x: x[1] or 0)
print("ARM INetSim syscall phân bố:", [x[1] for x in arm])
print("ARM nhãn:", Counter(x[2] for x in arm))
