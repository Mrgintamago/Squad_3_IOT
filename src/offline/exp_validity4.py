"""
Kiểm tra bổ sung về trạng thái chạy của bản ghi strace và nhóm cột SAR môi trường (không đổi kết quả chính).

  1. Trạng thái chạy (đọc trực tiếp file strace gốc, theo thứ tự dòng trong từng Hash):
       - cửa sổ cuối có exit/exit_group không (chương trình kết thúc trong thời gian quan sát)
       - có cột tên bị cắt do chương trình kết thúc (description.xlsx: "Incomplete output") khác 0 không
       - cửa sổ đầu có đủ 20 lời gọi không (tổng các cột Call_* của dòng đầu)
     Kết quả theo kiến trúc x họ và theo độ dài (n_strace).
  2. Nhóm cột SAR môi trường (đĩa, cổng nối tiếp, bảng trang, file_nr, inode/filesystems): số cột, số cột trong tập K*,
     tương quan Spearman với n_strace (trong từng kiến trúc) và với tháng thu; macro-F1 khi bỏ riêng nhóm này.
  3. macro-F1 của mô hình chính trên tập con test theo trạng thái chạy.

Kết quả: outputs/results/offline/validity4/{runstate_by_arch_label,runstate_by_length,sar_env_groups,sar_env_corr,
         sar_env_ablation,test_by_runstate}.csv, summary.json
"""

import os
import re
import time

import duckdb
import numpy as np
import pandas as pd
from scipy.stats import spearmanr
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, features, metrics, report, splits, zoo

EXP = "validity4"
N_CI = 500
ENV_RE = re.compile(r"^sar_(disk|serial|memory_pgtbl|kernel_file_nr|filesystems|tty|inode)")


def _runstate(arch: str) -> pd.DataFrame:
    path = cfg.get_arch_paths(arch)["strace"]
    calls = [c for c in features._schema(path) if c.startswith(cfg.STRACE_CALL_PREFIX)]
    trunc = set(features.truncated_calls())
    exit_c = [c for c in calls if features.semantic_name(c) in ("exit_group", "exit") and c not in trunc]
    tr_c = [c for c in calls if c in trunc]
    tot = "(" + " + ".join(f'coalesce("{c}", 0)' for c in calls) + ")"
    ex = "(" + " + ".join(f'coalesce("{c}", 0)' for c in exit_c) + ")" if exit_c else "0"
    trg = "greatest(" + ", ".join(f'coalesce("{c}", 0)' for c in tr_c) + ")" if len(tr_c) > 1 else (f'coalesce("{tr_c[0]}", 0)' if tr_c else "0")
    src = f"read_parquet('{path}', file_row_number=true)"
    con = duckdb.connect()
    con.sql("SET threads=2")
    con.sql("SET memory_limit='4GB'")
    con.sql("SET preserve_insertion_order=false")
    df = con.sql(f"""
        WITH b AS (SELECT Hash, min(file_row_number) s, max(file_row_number) e, count(*) n, max({trg}) trunc_max,
                          max(CASE WHEN {ex} > 0 THEN 1 ELSE 0 END) exit_any
                   FROM {src} GROUP BY Hash)
        SELECT b.Hash, b.n, b.trunc_max > 0 AS has_truncated_name, b.exit_any > 0 AS exit_anywhere,
               (SELECT 1) AS one,
               f.tot0, l.exit_last
        FROM b
        JOIN (SELECT Hash, file_row_number rn, {tot} tot0 FROM {src}) f ON f.Hash = b.Hash AND f.rn = b.s
        JOIN (SELECT Hash, file_row_number rn, ({ex} > 0) exit_last FROM {src}) l ON l.Hash = b.Hash AND l.rn = b.e
    """).df()
    df["Arch_raw"] = arch
    return df.drop(columns=["one"])


