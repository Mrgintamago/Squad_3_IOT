"""Số lần chạy báo động theo nhóm (luật 'any' gần đúng: π nhỏ nhất mọi nguồn / tầm <= α_any của bundle; khớp E11 của
Tâm 39/40 và 5/40 ở đợt 29/10): python -I -X utf8 alarm.py <x_out.parquet> <bundle_mirai.pkl> [mẫu tên nhóm]"""
import os
import pickle
import sys

import duckdb

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", "..", ".."))
sys.path[:0] = [os.path.join(ROOT, "src"), os.path.join(ROOT, "src", "realtime")]   # bundle cần module của Tâm
sys.stdout.reconfigure(newline="\n")

OUT, BUNDLE = sys.argv[1:3]
LIKE = sys.argv[3] if len(sys.argv) > 3 else "%benign%"
a = pickle.load(open(BUNDLE, "rb"))["alpha_by_tm"]["U"]["any"]
print(f"α_any = {a:.5f}")
print()
print("| Nhóm | Chip | n | Báo động | Logit TB |")
print("|---|---|---|---|---|")
for r in duckdb.sql(f"""SELECT "group", chip, count(*), sum((mp <= {a})::int), avg(ml) FROM (
        SELECT "group", chip, hash, min(pi) mp, max(logit) ml FROM read_parquet('{OUT}')
        WHERE task='mirai' AND "group" LIKE '{LIKE}' GROUP BY ALL) GROUP BY ALL ORDER BY 1, 2""").fetchall():
    print(f"| {r[0]} | {r[1]} | {r[2]} | {r[3]}/{r[2]} | {r[4]:+.2f} |")
