"""Xuất features + run.json của các lần chạy đã chọn ra outputs/results/sandbox/<ngày>/ cho pipeline mô hình (Tâm).
python -I -X utf8 export_for_tam.py <thư mục kéo về (index.jsonl + runs/)> <file lần chạy> <thư mục ra> "chip|nhãn=tên" ...

Mỗi lần chạy (chip | nhãn như trong file lần chạy, = tên thư mục ASCII) → <ra>/runs/<tên>/<chip>/{strace,sar,pcap}.parquet:
cùng bố cục dataset/<chip>/, mỗi hash 1 lượt (mới nhất trong khung giờ), kèm {strace,sar,pcap}_time.parquet (giờ từng
dòng) nếu mọi lượt đã có. Xuất lại 1 thư mục thì thay dòng cũ trong runs.csv. Chỉ để đánh giá ngoài (D16): không trỏ
DATASET_ROOT vào đây. Danh sách → <ra>/runs.csv; run.json lấy riêng từ Ubuntu theo cột `run` vào
<ra>/run_json/<chip>/<luot>.json TRƯỚC khi chạy: mỗi lần chạy điền lại cột chất lượng của MỌI dòng từ run.json (thiếu
file thì để trống).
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
    d = os.path.join(OUT, "runs", name, chip)
    os.makedirs(d, exist_ok=True)
    for tab in ("strace", "sar", "pcap"):
        fs = [p for p in (os.path.join(SRC, "runs", chip, r["run"], "features", tab + ".parquet") for r in sel.values())
              if os.path.isfile(p)]
        if fs:
            pq.write_table(pa.concat_tables([pq.read_table(p) for p in fs], promote_options="default"),
                           os.path.join(d, tab + ".parquet"))
        # <bảng>_time.parquet (giây kể từ lúc chạy mẫu, từng dòng, convert/runs.py write_times): chỉ khi mọi lượt có
        gs = [p[:-len(".parquet")] + "_time.parquet" for p in fs]
        g_out = os.path.join(d, tab + "_time.parquet")
        if fs and all(os.path.isfile(g) for g in gs):
            pq.write_table(pa.concat_tables([pq.read_table(g) for g in gs]), g_out)
        elif os.path.isfile(g_out):
            os.remove(g_out)
    for h, r in sel.items():
        rows.append({"folder": name, "chip": chip, "label": lab, "note": note, "hash": h, "run": r["run"],
                     "started": r["started"], "subset": r.get("subset"), "qemu": r.get("qemu")})
    print(name, len(sel), "hash")


def flags(chip, luot):
    """Cờ chất lượng của 1 lượt từ run.json (trống nếu chưa có file)."""
    p = os.path.join(OUT, "run_json", chip, luot + ".json")
    if not os.path.isfile(p):
        return {}
    r = json.load(open(p, encoding="utf8"))
    cv = r.get("convert") or {}
    return {"status": r.get("status"), "guest_damaged": int(bool(r.get("guest_damaged"))),
            "recovered_from_disk": int(bool(r.get("recovered_from_disk"))), "strace_cut_byte": r.get("strace_nul_tail_bytes") or 0,
            "sar_error": (cv.get("sar") or {}).get("error") or "", "strace_windows": (cv.get("strace") or {}).get("windows"),
            "sar_rows": (cv.get("sar") or {}).get("rows"), "pcap_windows": (cv.get("pcap") or {}).get("windows"),
            "quality": ";".join(cv.get("quality") or []), "t_exec_host": r.get("t_exec_host")}


FLAGS = ["status", "guest_damaged", "recovered_from_disk", "strace_cut_byte", "sar_error", "strace_windows", "sar_rows", "pcap_windows",
         "quality", "t_exec_host"]
p = os.path.join(OUT, "runs.csv")
old = list(csv.DictReader(open(p, encoding="utf8"))) if os.path.exists(p) else []
redo = {r["folder"] for r in rows}
old = [r for r in old if r["folder"] not in redo]       # xuất lại 1 thư mục → thay dòng cũ, không nhân đôi
base = [c for c in (old or rows)[0] if c not in FLAGS]
with open(p, "w", newline="", encoding="utf8") as f:
    w = csv.DictWriter(f, fieldnames=base + FLAGS, lineterminator="\n")   # mặc định \r\n
    w.writeheader()
    for r in old + rows:
        w.writerow({**{c: r[c] for c in base}, **dict.fromkeys(FLAGS, ""), **flags(r["chip"], r["run"])})
