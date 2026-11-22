"""
Đặc trưng có thứ tự và ít phụ thuộc độ dài (thử nghiệm, không đổi bảng đặc trưng chính, không đụng features.py).

Lý do: mean/std/max của cửa sổ trượt 20 lời gọi nén hết thứ tự trong bản ghi, và tổng các cột mean là hàm đơn điệu của
độ dài (exp_validity4). Ở đây tính từ file strace gốc, theo thứ tự dòng của từng Hash:
  ord_n_distinct       số lời gọi (cột Call_*) khác nhau xuất hiện (bán bất biến: tăng chậm theo độ dài)
  ord_entropy          entropy (nat) của phân phối tần suất lời gọi
  ord_entropy_h1/h2    entropy ở nửa đầu / nửa sau
  ord_entropy_shift    |h2 - h1| (mức đổi pha)
  ord_callset_jaccard  độ giống của tập lời gọi nửa đầu và nửa sau
  ord_first_net_frac   vị trí (tỉ lệ so với độ dài) lần đầu xuất hiện socket/connect; NaN nếu không có
  ord_has_net          có socket/connect hay không
Hai phiên bản:
  toàn bộ bản ghi (KHÔNG nhân quả, không dùng được cho phát hiện sớm) và
  tiền tố cố định N = 100 lời gọi đầu (nhân quả; Hash ngắn hơn 100 dùng phần đã có). Phiên bản tiền tố so với bảng đặc trưng
  tiền tố strace_100 (cùng 100 lời gọi đầu) của repo.
LightGBM mặc định, split chính và LOAO giữ lại ARM, x86. Báo ba cách tính điểm, quyết định từ trước khi xem kết quả:
macro-F1 5 lớp, 4 lớp (bỏ Generic), 3 lớp lớn (bỏ Gafgyt và Generic), kèm CI bootstrap.

Kết quả: outputs/results/offline/ordfeat/{features_corr,eval}.csv, summary.json
"""

import os
import time

import duckdb
import numpy as np
import pandas as pd
from scipy.stats import spearmanr
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, features, metrics, report, splits, zoo

EXP = "ordfeat"
N_CI = 500
NET = ("socket", "connect")
PREFIX_N = 100


def _entropy(m: np.ndarray) -> np.ndarray:
    tot = m.sum(axis=1, keepdims=True)
    p = np.divide(m, tot, out=np.zeros_like(m, dtype=float), where=tot > 0)
    with np.errstate(divide="ignore", invalid="ignore"):
        return -np.nansum(np.where(p > 0, p * np.log(p), 0.0), axis=1)


def _arch(arch: str, N=None) -> pd.DataFrame:
    path = cfg.get_arch_paths(arch)["strace"]
    trunc = set(features.truncated_calls())
    calls = [c for c in features._schema(path) if c.startswith(cfg.STRACE_CALL_PREFIX) and c not in trunc]
    net = [c for c in calls if features.semantic_name(c) in NET]
    src = f"read_parquet('{path}', file_row_number=true)"
    lim = f"least(count(*), {int(N)})" if N else "count(*)"
    wh = f"WHERE r.file_row_number - b.s < {int(N)}" if N else ""
    con = duckdb.connect()
    con.sql("SET threads=2")
    con.sql("SET memory_limit='4GB'")
    con.sql("SET preserve_insertion_order=false")
    b_cte = f"WITH b AS (SELECT Hash, min(file_row_number) s, {lim} n FROM {src} GROUP BY Hash)"
    sel = []
    for k, c in enumerate(calls):
        sel.append(f'sum(coalesce(r."{c}", 0)) AS t{k}')
        sel.append(f'sum(CASE WHEN r.file_row_number - b.s < b.n / 2 THEN coalesce(r."{c}", 0) ELSE 0 END) AS h{k}')
    df = con.sql(f"""{b_cte} SELECT r.Hash, any_value(b.n) n, {', '.join(sel)}
                     FROM {src} r JOIN b ON r.Hash = b.Hash {wh} GROUP BY r.Hash""").df()
    K = len(calls)
    T = df[[f"t{k}" for k in range(K)]].to_numpy(dtype=float)
    H1 = df[[f"h{k}" for k in range(K)]].to_numpy(dtype=float)
    H2 = T - H1
    n = df["n"].to_numpy(dtype=float)
    out = pd.DataFrame({"Hash": df["Hash"], "ord_n_distinct": (T > 0).sum(axis=1).astype(float), "ord_entropy": _entropy(T)})
    h1, h2 = _entropy(H1), _entropy(H2)
    two = n >= 2
    out["ord_entropy_h1"] = np.where(two, h1, np.nan)
    out["ord_entropy_h2"] = np.where(two, h2, np.nan)
    out["ord_entropy_shift"] = np.where(two, np.abs(h2 - h1), np.nan)
    a, b_ = H1 > 0, H2 > 0
    union = (a | b_).sum(axis=1)
    out["ord_callset_jaccard"] = np.where(two & (union > 0), (a & b_).sum(axis=1) / np.maximum(union, 1), np.nan)
    if net:
        cond = " + ".join(f'coalesce("{c}", 0)' for c in net)
        fn = con.sql(f"""{b_cte} SELECT r.Hash, min(r.file_row_number - b.s) pos, any_value(b.n) n
                         FROM {src} r JOIN b ON r.Hash = b.Hash WHERE ({cond}) > 0 {('AND r.file_row_number - b.s < ' + str(int(N))) if N else ''}
                         GROUP BY r.Hash""").df()
        fn["ord_first_net_frac"] = fn["pos"] / fn["n"]
        out = out.merge(fn[["Hash", "ord_first_net_frac"]], on="Hash", how="left")
    else:
        out["ord_first_net_frac"] = np.nan
    out["ord_has_net"] = out["ord_first_net_frac"].notna().astype(float)
    return out


