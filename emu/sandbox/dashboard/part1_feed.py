"""Chạy trong Ubuntu (dashboard app.py gọi qua ssh mỗi 5 s): tiến độ + chất lượng các lượt từ lúc phiên tmux sbxrun
bắt đầu. In 1 dòng JSON. Chỉ đọc run.json mới hơn mốc (find -newermt), nhẹ."""
import glob, json, os, re, subprocess, sys
from collections import Counter

V = os.path.expanduser("~/sandbox_var")
try:
    t0 = int(subprocess.run(["tmux", "display", "-p", "-t", "sbxrun", "#{session_created}"], capture_output=True,
                            text=True, timeout=5).stdout.strip() or 0)
except (OSError, ValueError, subprocess.SubprocessError):
    t0 = 0
if not t0:                                  # không có lượt chạy: lấy 30 phút gần nhất để vẫn thấy kết quả vừa xong
    import time
    t0 = int(time.time()) - 1800
runs = []
since = __import__("datetime").datetime.fromtimestamp(t0).isoformat()
for f in glob.glob(f"{V}/runs/*/*/run.json"):
    try:
        if os.path.getmtime(f) < t0:          # lọc nhanh; convert ghi lại run.json cũ nên còn xét started bên dưới
            continue
        r = json.load(open(f))
    except (OSError, ValueError):
        continue
    if not r.get("started") or r["started"][:19] < since[:19] or r.get("kind") != "sample":
        continue
    runs.append(r)
runs.sort(key=lambda r: r.get("finished") or "")
by = Counter((r["chip"], r["kind"], r["status"]) for r in runs)
# tổng dự kiến: các dòng "Chạy N mẫu" của sandbox từ lúc phiên bắt đầu
plan = 0
log = f"{V}/logs/sandbox_" + __import__("datetime").datetime.fromtimestamp(t0).strftime("%Y%m%d") + ".log"
try:
    seg = []
    for line in open(log, errors="replace"):
        m = re.match(r"(\d\d:\d\d:\d\d) Chạy (\d+) mẫu", line)
        if m:
            seg.append(int(m.group(2)))
    plan = seg[-1] if seg else 0
except OSError:
    pass


def q(r):
    bad = []
    if r.get("status") != "done":
        bad.append(r.get("status") or "?")
    if r.get("missing"):
        bad.append("thiếu " + ",".join(r["missing"]))
    if r.get("strace_nul_tail_bytes"):
        bad.append("mất đuôi strace")
    if r.get("guest_damaged"):
        bad.append("hỏng máy IoT")
    return bad


recent = [{"chip": r["chip"], "slot": r.get("slot"), "sha": r["sha256"][:12], "kind": r["kind"], "net": ("im lặng" if (r.get("fake_net") or {}).get("silent") else "INetSim") if r.get("fake_net") else "cô lập",
           "rt": bool(r.get("realtime")), "s": r.get("seconds"), "pkts": r.get("pcap_packets"), "fin": (r.get("finished") or "")[11:19],
           "bad": q(r)} for r in runs[-12:]]
print(json.dumps({"since": t0, "n": len(runs), "ok": sum(1 for r in runs if not q(r)), "plan_last": plan,
                  "by": [[c, k, s, n] for (c, k, s), n in sorted(by.items())], "recent": recent[::-1]}, ensure_ascii=False))
