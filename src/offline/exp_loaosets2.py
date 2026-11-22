"""
Phép thử bổ sung sau khi LOAO cho thấy nhóm SAR đĩa là phần quyết định ở ARM (exp_loaosets).

  1. Bỏ SẠCH từng nhóm môi trường (chỉ các cột khớp mẫu tên, không bỏ cả nhóm sar_memory hay sar_kernel), ARM và x86;
     kèm "chỉ bỏ nhóm đĩa" và "bỏ mọi nhóm môi trường trừ đĩa".
  2. Cơ chế nhóm đĩa: (a) huấn luyện chỉ bằng cột đĩa, giữ lại ARM; (b) mean của các cột đĩa quan trọng nhất theo kiến trúc x nhãn;
     (c) tỉ lệ gain của nhóm đĩa trong mô hình huấn luyện không có ARM.
  3. Bộ strace tiền tố N (nhân quả), N = 5..200, giữ lại ARM và x86: kiểm tra sự sụp đổ phụ thuộc N thế nào.
     Giả thuyết ban đầu (ARM lành tính chỉ 16 dòng nên cửa sổ không đầy) KHÔNG đúng: lành tính ARM bị báo nhầm 100% ở mọi N kể cả N = 5.
  4. Chọn lại đặc trưng TRONG TỪNG lần giữ lại (không thấy kiến trúc bị giữ lại): xếp hạng theo gain của LightGBM huấn luyện trên
     train của lần đó, lấy top K = 100 và 200 (K cố định, không tinh chỉnh; đây là cách chọn đơn giản, không phải toàn bộ quy trình 6 bước).

Kết quả: outputs/results/offline/loaosets2/{drop_clean,disk_only,disk_cols_by_arch_label,prefix_loao,reselect_loao}.csv, summary.json
"""

import os
import re
import time

import numpy as np
import pandas as pd
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, report, splits, zoo
from offline.exp_loaosets import _fit_eval
from offline.exp_validity4 import ENV_RE

EXP = "loaosets2"
SUBS = {"disk": r"^sar_disk", "serial": r"^sar_serial", "bảng trang (sar_memory_pgtbl)": r"^sar_memory_pgtbl",
        "file_nr (sar_kernel_file_nr)": r"^sar_kernel_file_nr", "filesystems": r"^sar_filesystems"}


