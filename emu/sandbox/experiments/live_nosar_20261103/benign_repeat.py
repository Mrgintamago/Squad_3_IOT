"""Lành tính báo nhầm (any) theo hash: phát lại 29/10 của Tâm (D17) so với sống 3/11 (D18), cùng 40 hash (E13 phần B).
Chạy từ gốc repo: python -I -X utf8 emu/sandbox/experiments/live_nosar_20261103/benign_repeat.py"""
import csv, json, sys
old = {}
for r in csv.DictReader(open("outputs/results/realtime/sandbox_live_20261029_runs.csv")):
    if r["kind"] == "benign":
        old[r["run_id"].split("/")[1][:8]] = (r["chip"], r["alarm_any"] == "True")
new = {}
for line in open("outputs/results/realtime/live_20261103_111349.jsonl", encoding="utf8"):
    j = json.loads(line)
    if j["kind"] != "benign": continue
    h = j["sha256"][:8]
    new[h] = new.get(h, False) or "any" in (j.get("alarm") or [])
both = sorted(set(old) & set(new))
print("n common", len(both))
for h in both:
    if old[h][1] or new[h]:
        print(old[h][0], h, "29/10", int(old[h][1]), "3/11", int(new[h]))
a = sum(old[h][1] and new[h] for h in both); print("both", a, "old only", sum(old[h][1] and not new[h] for h in both), "new only", sum(new[h] and not old[h][1] for h in both))
