"""Xuất features + run.json của các lần chạy đã chọn ra outputs/results/sandbox/<ngày>/ cho pipeline mô hình (Tâm).
python -I -X utf8 xuat_cho_tam.py <thư mục kéo về (index.jsonl + runs/)> <file lần chạy> <thư mục ra> "chip|nhãn=tên" ...

Mỗi lần chạy (chip | nhãn như trong file lần chạy, = tên thư mục ASCII) → <ra>/lan/<tên>/<chip>/{strace,sar,pcap}.parquet:
cùng bố cục dataset/<chip>/ (trỏ DATASET_ROOT vào <ra>/lan/<tên>), mỗi hash 1 lượt (mới nhất trong khung giờ).
Danh sách → <ra>/lan_chay.csv; run.json lấy riêng từ Ubuntu theo cột `luot` (xem README của gói).
"""
import csv
import json
import os
import sys

import pyarrow as pa
import pyarrow.parquet as pq

SRC, RUNS, OUT = sys.argv[1:4]
WANT = dict(a.split("=", 1) for a in sys.argv[4:])
idx = [json.loads(l) for l in open(os.path.join(SRC, "index.jsonl"), encoding="utf8")]
runs = [[x.strip() for x in l.split("|")] for l in open(RUNS, encoding="utf8") if l.strip() and not l.startswith("#")]
rows = []
for chip, lab, a, b, note in runs:
    if f"{chip}|{lab}" not in WANT:
        continue
    sel = {}
    for r in sorted(idx, key=lambda r: r["started"]):
        if r["chip"] == chip and r.get("has_features") and a <= r["started"][:16] < b:
            sel[r["sha"]] = r
    if not sel:
        continue
    name = WANT[f"{chip}|{lab}"]
    d = os.path.join(OUT, "lan", name, chip)
    os.makedirs(d, exist_ok=True)
    for tab in ("strace", "sar", "pcap"):
        parts = [pq.read_table(p) for p in (os.path.join(SRC, "runs", chip, r["run"], "features", tab + ".parquet")
                                            for r in sel.values()) if os.path.isfile(p)]
        if parts:
            pq.write_table(pa.concat_tables(parts, promote_options="default"), os.path.join(d, tab + ".parquet"))
    for h, r in sel.items():
        rows.append({"thu_muc": name, "chip": chip, "nhan": lab, "ghi_chu": note, "hash": h, "luot": r["run"],
                     "bat_dau": r["started"], "tap_convert": r.get("subset"), "qemu": r.get("qemu")})
    print(name, len(sel), "hash")
with open(os.path.join(OUT, "lan_chay.csv"), "a" if os.path.exists(os.path.join(OUT, "lan_chay.csv")) else "w",
          newline="", encoding="utf8") as f:
    w = csv.DictWriter(f, fieldnames=list(rows[0]), lineterminator="\n")   # mặc định \r\n
    if f.tell() == 0:
        w.writeheader()
    w.writerows(rows)
