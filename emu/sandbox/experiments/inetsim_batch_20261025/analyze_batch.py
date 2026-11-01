"""Phân tích đợt INetSim 25-26/10 (A1-A7, B1-B3). Chỉ đọc. In bảng ra stdout."""
import glob, json, os, re, statistics as st, sys
from collections import defaultdict, Counter
from datetime import datetime, timedelta

P = "D:/DATN/Squad_3_IOC/emu/sandbox/sandbox_pull/20261026_072450"
LIVE = "D:/DATN/Squad_3_IOC/outputs/results/realtime/live_20261025_204040.jsonl"
T = lambda s: datetime.fromisoformat(s)

PH = [  # pha của đợt INetSim (giờ Ubuntu)
    ("lanh1", T("2026-10-25T20:41:00"), T("2026-10-25T22:27:00")),
    ("lanh_le", T("2026-10-25T23:31:00"), T("2026-10-25T23:37:45")),
    ("that", T("2026-10-25T23:37:45"), T("2026-10-26T02:48:00")),
    ("lanh_bu", T("2026-10-26T02:49:00"), T("2026-10-26T03:16:00")),
]
NIGHT = (T("2026-10-25T02:13:00"), T("2026-10-25T07:58:00"))  # đợt đêm cô lập


def phase(t):
    for n, a, b in PH:
        if a <= t < b:
            return n
    if NIGHT[0] <= t < NIGHT[1]:
        return "dem"
    return None


def q(xs, p):
    xs = sorted(xs)
    return xs[min(len(xs) - 1, int(p * (len(xs) - 1) + 0.5))] if xs else float("nan")


def med(xs):
    return st.median(xs) if xs else float("nan")


runs = []
for f in glob.glob(f"{P}/runs/*/*/run.json"):
    try:
        r = json.load(open(f, encoding="utf-8"))
    except Exception:
        continue
    if not r.get("started"):
        continue
    ph = phase(T(r["started"]))
    if not ph:
        continue
    r["_ph"], r["_dir"] = ph, os.path.dirname(f)
    runs.append(r)


def grp(r):
    return "lanh" if r["kind"] == "benign" else "that"


print("## Số lượt theo pha / loại / trạng thái")
c = Counter((r["_ph"], r["kind"], r["chip"], r["status"]) for r in runs)
for k in sorted(c):
    print(k, c[k])

batch = [r for r in runs if r["_ph"] != "dem"]
night = [r for r in runs if r["_ph"] == "dem"]
okb = [r for r in batch if r["status"] == "done"]

print("\n## A3 thời gian 1 lượt (s) + thông lượng")
for g in ("lanh", "that"):
    for chip in ("arm", "mips", "mipsel", "x86"):
        xs = [r["seconds"] for r in okb if grp(r) == g and r["chip"] == chip and r.get("seconds")]
        if xs:
            print(g, chip, "n", len(xs), "med", med(xs), "p90", q(xs, .9), "max", max(xs))
for n, a, b in PH:
    rr = [r for r in okb if r["_ph"] == n]
    if rr:
        t0 = min(T(r["started"]) for r in rr); t1 = max(T(r["finished"]) for r in rr)
        h = (t1 - t0).total_seconds() / 3600
        print("pha", n, len(rr), "lượt", t0.time(), "->", t1.time(), f"{h:.2f} h", f"{len(rr)/h:.1f} lượt/h", f"{h*3600/len(rr):.0f} s/lượt")
for chip in ("arm", "mips", "mipsel", "x86"):
    rr = [r for r in okb if r["_ph"] == "that" and r["chip"] == chip]
    t0 = min(T(r["started"]) for r in rr); t1 = max(T(r["finished"]) for r in rr)
    print("that chip", chip, t0.time(), "->", t1.time(), f"{(t1-t0).total_seconds()/60:.0f} phút")
xs = [r["seconds"] for r in night if r["status"] == "done" and r.get("seconds")]
print("đêm cô lập: n", len(xs), "med", med(xs))

print("\n## A4 trễ realtime (strace lag_s, after_exec_s)")
def rtrow(rs, label):
    lag = [r["realtime"]["lag_s"]["median"] for r in rs if (r.get("realtime") or {}).get("lag_s")]
    p99 = [r["realtime"]["lag_s"]["p99"] for r in rs if (r.get("realtime") or {}).get("lag_s")]
    mx = [r["realtime"]["lag_s"]["max"] for r in rs if (r.get("realtime") or {}).get("lag_s")]
    ae = defaultdict(list)
    for r in rs:
        e = ((r.get("realtime") or {}).get("edge") or {}).get("after_exec_s") or {}
        for k, v in e.items():
            if v is not None:
                ae[k].append(v)
    comp = sum(1 for r in rs if (r.get("realtime") or {}).get("complete"))
    ver = sum(1 for r in rs if (r.get("realtime") or {}).get("verified"))
    rd = Counter((r.get("realtime") or {}).get("read") for r in rs)
    print(label, "n", len(rs), "có lag", len(lag), "lag trung vị các lượt", round(med(lag), 2), "p99 trung vị", round(med(p99), 2),
          "max lớn nhất", round(max(mx), 1) if mx else None, "complete", comp, "verified", ver, dict(rd),
          {k: round(med(v), 1) for k, v in ae.items()})