def run() -> dict:
    t0 = time.time()
    out = {}
    with threadpool_limits(limits=cfg.N_JOBS):
        df = data.aligned()
        sub, _ = data.task_frame(df, "family")
        X, y, info = data.get_xy(df, "family", "all")
        arch = sub["Arch"].to_numpy()
        folds = {}
        for ar in ("ARM", "x86"):
            tr, _, te = splits.masks(info["Hash"], splits.loao(df, ar))
            folds[ar] = (tr, te)
        allc = list(X.columns)
        env = [c for c in allc if ENV_RE.match(c)]
        disk = [c for c in allc if re.match(SUBS["disk"], c)]

        # ---- 1. bỏ sạch từng nhóm
        rows = []
        variants = [("không bỏ", [])]
        for nm, pat in SUBS.items():
            variants.append((f"chỉ bỏ {nm}", [c for c in allc if re.match(pat, c)]))
        variants.append(("bỏ mọi nhóm môi trường trừ đĩa", [c for c in env if c not in set(disk)]))
        variants.append(("bỏ mọi nhóm môi trường", env))
        for ar, (tr, te) in folds.items():
            for nm, drop in variants:
                cols = [c for c in allc if c not in set(drop)]
                r = {"giu_lai": ar, "bien_the": nm, "n_cot_bo": len(drop), **_fit_eval(X, y, tr, te, cols)}
                rows.append(r)
                print(f"[loaosets2] {ar} | {nm} ({len(drop)}): {r['macro_f1']:.3f} benign báo nhầm {r['benign_bao_nham']:.3f}")
        d1 = pd.DataFrame(rows)
        report.save_csv(d1, EXP, "drop_clean")
        out["drop_clean"] = d1.round(4).to_dict("records")

        # ---- 2. cơ chế nhóm đĩa
        tr, te = folds["ARM"]
        r = {"bo_cot": "chỉ 39 cột đĩa", **_fit_eval(X, y, tr, te, disk)}
        r2 = {"bo_cot": "chỉ 39 cột đĩa, huấn luyện và kiểm thử trên split chính", **_fit_eval(X, y, *(lambda m: (m[0], m[2]))(splits.masks(info["Hash"], splits.get_split(df))), disk)}
        report.save_csv(pd.DataFrame([r, r2]), EXP, "disk_only")
        out["disk_only"] = [{k: (round(v, 4) if isinstance(v, float) else v) for k, v in x.items()} for x in (r, r2)]
        print(f"[loaosets2] chỉ cột đĩa, giữ lại ARM: {r['macro_f1']:.3f} benign báo nhầm {r['benign_bao_nham']:.3f}")
        mdl = zoo.build("lgbm").fit(X[allc][tr], y[tr])
        gain = pd.Series(mdl.booster.booster_.feature_importance(importance_type="gain"), index=allc)
        out["gain_share_disk_train_khong_ARM"] = float(gain[disk].sum() / gain.sum())
        top = gain[disk].sort_values(ascending=False).head(6).index.tolist()
        rows = []
        for c in top:
            for ar in ("ARM", "MIPS", "MIPSEL", "x86"):
                for lab in ("Benign", "Mirai"):
                    k = (arch == ar) & (sub["MalwareFamily"].to_numpy() == lab)
                    v = X.loc[k, c]
                    rows.append({"cot": c, "kien_truc": ar, "nhan": lab, "n": int(k.sum()), "trung_vi": float(v.median()), "p10": float(v.quantile(.1)), "p90": float(v.quantile(.9)),
                                 "gain_share_trong_nhom_dia": float(gain[c] / gain[disk].sum())})
        report.save_csv(pd.DataFrame(rows), EXP, "disk_cols_by_arch_label")

        # ---- 3. strace tiền tố N
        rows = []
        hs = pd.DataFrame({"Hash": info["Hash"]})
        for N in (5, 10, 20, 50, 100, 200):
            pre = pd.read_parquet(os.path.join(cfg.CACHE_DIR, "prefix", f"strace_{N}.parquet"))
            pc = [c for c in pre.columns if c.startswith("strace_sem_")]
            Xp = hs.merge(pre[["Hash"] + pc], on="Hash", how="left")[pc]
            Xp.index = X.index
            for ar, (tr_, te_) in folds.items():
                rr = {"N": N, "giu_lai": ar, **_fit_eval(Xp, y, tr_, te_, pc)}
                rows.append(rr)
                print(f"[loaosets2] tiền tố {N} giữ lại {ar}: {rr['macro_f1']:.3f} benign báo nhầm {rr['benign_bao_nham']:.3f}")
        d3 = pd.DataFrame(rows)
        report.save_csv(d3, EXP, "prefix_loao")
        out["prefix_loao"] = d3.round(4).to_dict("records")

        # ---- 4. chọn lại trong từng lần giữ lại
        rows = []
        for ar in ("ARM", "MIPS", "MIPSEL", "x86"):
            tr_, _, te_ = splits.masks(info["Hash"], splits.loao(df, ar))
            m_ = zoo.build("lgbm").fit(X[allc][tr_], y[tr_])
            g_ = pd.Series(m_.booster.booster_.feature_importance(importance_type="gain"), index=allc).sort_values(ascending=False)
            for K in (100, 200):
                cols = g_.index[:K].tolist()
                rr = {"giu_lai": ar, "K": K, "n_sar": sum(c.startswith("sar_") for c in cols), "n_env": sum(bool(ENV_RE.match(c)) for c in cols),
                      **_fit_eval(X, y, tr_, te_, cols)}
                rows.append(rr)
                print(f"[loaosets2] chọn lại top-{K} gain, giữ lại {ar}: {rr['macro_f1']:.3f} benign báo nhầm {rr['benign_bao_nham']:.3f} (SAR {rr['n_sar']}, môi trường {rr['n_env']})")
        d4 = pd.DataFrame(rows)
        report.save_csv(d4, EXP, "reselect_loao")
        out["reselect_loao"] = d4.round(4).to_dict("records")
    out["runtime_s"] = round(time.time() - t0, 1)
    report.save_json(out, EXP, "summary")
    return out
