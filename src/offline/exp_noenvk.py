"""
LOAO cho bộ noenv với K = 50, 100, 200, cùng cấu hình LightGBM mặc định và cùng các lần giữ lại với các bộ tham chiếu.

Danh sách noenv (offline_noenv/select/selected_features.json) được xếp theo thứ hạng đồng thuận đã tỉa Spearman, nên K cột đầu
chính là tập chọn với K đó (exp_select: sel = order_cons[:kstar]).

Hai cách chọn cột cho mỗi K:
  (a) "cố định": K cột đầu của danh sách noenv. Danh sách này được xếp hạng trên train + val của split chính, trong đó có kiến trúc bị
      giữ lại, nên (a) là phép thử LẠC QUAN cho LOAO.
  (b) "chọn lại": trong từng lần giữ lại, xếp hạng theo gain của LightGBM huấn luyện trên train của lần đó, chỉ trên các cột không
      thuộc nhóm SAR môi trường, lấy top-K. Không thấy kiến trúc bị giữ lại. Đây là cách chọn đơn giản, không phải 6 bước đầy đủ.

Bộ tham chiếu (cùng lần chạy, cùng cấu hình): tất cả cột; noenv toàn bộ cột; strace dùng chung.
Mỗi dòng: macro-F1 5 lớp, 4 lớp (không Generic), 3 lớp lớn kèm CI bootstrap, tỉ lệ lành tính bị báo nhầm. Thêm split chính để so.

Chạy (không cần sửa run_offline.py), ở chế độ đặc trưng mặc định:
    cd src && python -m offline.exp_noenvk
Kết quả: outputs/results/offline/noenvk/{loao_noenv_k,tong_hop}.csv, summary.json
Chưa được chạy thử trong môi trường viết mã (pandas bị chặn); chỉ đã kiểm cú pháp.
"""

import json
import os
import time

import numpy as np
import pandas as pd
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, report, splits, zoo
from offline.exp_ordfeat import _score
from offline.exp_validity4 import ENV_RE

EXP = "noenvk"
KS = (50, 100, 200)
ARCHS = ("ARM", "MIPS", "MIPSEL", "x86")


def _eval(X, y, trm, tem, cols):
    mdl = zoo.build("lgbm").fit(X[cols][trm], y[trm])
    p = mdl.predict(X[cols][tem])
    labels = sorted(set(y[tem]) & set(y[trm]))
    bn = y[tem] == "Benign"
    return {"n_features": len(cols), **_score(y[tem], p, labels),
            "benign_bao_nham": float((p[bn] != "Benign").mean()) if bn.any() else float("nan")}


def run() -> dict:
    t0 = time.time()
    out = {}
    with threadpool_limits(limits=cfg.N_JOBS):
        df = data.aligned()
        sub, _ = data.task_frame(df, "family")
        X, y, info = data.get_xy(df, "family", "all")
        base = os.path.dirname(cfg.OFFLINE_RESULTS_DIR)
        path = os.path.join(base, "offline_noenv", "select", "selected_features.json")
        sel = [c for c in json.load(open(path, encoding="utf-8"))["selected_features"] if c in X.columns]
        if len(sel) < max(KS):
            raise RuntimeError(f"danh sách noenv chỉ có {len(sel)} cột có trong bảng, cần ít nhất {max(KS)}")
        allc = list(X.columns)
        noenv = [c for c in allc if not ENV_RE.match(c)]
        strace_common = [c for c in data.feature_columns(sub.columns, "strace:common") if c in X.columns]
        strace_all = [c for c in allc if c.startswith("strace_sem_")]
        no_sar = [c for c in allc if not c.startswith("sar_")]
        print(f"[noenvk] cột: tất cả {len(allc)}, noenv {len(noenv)}, strace dùng chung {len(strace_common)}, strace mọi cột {len(strace_all)}, "
              f"không SAR {len(no_sar)}, danh sách noenv {len(sel)}")

        folds = {"split chính": (lambda m: (m[0], m[2]))(splits.masks(info["Hash"], splits.get_split(df)))}
        for a in ARCHS:
            folds[f"LOAO {a}"] = (lambda m: (m[0], m[2]))(splits.masks(info["Hash"], splits.loao(df, a)))

        rows = []
        for fname, (tr, te) in folds.items():
            tr, te = np.asarray(tr), np.asarray(te)
            sets = [("tham chiếu", "tất cả cột", None, allc), ("tham chiếu", "noenv toàn bộ cột", None, noenv),
                    ("tham chiếu", "strace dùng chung", None, strace_common),
                    ("tham chiếu", "strace mọi cột (cột thiếu theo kiến trúc điền 0)", None, strace_all),
                    ("tham chiếu", "strace + pcap (không SAR)", None, no_sar)]
            sets += [("cố định (lạc quan)", f"noenv K={k}", k, sel[:k]) for k in KS]
            mdl = zoo.build("lgbm").fit(X[noenv][tr], y[tr])
            gain = pd.Series(mdl.booster.booster_.feature_importance(importance_type="gain"), index=noenv).sort_values(ascending=False)
            sets += [("chọn lại trong lần giữ lại", f"noenv K={k}", k, gain.index[:k].tolist()) for k in KS]
            for cach, nm, k, cols in sets:
                r = {"danh_gia": fname, "cach": cach, "bo_cot": nm, "K": k, **_eval(X, y, tr, te, cols),
                     "n_sar": sum(c.startswith("sar_") for c in cols), "n_pcap": sum(c.startswith("pcap_") for c in cols),
                     "n_strace": sum(c.startswith("strace_") for c in cols)}
                rows.append(r)
                print(f"[noenvk] {fname} | {cach} | {nm}: 5 lớp {r['macro_f1_5']:.3f} | 4 lớp {r['macro_f1_4_khong_Generic']:.3f} "
                      f"| 3 lớp lớn {r['macro_f1_3_lop_lon']:.3f} | lành tính báo nhầm {r['benign_bao_nham']:.3f} ({time.time() - t0:.0f}s)")
        d = pd.DataFrame(rows)
        report.save_csv(d, EXP, "loao_noenv_k")

        loao = d[d["danh_gia"].str.startswith("LOAO")]
        agg = loao.groupby(["cach", "bo_cot"]).agg(
            f1_4_tb=("macro_f1_4_khong_Generic", "mean"), f1_4_min=("macro_f1_4_khong_Generic", "min"),
            f1_5_tb=("macro_f1_5", "mean"), f1_5_min=("macro_f1_5", "min"),
            benign_bao_nham_max=("benign_bao_nham", "max")).reset_index().sort_values("f1_4_min", ascending=False)
        report.save_csv(agg, EXP, "tong_hop")
        out["loao_noenv_k"] = d.round(4).to_dict("records")
        out["tong_hop"] = agg.round(4).to_dict("records")
    out["runtime_s"] = round(time.time() - t0, 1)
    report.save_json(out, EXP, "summary")
    return out


if __name__ == "__main__":
    run()
