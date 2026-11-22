"""
Các bộ đặc trưng bổ sung cho bước chọn bộ đặc trưng (cùng cấu hình LightGBM mặc định, cùng lần giữ lại, cùng khoảng tin cậy
theo cụm strace_sig với exp_chooseset):
  F   strace dùng chung (276 cột)
  G1  strace dùng chung + toàn bộ PCAP (276 + 117 cột)
  G2  bộ C (K* gốc bỏ SAR) chỉ giữ cột strace dùng chung và các cột PCAP của C
  C   K* gốc bỏ SAR (62 cột), để đối chiếu
Cũng ghi số cột strace của C nằm trong bộ dùng chung.

Chạy: cd src && python -m offline.exp_extrasets
Kết quả: outputs/results/offline/final_features/extra_sets.csv, extra_sets_info.json
"""

import json
import os
import time

import numpy as np
import pandas as pd
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, report, splits
from offline.exp_chooseset import _fit

EXP = "final_features"


def run() -> dict:
    t0 = time.time()
    with threadpool_limits(limits=cfg.N_JOBS):
        df = data.aligned()
        sub, _ = data.task_frame(df, "family")
        X, y, info = data.get_xy(df, "family", "all")
        sig_map = dict(zip(sub["Hash"], sub["strace_sig"]))
        groups = np.array([sig_map[h] for h in info["Hash"]])
        base = os.path.dirname(cfg.OFFLINE_RESULTS_DIR)
        rd = lambda s: json.load(open(os.path.join(base, s, "select", "selected_features.json"), encoding="utf-8"))["selected_features"]  # noqa: E731
        A = [c for c in rd("offline") if c in X.columns]
        C = [c for c in A if not c.startswith("sar_")]
        common = [c for c in data.feature_columns(df.columns, "strace:common") if c in X.columns]
        pcap = [c for c in X.columns if c.startswith("pcap_")]
        Cs = [c for c in C if c.startswith("strace_")]
        info_out = {"C_strace": len(Cs), "C_strace_trong_dung_chung": len(set(Cs) & set(common)),
                    "C_pcap": len([c for c in C if c.startswith("pcap_")]), "strace_dung_chung": len(common), "pcap_tong": len(pcap)}
        sets = {"F strace dùng chung (276)": common,
                "G1 strace dùng chung + pcap (276+117)": common + pcap,
                "G2 C giữ strace dùng chung + pcap của C": [c for c in C if c in set(common) or c.startswith("pcap_")],
                "C (K* gốc bỏ SAR, 62)": C}
        folds = {"split chính": (lambda m: (m[0], m[2]))(splits.masks(info["Hash"], splits.get_split(df)))}
        for a in ("ARM", "MIPS", "MIPSEL", "x86"):
            folds[f"LOAO {a}"] = (lambda m: (m[0], m[2]))(splits.masks(info["Hash"], splits.loao(df, a)))
        rows = []
        for nm, cols in sets.items():
            for fn, (tr, te) in folds.items():
                _, r, _ = _fit(X, y, np.asarray(tr), np.asarray(te), cols, groups)
                rows.append({"bo": nm, "eval": fn, "n_features": len(cols), **r})
                print(f"[extrasets] {nm} | {fn}: {r['macro_f1']:.3f}", flush=True)
        report.save_csv(pd.DataFrame(rows), EXP, "extra_sets")
        report.save_json(info_out, EXP, "extra_sets_info")
    print(f"[extrasets] xong ({time.time() - t0:.0f}s)")
    return {"info": info_out, "runtime_s": round(time.time() - t0, 1)}


if __name__ == "__main__":
    run()