for g in ("lanh", "that"):
    for chip in ("arm", "mips", "mipsel", "x86"):
        rtrow([r for r in okb if grp(r) == g and r["chip"] == chip], f"{g}/{chip}")
for chip in ("arm", "mips", "mipsel", "x86"):
    rtrow([r for r in night if r["status"] == "done" and r["chip"] == chip], f"đêm/{chip}")

print("\n## A5 edge gửi / rớt")
sent = dropped = noedge = err = 0
for r in okb:
    e = (r.get("realtime") or {}).get("edge")
    if not e:
        noedge += 1; continue
    sent += e.get("sent") or 0; dropped += e.get("dropped") or 0; err += bool(e.get("error"))
print("sent", sent, "dropped", dropped, "không có edge", noedge, "lỗi edge", err)
# luồng chấm trên laptop
seen = defaultdict(lambda: {"rows": 0, "alarm": 0, "t_arr": [], "total": []})
for l in open(LIVE, encoding="utf-8"):
    try:
        d = json.loads(l)
    except ValueError:
        continue
    s = seen[d["run_id"]]
    s["rows"] += 1; s["alarm"] += bool(d.get("alarm"))
    if d.get("total_s") is not None:
        s["total"].append(d["total_s"])
batch_ids = {((r.get("realtime") or {}).get("edge") or {}).get("run_id") for r in okb}
batch_ids.discard(None)
got = batch_ids & set(seen)
print("lượt có edge", len(batch_ids), "laptop nhận được", len(got), "thiếu", len(batch_ids - set(seen)))
tot = [x for k in got for x in seen[k]["total"]]
print("thời gian chấm 1 dòng trên laptop (s) med", round(med(tot), 4), "p99", round(q(tot, .99), 4), "max", round(max(tot), 3) if tot else None)
missing = sorted(batch_ids - set(seen))
print("thiếu (mẫu):", missing[:8])

print("\n## A6 lượt hỏng / suy giảm")
for k in ("guest_damaged", "phase2_errors", "strace_nul_tail_bytes", "recovered_from_disk", "missing"):
    bad = [r for r in batch if r.get(k)]
    print(k, len(bad), Counter((r["_ph"], r["chip"]) for r in bad).most_common(5))
nosum = [r for r in okb if not r.get("realtime")]
print("không có realtime summary", len(nosum))
noconv = [r for r in okb if not r.get("convert")]
print("chưa convert", len(noconv), [(r["chip"], r["kind"], os.path.basename(r["_dir"])[:12]) for r in noconv][:10])
print("status khác done", Counter((r["_ph"], r["status"]) for r in batch if r["status"] != "done"))

print("\n## B1 / B3 pcap / strace mỗi lượt (trung vị)")
def conv_row(rs, label):
    pw = [r["convert"]["pcap"]["windows"] for r in rs if r.get("convert") and r["convert"].get("pcap")]
    pk = [r.get("pcap_packets") or 0 for r in rs]
    sc = [r["convert"]["strace"]["syscalls"] for r in rs if r.get("convert") and r["convert"].get("strace")]
    sr = [r["convert"]["sar"]["rows"] for r in rs if r.get("convert") and r["convert"].get("sar")]
    print(label, "n", len(rs), "pcap cửa sổ", med(pw), "gói", med(pk), "syscall", med(sc), "sar dòng", med(sr))
for g in ("lanh", "that"):
    for chip in ("arm", "mips", "mipsel", "x86"):
        conv_row([r for r in okb if grp(r) == g and r["chip"] == chip], f"INetSim {g}/{chip}")
        conv_row([r for r in night if r["status"] == "done" and grp(r) == g and r["chip"] == chip], f"cô lập  {g}/{chip}")

# B3: lời gọi mạng trong strace (đếm thô)
NET = re.compile(r"\b(connect|sendto|socket|bind|recvfrom)\(")
def netcount(r):
    c = Counter()
    try:
        for line in open(os.path.join(r["_dir"], "strace.log"), errors="replace"):
            m = NET.search(line)
            if m:
                c[m.group(1)] += 1
    except OSError:
        return None
    return c
print("\n## B3 lời gọi mạng mỗi lượt mẫu thật (trung vị)")
for chip in ("arm", "mips", "mipsel", "x86"):
    for lab, rs in (("INetSim", [r for r in okb if grp(r) == "that" and r["chip"] == chip]),
                    ("cô lập", [r for r in night if r["status"] == "done" and grp(r) == "that" and r["chip"] == chip])):
        cs = [c for c in (netcount(r) for r in rs) if c is not None]
        print(lab, chip, "n", len(cs), {k: med([c[k] for c in cs]) for k in ("socket", "connect", "sendto", "recvfrom", "bind")})
