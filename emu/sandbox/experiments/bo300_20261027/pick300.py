"""Bộ 300 hash phân tầng cho lượt chỉnh số máy / xác nhận (Phần I, chỉ mẫu thật): mỗi chip N mẫu theo TỈ LỆ HỌ của
dataset trên đúng chip (bỏ Unknown / Benign), mỗi họ có mẫu thì ít nhất MIN_FAM; chỉ lấy hash dataset có đủ 3 nguồn
(sar / pcap / strace) để so từng hash; trong họ chọn ổn định theo sha256. Chạy trong Ubuntu (đọc samples/queue + done).
  python3 pick300.py ~/Squad_3_IOC/outputs/results/hash_list.csv > hashes300.txt
Dòng ra: <chip> <sha256>  # <họ>   (định dạng --only, như hashes10.txt)"""
import csv
import os
import sys
from collections import Counter, defaultdict

V = os.path.expanduser("~/sandbox_var")
CHIPS = {"arm": "ARM", "mips": "MIPS", "mipsel": "MIPSEL", "x86": "x86"}
# MIN_FAM 0: đúng tỉ lệ họ của dataset (quy chuẩn "tỉ lệ nhóm quan trọng hơn số lượng"); bản 27/10 trưa dùng 2 → Mirai
# 89–93 % thay vì 96 % (hashes300_san2.txt). Họ < ~0,7 % có thể không có mẫu nào.
N, MIN_FAM = 75, 0
rows = list(csv.DictReader(open(sys.argv[1])))
info = {r["Hash"].lower(): r for r in rows}
print(f"# Bộ 300 hash (27/10): {N} mẫu thật / chip theo tỉ lệ họ dataset, mỗi họ ≥ {MIN_FAM}, dataset đủ 3 nguồn (pick300.py)")
for chip, arch in CHIPS.items():
    have = set()
    for d in ("queue", "done"):
        p = os.path.join(V, "samples", d, chip)
        if os.path.isdir(p):
            have |= {h.lower() for h in os.listdir(p)}
    pool = defaultdict(list)
    for h in sorted(have):
        r = info.get(h)
        if r and r["MalwareFamily"] not in ("Unknown", "Benign") and \
                (r.get("in_sar"), r.get("in_pcap"), r.get("in_strace")) == ("1", "1", "1"):
            pool[r["MalwareFamily"]].append(h)
    ds = Counter(r["MalwareFamily"] for r in rows
                 if r["Arch"].upper() == arch.upper() and r["MalwareFamily"] not in ("Unknown", "Benign"))
    fams = [f for f in ds if pool.get(f)]
    tot = sum(ds[f] for f in fams)
    alloc = {f: min(len(pool[f]), MIN_FAM) for f in fams}
    left = N - sum(alloc.values())
    want = {f: ds[f] / tot * N for f in fams}
    while left > 0:                                    # phần còn lại theo tỉ lệ dataset (dư lớn nhất)
        f = max((f for f in fams if alloc[f] < len(pool[f])), key=lambda f: want[f] - alloc[f], default=None)
        if f is None:
            break
        alloc[f] += 1
        left -= 1
    for f in sorted(alloc, key=lambda f: -alloc[f]):
        for h in pool[f][:alloc[f]]:
            print(f"{chip} {h}  # {f}")
    sys.stderr.write(f"{chip}: {sum(alloc.values())} — " + ", ".join(
        f"{f} {alloc[f]} ({100 * alloc[f] / max(sum(alloc.values()), 1):.0f} % / dataset {100 * ds[f] / tot:.0f} %)"
        for f in sorted(alloc, key=lambda f: -alloc[f])) + "\n")
