"""Audit mọi lượt chạy trong 1 ngày (chạy TRONG Ubuntu, chỉ đọc run.json):
    nice -n 19 python3 - <SBX_VAR> 2026-10-27 < audit_day.py > audit_raw.md
Đợt = (loại, chip, cấu hình: QEMU, tshark, mạng + thông số responder của chip, số máy) + phiên (2 lượt cách nhau > 30 phút
là đợt mới). Mỗi đợt: số lượt, trạng thái, lỗi thu (thiếu log, hỏng máy IoT, mất đuôi strace), cờ chất lượng của convert,
steal máy chủ, tập convert, có ghi bản code (code_sync) không. Cuối: các lượt có vấn đề, liệt kê từng cái."""
import collections
import datetime
import glob
import json
import os
import sys

VAR, DAY = sys.argv[1], sys.argv[2]
GAP = datetime.timedelta(minutes=30)
runs = []
for f in glob.glob(os.path.join(VAR, "runs", "*", "*", "run.json")):
    try:
        r = json.load(open(f))
    except (OSError, ValueError):
        continue
    if not (r.get("started") or "").startswith(DAY):
        continue
    r["_dir"] = os.path.relpath(os.path.dirname(f), VAR)
    runs.append(r)


def cfg(r):
    p = r.get("provenance") or {}
    fn = r.get("fake_net") or {}
    net = ("im lặng" if fn.get("silent") else "INetSim") if fn else "cô lập"
    resp = ((fn.get("redirect") or {}).get("responder") or {}).get(r.get("chip"))
    slots = len(((r.get("dispatch") or {}).get("slots") or {}).get(r.get("chip")) or [])
    q = " ".join(p.get("qemu") or [])
    t = " ".join(p.get("tshark") or [])
    return (r.get("kind"), r.get("chip"), q[22:27] if "version" in q else "?", t.split()[2] if len(t.split()) > 2 else "?",
            net + (f" + responder [{resp}]" if resp else ""), slots, bool(r.get("realtime")))


def problems(r):
    bad = []
    if r.get("status") != "done":
        bad.append(f"status {r.get('status')}")
    if r.get("missing"):
        bad.append("thiếu " + ",".join(r["missing"]))
    if r.get("guest_damaged"):
        bad.append("hỏng máy IoT")
    if r.get("strace_nul_tail_bytes"):
        bad.append("mất đuôi strace")
    c = r.get("convert") or {}
    if r.get("kind") == "sample" and r.get("status") == "done":
        if not c:
            bad.append("chưa convert")
        elif c.get("skipped"):
            bad.append("convert bỏ: " + str(c["skipped"])[:60])
        elif (c.get("sar") or {}).get("error"):
            bad.append("sar hỏng")
        elif not os.path.isfile(os.path.join(VAR, r["_dir"], "features", "sar.parquet")):
            bad.append("thiếu sar.parquet")
    st = (r.get("host_during") or {}).get("steal_pct")
    if st and st > 5:
        bad.append(f"steal {st}")
    return bad + [f"cờ {q}" for q in (c.get("quality") or [])]


groups = collections.OrderedDict()
last = {}
for r in sorted(runs, key=lambda r: r["started"]):
    k = cfg(r)
    t = datetime.datetime.fromisoformat(r["started"][:19])
    if k not in last or t - last[k][1] > GAP:
        last[k] = (len(groups), t)
        groups[(len(groups), k)] = []
    last[k] = (last[k][0], t)
    groups[(last[k][0], k)].append(r)

print(f"# Audit lượt chạy ngày {DAY}\n")
print(f"{len(runs)} lượt ({sum(r.get('kind') == 'sample' for r in runs)} mẫu thật, "
      f"{sum(r.get('kind') == 'selftest' for r in runs)} selftest).\n")
print("| # | Giờ | Loại | Chip | Máy | QEMU | tshark | Mạng | rt | Lượt | Đạt sạch | Tập convert | code_sync |")
print("|---|---|---|---|---|---|---|---|---|---|---|---|---|")
issues = []
for (i, (kind, chip, q, t, net, slots, rt)), rs in groups.items():
    a, b = rs[0]["started"][11:16], rs[-1]["finished"][11:16] if rs[-1].get("finished") else "?"
    ok = sum(1 for r in rs if not problems(r))
    subs = sorted({(r.get("convert") or {}).get("subset") or "–" for r in rs})
    cs = sum(1 for r in rs if (r.get("provenance") or {}).get("code_sync"))
    print(f"| {i + 1} | {a}–{b} | {kind} | {chip} | {slots} | {q} | {t} | {net} | {'có' if rt else ''} | {len(rs)} | {ok} | "
          f"{', '.join(subs)} | {cs}/{len(rs)} |")
    issues += [(i + 1, r["_dir"], problems(r)) for r in rs if problems(r)]
print(f"\n## Lượt có vấn đề ({len(issues)})\n")
for i, d, p in issues:
    print(f"- đợt {i}: `{d}` — {'; '.join(p)}")
