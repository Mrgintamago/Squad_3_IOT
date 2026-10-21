"""So đặc trưng sar giữa các cách lấy log ra khỏi máy IoT (đọc file sar.out đã chép ra sau mỗi lần chạy).

Đầu vào: các file sar_<cách>_<tải>_<lượt>.bin do exp_forwarder_qemu.py chép ra. Mỗi file được giải mã bằng `sadf -j`
ĐÚNG phiên bản của máy IoT (MIPS: 12.7.5), làm phẳng tên cột như dataset (cpu-load[0].usr, disk[0].tps,
network.net-dev[1].txpck ...), rồi lấy trung bình mỗi cột trong lần chạy.

Độ lệch của một cách so với gốc (quy trình CIC) được chia cho độ lệch chuẩn giữa các Hash lành tính MIPS trong dataset
(cùng cột, trung bình theo Hash), để biết lệch đó lớn hay nhỏ so với khác biệt bình thường giữa các chương trình.
Nhiễu giữa 2 lần chạy gốc tính cùng cách để làm mốc.

Chạy: python src/realtime/exp_forwarder_shift.py --sadf <đường dẫn sadf 12.7.5> --dumps DIR [DIR ...] [--workload light]
"""
from __future__ import annotations

import argparse
import json
import re
import subprocess
from pathlib import Path

import numpy as np
import pandas as pd

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "outputs" / "results" / "realtime"
NAME = re.compile(r"sar_(?P<variant>[a-z0-9_]+?)_(?P<workload>heavy|light)_(?P<rep>\d+)\.bin$")


def flatten(obj, key="", out=None):
    """{'cpu-load': [{'usr': 1}]} -> {'cpu-load[0].usr': 1}; giống tên cột trong sar.parquet."""
    out = {} if out is None else out
    if isinstance(obj, dict):
        for k, v in obj.items():
            flatten(v, f"{key}.{k}" if key else k, out)
    elif isinstance(obj, list):
        for i, v in enumerate(obj):
            flatten(v, f"{key}[{i}]", out)
    else:
        out[key] = obj
    return out


def decode(sadf, path):
    r = subprocess.run([sadf, "-j", str(path), "--", "-A"], capture_output=True, text=True)
    stats = json.loads(r.stdout)["sysstat"]["hosts"][0]["statistics"]
    rows = []
    for rec in stats:
        rec = {k: v for k, v in rec.items() if k != "timestamp"}
        rows.append({k: v for k, v in flatten(rec).items() if isinstance(v, (int, float))})
    return pd.DataFrame(rows)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sadf", required=True)
    ap.add_argument("--dumps", nargs="+", type=Path, required=True)
    ap.add_argument("--workload", default="light")
    a = ap.parse_args()

    runs = []
    for d in a.dumps:
        for f in sorted(d.glob("sar_*.bin")):
            m = NAME.search(f.name)
            if not m or m["workload"] != a.workload:
                continue
            df = decode(a.sadf, f)
            if len(df) < 10:
                continue
            runs.append({**m.groupdict(), "file": str(f), "n_sec": len(df), "mean": df.mean(numeric_only=True)})
    if not runs:
        raise SystemExit("không có file sar nào")
    means = pd.DataFrame([r["mean"] for r in runs]).fillna(0.0)
    keys = pd.DataFrame([{k: r[k] for k in ("variant", "workload", "rep", "n_sec")} for r in runs])

    # Độ lệch chuẩn giữa các Hash lành tính MIPS trong dataset (trên trung bình theo Hash)
    ds = pd.read_parquet(ROOT / "dataset/mips/sar.parquet")
    ds = ds[ds.MalwareFamily == "Benign"]
    cols = [c for c in means.columns if c in ds.columns]
    ds_sd = ds.groupby("Hash")[cols].mean().std()

    base = means[keys.variant == "base"][cols]
    base_mean = base.mean()
    rows = []
    for v in sorted(keys.variant.unique()):
        sub = means[keys.variant == v][cols]
        if v == "base":
            if len(sub) < 2:
                continue
            diff = (sub.iloc[0] - sub.iloc[1]).abs()     # nhiễu giữa 2 lần chạy gốc
        else:
            diff = (sub.mean() - base_mean).abs()
        eff = (diff / ds_sd.replace(0, np.nan)).fillna(0.0)
        for c in cols:
            rows.append({"variant": v, "column": c, "group": re.split(r"[\[.]", c)[0],
                         "base_mean": base_mean[c], "variant_mean": sub[c].mean(), "abs_diff": diff[c],
                         "dataset_benign_sd": ds_sd[c], "effect": eff[c]})
    tab = pd.DataFrame(rows)
    OUT.mkdir(parents=True, exist_ok=True)
    tab.to_csv(OUT / f"forwarder_sar_shift_{a.workload}.csv", index=False)

    summary = {"workload": a.workload, "runs": keys.to_dict("records"), "n_columns": len(cols),
               "note": "effect = |trung bình cách đó − trung bình gốc| / SD giữa các Hash lành tính MIPS của dataset. "
                       "Hàng 'base' = nhiễu giữa 2 lần chạy gốc. effect > 0,2 coi là lệch đáng kể."}
    for v, g in tab.groupby("variant"):
        big = g[g.effect > 0.2].sort_values("effect", ascending=False)
        summary[v] = {"n_effect_gt_0.2": int(len(big)), "n_effect_gt_0.5": int((g.effect > 0.5).sum()),
                      "by_group_gt_0.2": big.group.value_counts().to_dict(),
                      "top": big.head(12)[["column", "base_mean", "variant_mean", "effect"]].round(4).to_dict("records")}
    (OUT / f"forwarder_sar_shift_{a.workload}.json").write_text(json.dumps(summary, indent=1, ensure_ascii=False))
    print(json.dumps(summary, indent=1, ensure_ascii=False))


if __name__ == "__main__":
    main()