def run() -> dict:
    t0 = time.time()
    out = {}
    with threadpool_limits(limits=cfg.N_JOBS):
        df = data.aligned()
        sub, _ = data.task_frame(df, "family")
        rs = pd.concat([_runstate(a) for a in ("arm", "mips", "mipsel", "x86")], ignore_index=True)
        rs = rs.rename(columns={"tot0": "first_window_calls", "exit_last": "exit_in_last_window"})
        m = sub[["Hash", "Arch", "MalwareFamily", "n_strace", "strace_sig"]].merge(rs[["Hash", "has_truncated_name", "exit_anywhere", "first_window_calls", "exit_in_last_window"]], on="Hash", how="left")
        print(f"[validity4] runstate {len(rs)} Hash ({time.time() - t0:.0f}s)")

        def agg(g):
            return pd.Series({"n_hash": len(g), "pct_exit_in_last_window": g["exit_in_last_window"].mean(), "pct_exit_anywhere": g["exit_anywhere"].mean(),
                              "pct_truncated_name": g["has_truncated_name"].mean(), "pct_first_window_lt20": (g["first_window_calls"] < 20).mean(),
                              "median_n_strace": g["n_strace"].median()})
        a = m.groupby(["Arch", "MalwareFamily"]).apply(agg).reset_index()
        a = a[a["MalwareFamily"].isin(["Benign", "Mirai", "DarkNexus", "Gafgyt", "Generic"])]
        report.save_csv(a, EXP, "runstate_by_arch_label")
        m["len_bin"] = pd.cut(m["n_strace"], [0, 34, 100, 1000, 10 ** 9], labels=["<=34", "35-100", "101-1000", ">1000"])
        b = m.groupby(["Arch", "len_bin"], observed=True).apply(agg).reset_index()
        report.save_csv(b, EXP, "runstate_by_length")
        out["runstate_by_arch_label"] = a.round(4).to_dict("records")
        out["runstate_by_length"] = b.round(4).to_dict("records")

        # ---- nhóm cột SAR môi trường
        X, y, info = data.get_xy(df, "family", "all")
        env = [c for c in X.columns if ENV_RE.match(c)]
        sar_all = [c for c in X.columns if c.startswith("sar_")]
        selected = set(__import__("json").load(open(os.path.join(cfg.OFFLINE_RESULTS_DIR, "select", "selected_features.json"), encoding="utf-8"))["selected_features"])
        grp = lambda c: "_".join(c.split("_")[:2])  # noqa: E731
        rows = []
        for g in sorted({grp(c) for c in sar_all}):
            cols = [c for c in sar_all if grp(c) == g]
            rows.append({"nhom_sar": g, "n_cot": len(cols), "n_trong_K_star": sum(c in selected for c in cols), "la_nhom_moi_truong": bool(ENV_RE.match(cols[0]))})
        report.save_csv(pd.DataFrame(rows), EXP, "sar_env_groups")
        out["sar_env"] = {"n_env_cols": len(env), "n_sar_cols": len(sar_all), "n_env_in_Kstar": sum(c in selected for c in env), "n_sar_in_Kstar": sum(c in selected for c in sar_all)}

        arch = sub["Arch"].to_numpy()
        month = pd.to_datetime(sub["sar_t0"]).dt.to_period("M").astype(str).map({"2025-04": 4, "2025-06": 6, "2025-09": 9, "2026-01": 13}).to_numpy(dtype=float)
        rows = []
        for c in env:
            r = {"cot": c}
            for ar in ("ARM", "MIPS", "x86"):
                k = arch == ar
                r[f"rho_n_strace_{ar}"] = spearmanr(X.loc[k, c].fillna(0), sub.loc[k, "n_strace"])[0]
            r["rho_thang_thu_all"] = spearmanr(X[c].fillna(0), month)[0]
            r["in_K_star"] = c in selected
            rows.append(r)
        ec = pd.DataFrame(rows)
        ec["max_abs_rho_n_strace"] = ec[[f"rho_n_strace_{a}" for a in ("ARM", "MIPS", "x86")]].abs().max(axis=1)
        ec = ec.sort_values("max_abs_rho_n_strace", ascending=False)
        report.save_csv(ec, EXP, "sar_env_corr")
        out["sar_env_corr"] = {"median_max_abs_rho_n_strace": float(ec["max_abs_rho_n_strace"].median()),
                               "frac_ge_0.5": float((ec["max_abs_rho_n_strace"] >= 0.5).mean()), "n": len(ec)}

        # ---- macro-F1 khi bỏ nhóm SAR môi trường
        tr, va, te = splits.masks(info["Hash"], splits.get_split(df))
        keep_env = [c for c in X.columns if c not in set(env)]
        keep_nosar = [c for c in X.columns if not c.startswith("sar_")]
        variants = [("all", list(X.columns)), (f"all trừ {len(env)} cột SAR môi trường", keep_env), (f"all trừ toàn bộ {len(sar_all)} cột SAR", keep_nosar)]
        rows = []
        for ev, trm_, tem_ in [("split chính", tr, te)] + [(f"LOAO giữ lại {ar}", *(lambda sp: (splits.masks(info['Hash'], sp)[0], splits.masks(info['Hash'], sp)[2]))(splits.loao(df, ar))) for ar in ("ARM", "x86")]:
            for nm, cols in variants:
                mdl = zoo.build("lgbm").fit(X[cols][trm_], y[trm_])
                p = mdl.predict(X[cols][tem_])
                labels = sorted(set(y[tem_]) & set(y[trm_]))
                r = metrics.evaluate(y[tem_], p, labels)
                lo, hi = metrics.bootstrap_ci(y[tem_], p, n=N_CI, labels=labels)
                bn = y[tem_] == "Benign"
                fpr = float((p[bn] != "Benign").mean()) if bn.any() else float("nan")
                rows.append({"eval": ev, "bo_dac_trung": nm, "n_features": len(cols), "macro_f1": r["macro_f1"], "ci_lo": lo, "ci_hi": hi, "mcc": r["mcc"],
                             "benign_bao_nham": fpr})
                print(f"[validity4] {ev} | {nm}: {r['macro_f1']:.3f} [{lo:.3f}, {hi:.3f}] benign bị báo nhầm {fpr:.3f}")
        ab = pd.DataFrame(rows)
        report.save_csv(ab, EXP, "sar_env_ablation")
        out["sar_env_ablation"] = ab.round(4).to_dict("records")

        # ---- test theo trạng thái chạy (mô hình chính cố định)
        mdl = zoo.build("lgbm").fit(X[tr], y[tr])
        p = mdl.predict(X[te])
        mt = m.set_index("Hash").loc[info["Hash"][te]].reset_index()
        rows = []
        for nm, mask in (("kết thúc (exit trong cửa sổ cuối)", mt["exit_in_last_window"].fillna(False).to_numpy(bool)),
                         ("không thấy exit ở cửa sổ cuối", ~mt["exit_in_last_window"].fillna(False).to_numpy(bool)),
                         ("bản ghi <= 34 dòng", (mt["n_strace"] <= 34).to_numpy()), ("bản ghi > 34 dòng", (mt["n_strace"] > 34).to_numpy())):
            if mask.sum() < 30:
                continue
            labels = sorted(set(y[te][mask]) & set(y[tr]))
            r = metrics.evaluate(y[te][mask], p[mask], labels)
            rows.append({"tap_con_test": nm, "n": int(mask.sum()), "accuracy": r["accuracy"], "macro_f1": r["macro_f1"],
                         "ty_le_Mirai": float((y[te][mask] == "Mirai").mean())})
        tb = pd.DataFrame(rows)
        report.save_csv(tb, EXP, "test_by_runstate")
        out["test_by_runstate"] = tb.round(4).to_dict("records")
    out["runtime_s"] = round(time.time() - t0, 1)
    report.save_json(out, EXP, "summary")
    return out
