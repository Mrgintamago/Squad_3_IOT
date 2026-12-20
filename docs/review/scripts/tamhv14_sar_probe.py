"""
Bước 7 (phép thử thêm): dấu vết kiến trúc / đợt thu trong sar có do các cột ghép sai nghĩa gây ra không.

Tệp này thuộc phần rà soát báo cáo (docs/review), KHÔNG phải một bước của pipeline chung. Dùng lại đúng đầu dò của
exp_audit (_probe_X không dùng; _fit_eval: LightGBM cấu hình benchmark, học trên train, chấm trên test của split chính,
khoảng tin cậy bootstrap 300 lần) và bảng đặc trưng có sẵn (outputs/cache), chỉ đổi TẬP CỘT sar đưa vào.

Tập cột sar (theo phân loại ở tamhv14_crossarch/tamhv14_sar_columns.csv và tamhv14_domain_cross.csv):
    toan_bo     mọi đặc trưng sar (như bộ "sar" của audit)
    giao        cột có ở cả 4 kiến trúc (như "sar:common")
    D1          giao, chỉ cột vô hướng và cột theo chỉ số khớp thiết bị, bỏ cột định danh (thỏa điều kiện cùng nghĩa)
    D1_D2       D1, bỏ thêm cột có khoảng [p01, p99] không giao nhau giữa hai kiến trúc (thỏa cả cùng miền giá trị)
    lech        giao, chỉ cột theo chỉ số lệch thiết bị và cột định danh (phần bị nghi)
Đầu dò:
    kien_truc        đoán kiến trúc, mọi Hash căn chỉnh (như audit 7_arch_probe)
    mirai_ca_lan     Benign / Mirai, đặc trưng tính trên cả lần chạy
    mirai_1_giay     Benign / Mirai, đặc trưng sar của 1 giây đầu (bảng tiền tố sar_1): kênh lối tắt "đợt thu" mà phần
                     trực tuyến đã gặp (mô hình sar báo động ngay giây đầu)
    thang_ARM        mã độc ARM, đoán tháng thu thập (như audit 6_month_probe, phạm vi "Chỉ ARM")

Đầu ra docs/review/tamhv14_sar_probe/: tamhv14_probe.csv (mỗi đầu dò x tập cột: số đặc trưng, macro-F1, khoảng tin
cậy, accuracy), tamhv14_subsets.csv (số cột gốc / số đặc trưng mỗi tập), tamhv14_summary.json.

Chạy (từ gốc repo, cần outputs/cache): python docs/review/scripts/tamhv14_sar_probe.py
"""

import json
import os
import re
import sys
import time

import pandas as pd

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "src"))

import config as cfg  # noqa: E402
from offline import data, splits  # noqa: E402
from offline import features as F  # noqa: E402
from offline import exp_audit as A  # noqa: E402

OUT_DIR = os.path.join(ROOT, "docs", "review", "tamhv14_sar_probe")
PFX = "tamhv14_"   # quy ước: mọi tệp code / đầu ra của phần rà soát này có tiền tố tamhv14
CROSS = os.path.join(ROOT, "docs", "review", "tamhv14_crossarch")
_STAT = re.compile(r"_(mean|std|max)(_\d+)?$")


def _subsets(columns) -> dict:
    cols = pd.read_csv(os.path.join(CROSS, PFX + "sar_columns.csv"))
    dom = pd.read_csv(os.path.join(CROSS, PFX + "domain_cross.csv"))
    bad_dom = set(dom.loc[(dom["nguon"] == "sar") & dom["khoang_p01_p99_khong_giao"], "cot"])
    g = cols[cols["thuoc_giao"]]
    ok_kind = g["loai"].isin(["vô hướng", "chỉ số khớp"]) & ~g["la_cot_dinh_danh"]
    bases = {
        "giao": set(g["dac_trung_goc"]),
        "D1": set(g.loc[ok_kind, "dac_trung_goc"]),
        "D1_D2": set(g.loc[ok_kind & ~g["cot"].isin(bad_dom), "dac_trung_goc"]),
        "lech": set(g.loc[(g["loai"] == "chỉ số lệch giữa kiến trúc") | g["la_cot_dinh_danh"], "dac_trung_goc"]),
    }
    sar = [c for c in columns if c.startswith("sar_") and c not in ("sar_t0", "sar_t1")]
    out = {"toan_bo": sar}
    for k, b in bases.items():
        out[k] = [c for c in sar if _STAT.sub("", c) in b]
    return out, {k: len(v) for k, v in bases.items()}


def run() -> dict:
    t0 = time.time()
    os.makedirs(OUT_DIR, exist_ok=True)
    al = data.aligned()
    split = splits.get_split(al)
    subsets, n_base = _subsets(al.columns)
    pd.DataFrame([{"tap": k, "so_cot_goc": n_base.get(k, ""), "so_dac_trung": len(v)} for k, v in subsets.items()]
                 ).to_csv(os.path.join(OUT_DIR, PFX + "subsets.csv"), index=False)

    mir = al[al["MalwareFamily"].isin([data.BENIGN, data.MIRAI])].reset_index(drop=True)
    pre = data.with_prefix(mir, {"sar": 1})
    mal_arm = al[(al["MalwareFamily"] != data.BENIGN) & (al["Arch"] == "ARM")].assign(
        month=lambda x: A._month(x["sar_t0"]))
    n = mal_arm["month"].value_counts()
    mal_arm = mal_arm[mal_arm["month"].isin(n[n >= A.MIN_MONTH_HASHES].index)].reset_index(drop=True)
    probes = {
        "kien_truc": (al, al["Arch"]),
        "mirai_ca_lan": (mir, mir["MalwareFamily"]),
        "mirai_1_giay": (pre, pre["MalwareFamily"]),
        "thang_ARM": (mal_arm, mal_arm["month"]),
    }
    rows = []
    for probe, (df, y) in probes.items():
        for name, cols in subsets.items():
            cols = [c for c in cols if c in df.columns]
            row, _, _ = A._fit_eval(df[cols].astype("float32"), y, df["Hash"], split)
            rows.append({"dau_do": probe, "tap": name, **{k: row[k] for k in (
                "n", "n_features", "accuracy", "macro_f1", "f1_ci_lo", "f1_ci_hi", "labels")}})
            print(f"[sar_probe] {probe:13s} {name:8s} {len(cols):5d} đặc trưng  macro-F1 {row['macro_f1']:.4f} "
                  f"[{row['f1_ci_lo']:.4f}-{row['f1_ci_hi']:.4f}]  ({time.time() - t0:.0f}s)", flush=True)
    tab = pd.DataFrame(rows)
    tab.to_csv(os.path.join(OUT_DIR, PFX + "probe.csv"), index=False)
    summ = {"so_cot_goc": n_base,
            "macro_f1": {p: {r.tap: round(r.macro_f1, 4) for r in sub.itertuples()} for p, sub in tab.groupby("dau_do")},
            "seconds": round(time.time() - t0, 1)}
    with open(os.path.join(OUT_DIR, PFX + "summary.json"), "w", encoding="utf-8") as f:
        json.dump(summ, f, ensure_ascii=False, indent=1)
    print(json.dumps(summ, ensure_ascii=False, indent=1))
    return summ


if __name__ == "__main__":
    run()