def _score(y_true, p, labels):
    r5 = metrics.evaluate(y_true, p, labels)["macro_f1"]
    lo5, hi5 = metrics.bootstrap_ci(y_true, p, n=N_CI, labels=labels)
    l4 = [x for x in labels if x != "Generic"]
    r4 = metrics.evaluate(y_true, p, l4)["macro_f1"]
    lo4, hi4 = metrics.bootstrap_ci(y_true, p, n=N_CI, labels=l4)
    r3 = metrics.major_f1(y_true, p, labels)
    lo3, hi3 = metrics.bootstrap_ci(y_true, p, fn=lambda a, b: metrics.major_f1(a, b, labels), n=N_CI, labels=labels)
    return {"macro_f1_5": r5, "ci5_lo": lo5, "ci5_hi": hi5, "macro_f1_4_khong_Generic": r4, "ci4_lo": lo4, "ci4_hi": hi4,
            "macro_f1_3_lop_lon": r3, "ci3_lo": lo3, "ci3_hi": hi3}


def run() -> dict:
    t0 = time.time()
    res = {}
    with threadpool_limits(limits=cfg.N_JOBS):
        df = data.aligned()
        sub, _ = data.task_frame(df, "family")
        o_full = pd.concat([_arch(a) for a in ("arm", "mips", "mipsel", "x86")], ignore_index=True)
        o_pre = pd.concat([_arch(a, PREFIX_N) for a in ("arm", "mips", "mipsel", "x86")], ignore_index=True)
        print(f"[ordfeat] {len(o_full)} Hash ({time.time() - t0:.0f}s)")
        inv = [c for c in o_full.columns if c != "Hash"]
        m = sub[["Hash", "Arch", "n_strace"]].merge(o_full, on="Hash", how="left")
        mp = sub[["Hash", "Arch", "n_strace"]].merge(o_pre, on="Hash", how="left")
        rows = []
        for tag, mm in (("toàn bộ bản ghi", m), (f"tiền tố {PREFIX_N}", mp)):
            for c in inv:
                r = {"phien_ban": tag, "cot": c}
                for ar in ("ARM", "MIPS", "MIPSEL", "x86"):
                    k = (mm["Arch"] == ar).to_numpy()
                    r[f"rho_n_strace_{ar}"] = spearmanr(mm.loc[k, c], mm.loc[k, "n_strace"], nan_policy="omit")[0]
                rows.append(r)
        corr = pd.DataFrame(rows)
        report.save_csv(corr, EXP, "features_corr")
        res["corr"] = corr.round(3).to_dict("records")

        X, y, info = data.get_xy(df, "family", "all")
        hs = pd.DataFrame({"Hash": info["Hash"]})
        Xi = hs.merge(o_full, on="Hash", how="left")[inv]
        Xp = hs.merge(o_pre, on="Hash", how="left")[inv]
        Xi.index = Xp.index = X.index
        pre = pd.read_parquet(os.path.join(cfg.CACHE_DIR, "prefix", f"strace_{PREFIX_N}.parquet"))
        pc = [c for c in pre.columns if c.startswith("strace_sem_")]
        Xs100 = hs.merge(pre[["Hash"] + pc], on="Hash", how="left")[pc]
        Xs100.index = X.index
        sc = data.feature_columns(sub.columns, "strace:common")
        sets = {"cả ba nguồn (toàn bản ghi, tham chiếu)": X,
                "strace dùng chung (toàn bản ghi)": X[sc],
                "thứ tự, toàn bản ghi (không nhân quả)": Xi,
                "strace dùng chung + thứ tự toàn bản ghi (không nhân quả)": pd.concat([X[sc], Xi], axis=1),
                f"strace tiền tố {PREFIX_N} (nhân quả)": Xs100,
                f"thứ tự tiền tố {PREFIX_N} (nhân quả)": Xp,
                f"strace tiền tố {PREFIX_N} + thứ tự tiền tố (nhân quả)": pd.concat([Xs100, Xp], axis=1)}
        tr, va, te = splits.masks(info["Hash"], splits.get_split(df))
        evals = [("split chính", tr, te)]
        for ar in ("ARM", "x86"):
            tr2, _, te2 = splits.masks(info["Hash"], splits.loao(df, ar))
            evals.append((f"LOAO giữ lại {ar}", tr2, te2))
        out_rows = []
        for ev, trm, tem in evals:
            for nm, Xs in sets.items():
                mdl = zoo.build("lgbm").fit(Xs[trm], y[trm])
                p = mdl.predict(Xs[tem])
                labels = sorted(set(y[tem]) & set(y[trm]))
                sc_ = _score(y[tem], p, labels)
                bn = y[tem] == "Benign"
                out_rows.append({"eval": ev, "bo_dac_trung": nm, "n_features": Xs.shape[1], **sc_,
                                 "benign_bao_nham": float((p[bn] != "Benign").mean()) if bn.any() else float("nan")})
                print(f"[ordfeat] {ev} | {nm}: 5 lớp {sc_['macro_f1_5']:.3f}, 4 lớp {sc_['macro_f1_4_khong_Generic']:.3f}, 3 lớp {sc_['macro_f1_3_lop_lon']:.3f}")
        ev_df = pd.DataFrame(out_rows)
        report.save_csv(ev_df, EXP, "eval")
        res["eval"] = ev_df.round(4).to_dict("records")
    res["runtime_s"] = round(time.time() - t0, 1)
    report.save_json(res, EXP, "summary")
    return res
