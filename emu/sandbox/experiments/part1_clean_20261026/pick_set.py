"""Chọn bộ cố định cho Phần I (chạy trong Ubuntu): mỗi chip 45 mẫu thật + 45 lành tính, chạy y nguyên ở 2 điều kiện mạng.
  python3 pick_set.py <hash_list.csv> > part1_set.txt      (dòng: <chip> <kind> <họ/nguồn> <sha256>)

Mẫu thật: lấy trong mẫu có sẵn ở Ubuntu (samples/queue + samples/done), theo TỈ LỆ HỌ của dataset trên đúng chip đó
(bỏ Unknown, Benign), mỗi họ có mẫu thì ít nhất MIN_FAM; ưu tiên hash dataset gốc có đủ 3 nguồn (in_sar / in_pcap /
in_strace = 1) để sau này so được từng hash với dòng dataset. Trong mỗi họ chọn ổn định theo sha256.
Lành tính: mọi bài viết tay / prompted / GPT trước, phần còn lại lấy Claude Haiku theo thứ tự tên (ổn định)."""
import csv, os, sys
from collections import Counter, defaultdict

V = os.path.expanduser("~/sandbox_var")
CHIPS = {"arm": "ARM", "mips": "MIPS", "mipsel": "MIPSEL", "x86": "x86"}
N, MIN_FAM = 45, 2
rows = list(csv.DictReader(open(sys.argv[1])))
info = {r["Hash"].lower(): r for r in rows}

for chip, arch in CHIPS.items():
    have = set()
    for d in ("queue", "done"):
        p = os.path.join(V, "samples", d, chip)
        if os.path.isdir(p):
            have |= {h.lower() for h in os.listdir(p)}
    pool = defaultdict(list)
    for h in sorted(have):
        r = info.get(h)
        if r and r["MalwareFamily"] not in ("Unknown", "Benign"):
            full = (r.get("in_sar"), r.get("in_pcap"), r.get("in_strace")) == ("1", "1", "1")
            pool[r["MalwareFamily"]].append((not full, h))     # đủ 3 nguồn trước
    for f in pool:
        pool[f].sort()
    ds = Counter(r["MalwareFamily"] for r in rows if r["Arch"].upper() == arch.upper() and r["MalwareFamily"] not in ("Unknown", "Benign"))
    fams = [f for f in ds if pool.get(f)]
    tot = sum(ds[f] for f in fams)
    alloc = {f: min(len(pool[f]), MIN_FAM) for f in fams}              # sàn mỗi họ
    left = N - sum(alloc.values())
    want = {f: ds[f] / tot * N for f in fams}                          # phần còn lại theo tỉ lệ dataset (dư lớn nhất)
    while left > 0:
        f = max((f for f in fams if alloc[f] < len(pool[f])), key=lambda f: want[f] - alloc[f], default=None)
        if f is None:
            break
        alloc[f] += 1; left -= 1
    for f in sorted(alloc, key=lambda f: -alloc[f]):
        for _, h in pool[f][:alloc[f]]:
            print(chip, "sample", f, h)
    sys.stderr.write(f"{chip}: thật " + ", ".join(f"{f} {alloc[f]} (dataset {100 * ds[f] / tot:.1f} %)" for f in sorted(alloc, key=lambda f: -alloc[f])) + "\n")

    ben = []
    for line in open(os.path.join(V, "benign", "build", "manifest.tsv")):
        p = line.rstrip("\n").split("\t")
        if len(p) >= 6 and p[1] == chip:
            ben.append(p)
    ben.sort(key=lambda p: (p[5] == "claude-haiku-5-5", p[0]))
    for p in ben[:N]:
        print(chip, "benign", p[5], p[2])
    sys.stderr.write(f"{chip}: lành " + ", ".join(f"{k} {v}" for k, v in Counter(p[5] for p in ben[:N]).items()) + "\n")
