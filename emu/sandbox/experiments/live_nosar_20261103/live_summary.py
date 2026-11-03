"""Tóm tắt lượt chạy sống: từ live_<giờ>.jsonl của live.py (mọi lần chấm, có trường alarm) ra bảng chip × loại lần chạy:
số lần chạy có báo động theo luật (strace / pcap / any), giờ báo động đầu tiên của any (giờ Ubuntu, tính từ lúc gửi lệnh
chạy mẫu), tỉ lệ báo ≤ 10 s. Mã độc tách Mirai / họ khác theo outputs/results/hash_list.csv. Kèm cột phát lại 29/10 của Tâm
(sandbox_live_20261029_runs.csv, cùng hash, phiên 29/10 cấu hình D17, giờ ghi lại) để so.
python -I -X utf8 live_summary.py <live_<giờ>.jsonl> > live_summary.md"""
import csv
import json
import os
import statistics
import sys

sys.stdout.reconfigure(newline="\n")
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", "..", ".."))
fam = {r["Hash"]: r["MalwareFamily"] for r in csv.DictReader(open(os.path.join(ROOT, "outputs", "results", "hash_list.csv")))}
RULES = ("strace", "pcap", "any")

first, meta = {}, {}
for line in open(sys.argv[1], encoding="utf8"):
    j = json.loads(line)
    kind = "benign" if j["kind"] == "benign" else ("malware" if fam.get(j["sha256"]) == "Mirai" else "malware_other")
    meta[j["run_id"]] = (j["chip"], kind)
    for rule in j.get("alarm") or []:
        k = (j["run_id"], rule)
        first[k] = min(first.get(k, j["t_s"]), j["t_s"])

old = {}
for r in csv.DictReader(open(os.path.join(ROOT, "outputs", "results", "realtime", "sandbox_live_20261029_runs.csv"))):
    o = old.setdefault((r["chip"].lower(), r["kind"]), [0, 0])
    o[0] += 1
    o[1] += r["alarm_any"] == "True"


def row(chip, kind, ids):
    t = sorted(first[(i, "any")] for i in ids if (i, "any") in first)
    n = len(ids)
    cnt = " / ".join(str(sum((i, r) in first for i in ids)) for r in RULES)
    med = f"{statistics.median(t):.1f}" if t else "—"
    by10 = f"{sum(x <= 10 for x in t)}/{n}"
    o = old.get((chip, kind)) if chip != "tổng" else [sum(v[0] for (c, k), v in old.items() if k == kind),
                                                        sum(v[1] for (c, k), v in old.items() if k == kind)]
    return f"| {chip} | {kind} | {n} | {cnt} | {med} | {by10} | {f'{o[1]}/{o[0]}' if o else '—'} |"


print("| Chip | Loại | Lần chạy | Có báo động strace / pcap / any | any: giây báo đầu, trung vị | any ≤ 10 s | Phát lại 29/10 any |")
print("|---|---|---|---|---|---|---|")
for kind in ("benign", "malware", "malware_other"):
    for chip in ("arm", "mips", "mipsel", "x86"):
        ids = [i for i, m in meta.items() if m == (chip, kind)]
        if ids:
            print(row(chip, kind, ids))
    print(row("tổng", kind, [i for i, m in meta.items() if m[1] == kind]))
