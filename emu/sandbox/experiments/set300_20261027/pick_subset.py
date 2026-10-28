"""Bộ con N hash / chip của hashes300.txt, giữ đúng tỉ lệ họ (chia theo dư lớn nhất), trong họ lấy sha256 nhỏ nhất
(như pick300.py) → lặp lại được, chỉ đọc hashes300.txt.
python -I -X utf8 pick_subset.py hashes300.txt 40 > hashes160.txt
"""
import sys
from collections import defaultdict

sys.stdout.reconfigure(newline="\n")
src, n = sys.argv[1], int(sys.argv[2])
by = defaultdict(lambda: defaultdict(list))   # chip → họ → [sha]
for line in open(src, encoding="utf8"):
    if line.strip() and not line.startswith("#"):
        chip, sha, fam = line.split()[0], line.split()[1], line.split("#", 1)[1].strip()
        by[chip][fam].append(sha)
print(f"# Bộ con {n} hash / chip của {src} (pick_subset.py): tỉ lệ họ như bộ 300, trong họ lấy sha256 nhỏ nhất")
for chip, fams in by.items():
    tot = sum(map(len, fams.values()))
    want = {f: n * len(v) / tot for f, v in fams.items()}
    k = {f: int(w) for f, w in want.items()}
    for f in sorted(want, key=lambda f: (k[f] - want[f], f))[: n - sum(k.values())]:
        k[f] += 1
    for f, v in fams.items():
        for sha in sorted(v)[: k[f]]:
            print(f"{chip} {sha}  # {f}")
