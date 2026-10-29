"""Mục 1 vòng điều tra: E9 (bundle_malfam / bundle_mirai của Tâm, học trên train) dựa vào đặc trưng nào?
Gain của LightGBM từng mô hình (nguồn, tầm), chuẩn hoá về tổng 1 trong mỗi mô hình rồi lấy trung bình các tầm của nguồn;
gộp theo cột gốc của dataset (bỏ tiền tố nguồn / sem_ và hậu tố _mean / _std / _max ...). Chỉ đọc mô hình, không đọc dữ liệu.
python -I -X utf8 feature_importance.py > feature_importance.md
"""
import os
import pickle
import re
import sys
from collections import defaultdict

sys.stdout.reconfigure(newline="\n")
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../..")
sys.path[:0] = [os.path.join(ROOT, "src"), os.path.join(ROOT, "src", "realtime")]   # lớp trong pickle
AGG = re.compile(r"_(mean|std|max|min|sum|last|first|slope|count|median|p\d+)$")
TOP = 15


def base(col, mod):
    c = AGG.sub("", col)
    for p in (f"{mod}_sem_", f"{mod}_"):
        if c.startswith(p):
            return c[len(p):]
    return c


print("# E9 dựa vào đặc trưng nào (gain, chuẩn hoá mỗi mô hình tầm, trung bình các tầm)\n")
print("Cột = tên gốc (bỏ tiền tố và hậu tố gộp). `% gain` = phần gain của nguồn đó; `tích luỹ` = cộng dồn.\n")
for task in ("mirai", "malfam"):
    with open(os.path.join(ROOT, "outputs/models/stream", f"bundle_{task}.pkl"), "rb") as f:
        models = pickle.load(f)["models"]
    by_src = defaultdict(lambda: defaultdict(float))
    n_h = defaultdict(int)
    for (mod, h), m in models.items():
        b = m["model"].booster.booster_
        g = b.feature_importance(importance_type="gain")
        tot = g.sum() or 1
        n_h[mod] += 1
        for name, v in zip(b.feature_name(), g):
            by_src[mod][base(name, mod)] += v / tot
    print(f"## {task}\n")
    for mod in sorted(by_src):
        imp = sorted(((k, v / n_h[mod]) for k, v in by_src[mod].items()), key=lambda x: -x[1])
        acc, rows = 0.0, []
        for k, v in imp[:TOP]:
            acc += v
            rows.append(f"| {k} | {100 * v:.1f} | {100 * acc:.0f} |")
        print(f"### {mod} ({n_h[mod]} tầm, {len(imp)} cột gốc)\n\n| Cột | % gain | tích luỹ |\n|---|---|---|")
        print("\n".join(rows) + "\n")
