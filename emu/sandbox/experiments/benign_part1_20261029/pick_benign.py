"""Chọn lành tính cho lượt Phần I: mỗi chip 1 chương trình claude-haiku-5-5 / tác vụ (10 tác vụ của benign/prompt.md,
tác vụ = số thứ tự % 10), ưu tiên chương trình đã chạy ở cả 2 lượt cũ (cô lập + INetSim, 24–26/10) để ghép cặp theo
hash; x86 lượt INetSim gần như không có → lấy chương trình đã chạy cô lập. Trong tác vụ lấy số thứ tự nhỏ nhất → lặp lại được.
python -I -X utf8 pick_benign.py manifest_20261029.tsv > benign40.txt
"""
import collections
import csv
import glob
import sys

import pandas as pd

sys.stdout.reconfigure(newline="\n")
OLD = "../../../../outputs/results/sandbox/20261027/benign"
MODEL = "claude-haiku-5-5"
old = collections.defaultdict(set)                 # sha → {"iso", "inetsim"}
for p in glob.glob(f"{OLD}/model-{MODEL}*/*/strace.parquet"):
    cond = "inetsim" if "+inetsim" in p.replace("\\", "/") else "iso"
    for h in pd.read_parquet(p, columns=["Hash"])["Hash"].unique():
        old[h].add(cond)

best = {}                                          # (chip, tác vụ) → (hạng, số thứ tự, dòng)
for r in csv.DictReader(open(sys.argv[1]), delimiter="\t"):
    if r["model"] != MODEL or r["sha256"] not in old:
        continue
    k = int(r["name"].rsplit("_", 1)[1])
    rank = 0 if len(old[r["sha256"]]) == 2 else 1  # 0 = có cả cô lập lẫn INetSim
    key = (r["chip"], k % 10)
    cand = (rank, k, f"{r['chip']} {r['sha256']}  # {MODEL}/{r['name']} tác vụ {k % 10} {'+'.join(sorted(old[r['sha256']]))}")
    best[key] = min(best.get(key, cand), cand)
print(f"# 1 chương trình {MODEL} / tác vụ / chip (pick_benign.py); cuối dòng: lượt cũ cùng hash (iso = cô lập)")
for key in sorted(best):
    print(best[key][2])
