"""Bộ 400 (07/12, chép từ set300_20261027/pick300.py; thêm --n, --exclude để không trùng bộ 300). Bộ 300 hash phân tầng cho lượt chỉnh số máy / xác nhận (Phần I, chỉ mẫu thật): mỗi chip N mẫu theo TỈ LỆ của dataset
trên đúng chip theo (họ, chết / sống) — bỏ Unknown / Benign; "chết" = dataset có ≤ 2 cửa sổ pcap hoặc ≤ 20 cửa sổ strace
(như eval300.py; ARM 42 % hash dataset). Chỉ lấy mẫu có trên Ubuntu, dataset đủ 3 nguồn (so từng hash), KHÔNG thuộc phần
test của mô hình (test chỉ mở 1 lần — sandbox không được nhìn lại test); trong nhóm chọn ổn định theo sha256.
Chạy trên laptop (cần dataset); danh sách mẫu trên Ubuntu lấy qua ssh (README).
  python -I -X utf8 pick300.py <hash_list.csv> on_ubuntu.txt <split_offline.json> <dataset> > hashes300.txt
  ... --test 15 > hashes300_sealed_test.txt   CHỈ hash test, 15 / chip, cùng cách phân tầng: chạy để riêng làm tập test kín
  cho E9 huấn luyện lại — không phân tích, không chấm, không gửi kết quả (D16; convert tự đưa vào tập `+sealed`).
Dòng ra: <chip> <sha256>  # <họ>[ chết]   (định dạng --only, như hashes10.txt)"""
import csv
import json
import sys
from collections import Counter, defaultdict

import pyarrow.parquet as pq

sys.stdout.reconfigure(newline="\n")   # Windows: print ra file mặc định CRLF → luôn LF (gửi sang Ubuntu / git)

HL, HAVE, SPLIT, DS = sys.argv[1:5]
TEST = "--test" in sys.argv
CHIPS = {"arm": "ARM", "mips": "MIPS", "mipsel": "MIPSEL", "x86": "x86"}
N = int(sys.argv[sys.argv.index("--test") + 1]) if TEST else int(sys.argv[sys.argv.index("--n") + 1]) if "--n" in sys.argv else 75
EXCL = {l.split()[1].lower() for l in open(sys.argv[sys.argv.index("--exclude") + 1], encoding="utf8")
        if l.strip() and not l.startswith("#")} if "--exclude" in sys.argv else set()
rows = [r for r in csv.DictReader(open(HL, encoding="utf8")) if r["MalwareFamily"] not in ("Unknown", "Benign")]
test = {h.lower() for h in json.load(open(SPLIT, encoding="utf8"))["test"]}
have = defaultdict(set)
for line in open(HAVE, encoding="utf8"):
    if line.strip():
        c, h = line.split()
        have[c].add(h.lower())
print(f"# Bộ {4 * N} hash: {N} mẫu thật / chip theo tỉ lệ (họ, chết / sống) của dataset, dataset đủ 3 nguồn, "
      + ("CHỈ hash test (tập test kín: không phân tích, D16)" if TEST else f"bỏ {len(test)} hash test")
      + " của split_offline.json" + (f", bỏ {len(EXCL)} hash đã chạy" if EXCL else "") + " (pick.py)")


def windows(chip, table):
    return Counter(h.lower() for h in pq.read_table(f"{DS}/{chip}/{table}.parquet", columns=["Hash"])["Hash"].to_pylist())


for chip, arch in CHIPS.items():
    st, pc = windows(chip, "strace"), windows(chip, "pcap")
    ds = [r for r in rows if r["Arch"].upper() == arch.upper()]
    key = {r["Hash"].lower(): (r["MalwareFamily"], pc[r["Hash"].lower()] <= 2 or st[r["Hash"].lower()] <= 20) for r in ds}
    pool = defaultdict(list)
    for r in ds:
        h = r["Hash"].lower()
        if h in have[chip] and h not in EXCL and (h in test) == TEST and (r["in_sar"], r["in_pcap"], r["in_strace"]) == ("1", "1", "1"):
            pool[key[h]].append(h)
    cnt = Counter(key.values())
    groups = [g for g in cnt if pool.get(g)]
    tot = sum(cnt[g] for g in groups)
    want = {g: cnt[g] / tot * N for g in groups}
    alloc = {g: 0 for g in groups}
    for _ in range(N):                                 # chia theo dư lớn nhất, không vượt số mẫu có
        g = max((g for g in groups if alloc[g] < len(pool[g])), key=lambda g: want[g] - alloc[g], default=None)
        if g is None:
            break
        alloc[g] += 1
    for g in sorted(alloc, key=lambda g: (-alloc[g], g)):
        for h in sorted(pool[g])[:alloc[g]]:
            print(f"{chip} {h}  # {g[0]}{' chết' if g[1] else ''}")
    fam = Counter()
    for g, n in alloc.items():
        fam[g[0]] += n
    sys.stderr.write(f"{chip}: {sum(alloc.values())} — " + ", ".join(f"{f} {n}" for f, n in fam.most_common())
                     + f"; chết {sum(n for g, n in alloc.items() if g[1])} (dataset "
                     f"{100 * sum(n for g, n in cnt.items() if g[1]) / sum(cnt.values()):.0f} %)\n")
