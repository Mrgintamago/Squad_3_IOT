"""
Đánh giá bộ K* chọn trong chế độ IOT_OFFLINE_FEATURES=archinv (sau bước `archinv` và `select`): LOAO bốn kiến trúc với cột cố định
(lạc quan: K* chọn khi đã thấy mọi kiến trúc), và chọn lại top-K theo gain TRONG từng lần giữ lại, chỉ trên các cột đã lọc.
Chạy ở chế độ mặc định: python run_offline.py --steps archinv_eval (đọc offline_archinv/select/selected_features.json).
Kết quả: outputs/results/offline/archinv_eval/{loao_kstar,loao_reselect}.csv, summary.json
"""

import json
import os
import time

import pandas as pd
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, report, splits, zoo
from offline.exp_archinv import ARCHS, _eval

EXP = "archinv_eval"


def run() -> dict:
    t0 = time.time()
    out = {}
    base = os.path.dirname(cfg.OFFLINE_RESULTS_DIR)
    sel = json.load(open(os.path.join(base, "offline_archinv", "select", "selected_features.json"), encoding="utf-8"))
    drop = set(json.load(open(cfg.ARCHINV_DROP_PATH, encoding="utf-8"))["drop"])
    with threadpool_limits(limits=cfg.N_JOBS):
        df = data.aligned()
        X, y, info = data.get_xy(df, "family", "all")
        allc = [c for c in X.columns if c not in drop]
        kstar = [c for c in sel["selected_features"] if c in X.columns]
        rows, rows2 = [], []
        for a in ARCHS:
            tr, _, te = splits.masks(info["Hash"], splits.loao(df, a))
            r = {"giu_lai": a, "bo_cot": f"K* = {len(kstar)} (archinv)", **_eval(X, y, tr, te, kstar)}
            rows.append(r)
            print(f"[archinv_eval] {a} | K*={len(kstar)}: {r['macro_f1']:.3f} benign báo nhầm {r['benign_bao_nham']:.3f}")
            m = zoo.build("lgbm").fit(X[allc][tr], y[tr])
            g = pd.Series(m.booster.booster_.feature_importance(importance_type="gain"), index=allc).sort_values(ascending=False)
            for K in (100, 200):
                cols = g.index[:K].tolist()
                r2 = {"giu_lai": a, "K": K, **_eval(X, y, tr, te, cols)}
                rows2.append(r2)
                print(f"[archinv_eval] {a} | chọn lại top-{K} trên cột đã lọc: {r2['macro_f1']:.3f} benign báo nhầm {r2['benign_bao_nham']:.3f}")
        report.save_csv(pd.DataFrame(rows), EXP, "loao_kstar")
        report.save_csv(pd.DataFrame(rows2), EXP, "loao_reselect")
        out = {"K_star": sel["K_star"], "n_kstar": len(kstar), "loao_kstar": pd.DataFrame(rows).round(4).to_dict("records"),
               "loao_reselect": pd.DataFrame(rows2).round(4).to_dict("records")}
    out["runtime_s"] = round(time.time() - t0, 1)
    report.save_json(out, EXP, "summary")
    return out
