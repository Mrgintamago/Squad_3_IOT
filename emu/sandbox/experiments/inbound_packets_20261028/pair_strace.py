"""Chạy trên Ubuntu, chỉ đọc: so strace.log cùng hash giữa 2 lượt (dòng "<chip> <lượt cũ> <lượt mới>" mỗi dòng) — tỉ lệ
số dòng / số sendto mới ÷ cũ.   python3 -I pair_strace.py <file cặp>"""
import os, re, statistics, sys, collections
R = os.path.expanduser("~/sandbox_var/runs")
def m(chip, run):
    n = s = 0
    with open(f"{R}/{chip}/{run}/strace.log", errors="replace") as f:
        for line in f:
            n += 1
            s += " sendto(" in line
    return n, s
by = collections.defaultdict(list)
for line in open(sys.argv[1]):
    chip, old, new = line.split()
    (n0, s0), (n1, s1) = m(chip, old), m(chip, new)
    by[chip].append((n1 / max(n0, 1), s1 / max(s0, 1) if s0 else None, n0, n1))
for chip, v in by.items():
    r = sorted(x[0] for x in v)
    sr = sorted(x[1] for x in v if x[1] is not None)
    print(chip, len(v), "dòng strace mới/cũ trung vị", round(statistics.median(r), 2), "p25", round(r[len(r)//4], 2),
          "| sendto trung vị", round(statistics.median(sr), 2), "| tổng dòng cũ/mới", sum(x[2] for x in v), sum(x[3] for x in v))
