"""
Kiểm tra hai bộ cột khác nhau cho dự đoán giống hệt nhau ở split chính (B: K* trên cột lọc archinv, D: top-100 theo gain trên
cột không SAR, chọn trên train) và số cột có gain khác 0 của từng bộ.

Chạy: cd src && python -m offline.exp_bvsd
Kết quả: outputs/results/offline/final_features/b_vs_d.json
"""

import json
import os

import numpy as np
import pandas as pd
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, report, splits, zoo

EXP = "final_features"


def _fit(X, y, cols, mask):
    m = zoo.build("lgbm").fit(X[cols][mask], y[mask])
    g = pd.Series(m.booster.booster_.feature_importance(importance_type="gain"), index=cols)
    return m, g


def run() -> dict:
    out = {}
    with threadpool_limits(limits=cfg.N_JOBS):
        df = data.aligned()
        X, y, info = data.get_xy(df, "family", "all")
        tr, va, te = splits.masks(info["Hash"], splits.get_split(df))
        base = os.path.dirname(cfg.OFFLINE_RESULTS_DIR)
        rd = lambda s: json.load(open(os.path.join(base, s, "select", "selected_features.json"), encoding="utf-8"))["selected_features"]  # noqa: E731
        A = [c for c in rd("offline") if c in X.columns]
        B = [c for c in rd("offline_archinv") if c in X.columns]
        C = [c for c in A if not c.startswith("sar_")]
        nosar = [c for c in X.columns if not c.startswith("sar_")]
        for nm, cols in (("A (K*=100 gốc)", A), ("B (K* trên cột lọc archinv)", B), ("C (K* gốc bỏ SAR)", C), ("tất cả cột", list(X.columns))):
            _, g = _fit(X, y, cols, tr)
            out[nm] = {"n_cot": len(cols), "n_cot_gain_duong": int((g > 0).sum())}
        m0, g0 = _fit(X, y, nosar, tr)
        D = g0.sort_values(ascending=False).index[:100].tolist()
        mD, gD = _fit(X, y, D, tr)
        mB, gB = _fit(X, y, B, tr)
        pB, pD = mB.predict(X[B][te]), mD.predict(X[D][te])
        out["B_so_voi_D"] = {"cot_trung": len(set(B) & set(D)), "gain_duong_B": int((gB > 0).sum()), "gain_duong_D": int((gD > 0).sum()),
                             "gain_duong_chung": len(set(gB.index[gB > 0]) & set(gD.index[gD > 0])),
                             "ti_le_du_doan_giong": float(np.mean(pB == pD)), "n_test": int(len(pB))}
        out["mo_hinh_khong_SAR_day_du"] = {"n_cot": len(nosar), "n_cot_gain_duong": int((g0 > 0).sum())}
        report.save_json(out, EXP, "b_vs_d")
    return out


if __name__ == "__main__":
    run()
