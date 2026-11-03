"""Thời gian boot máy khách (bắt đầu lượt → chạy mẫu) theo giờ, trung vị: kiểm máy chủ có rảnh không trước khi so lượt.
Lượt máy chủ rảnh: boot x86 38–41 s. Chạy trên Ubuntu:
    ssh <ubuntu> 'python3 - ~/sandbox_var x86 2026103' < boot_time.py
"""
import collections
import datetime
import glob
import json
import sys

var, chip, day = sys.argv[1:4]
by = collections.defaultdict(list)
for f in glob.glob(f"{var}/runs/{chip}/*_{day}*/run.json"):
    j = json.load(open(f))
    if j.get("status") == "done" and j.get("t_exec_host"):
        t0 = datetime.datetime.fromisoformat(j["started"]).timestamp()
        by[j["started"][:13]].append((j["t_exec_host"] - t0, j["seconds"], j.get("pcap_packets", 0)))
print("| giờ | lượt | boot (s) | cả lượt (s) | gói pcap |")
print("|---|---|---|---|---|")
for k in sorted(by):
    v = by[k]
    med = lambda i: sorted(x[i] for x in v)[len(v) // 2]
    print(f"| {k} | {len(v)} | {med(0):.0f} | {med(1)} | {med(2)} |")
