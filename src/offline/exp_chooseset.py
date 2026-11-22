"""
Chọn bộ đặc trưng khuyến nghị bằng quy tắc đặt ra TRƯỚC khi xem kết quả.

Ứng viên (LightGBM mặc định, đánh giá split chính và LOAO bốn kiến trúc):
  A  K* = 100 gốc (offline/select)                      - cột cố định
  B  K* = 100 chọn trên cột đã lọc archinv              - cột cố định (offline_archinv/select)
  C  K* gốc bỏ SAR (strace + pcap)                      - cột cố định
  E  B bỏ SAR                                           - cột cố định
  D  top-100 theo gain trên strace + pcap               - chọn lại TRONG từng lần giữ lại (không lạc quan) và trên train ở split chính
  F  strace dùng chung (tham chiếu, 276 cột)
Quy tắc: (1) loại ứng viên có macro-F1 split chính thấp hơn ứng viên tốt nhất quá 0,05; (2) trong số còn lại chọn bộ có macro-F1 LOAO
thấp nhất (trường hợp xấu nhất trong 4 kiến trúc) cao nhất; (3) nếu hai bộ chênh nhau dưới 0,02 thì ưu tiên bộ không cần dữ liệu
không nhãn của kiến trúc đích, rồi bộ ít cột hơn. Các bộ cột cố định (A, B, C, E) lạc quan vì được chọn khi đã thấy mọi kiến trúc;
D là phép đo trung thực nhưng chỉ cho cách chọn, không cho một danh sách cố định.

Bổ sung sau phản biện (không đổi kết quả chọn chính, chỉ thêm cột và bảng):
  - Khoảng tin cậy theo CỤM strace_sig (cluster bootstrap): 69% Hash ARM có bản ghi strace giống hệt, nên bootstrap theo Hash coi các
    bản sao là độc lập và cho khoảng tin cậy quá hẹp. Cột cl_lo*/cl_hi*.
  - Thêm macro-F1 4 lớp (không Generic) và 3 lớp lớn (bỏ Gafgyt, Generic) vào mọi dòng.
  - rule_robustness.csv: áp lại quy tắc cho từng thước đo (5, 4, 3 lớp), có và không cho F dự thi, với ngưỡng loại 0,05; 0,10; không loại.
  - Kiểm tra B và D có cột và dự đoán giống nhau ở split chính hay không (hai dòng này trùng đến 4 chữ số trong lần chạy đầu).
Chưa chạy thử sau lần sửa này trong môi trường viết mã (pandas bị chặn); chỉ đã kiểm cú pháp.

Kết quả: outputs/results/offline/final_features/{comparison.csv,rule_robustness.csv,final_features.json}
"""

import json
import os
import time

import numpy as np
import pandas as pd
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, metrics, report, splits, zoo

EXP = "final_features"
N_CI = 500
ARCHS = ("ARM", "MIPS", "MIPSEL", "x86")
TOPK = 100
NEED_TARGET = {"B: K* trên cột lọc archinv (100)": True, "E: B bỏ SAR": True}
METRIC_COLS = {"5 lớp": "macro_f1", "4 lớp (không Generic)": "macro_f1_4", "3 lớp lớn": "macro_f1_3"}


def _wmacro(yt_c, yp_c, w, k, cls):
    """macro-F1 có trọng số w trên các lớp cls (mã 0..k-1; mã k = nhãn ngoài danh sách, chỉ góp vào fp/fn)."""
    m = np.bincount(yt_c * (k + 1) + yp_c, weights=w, minlength=(k + 1) ** 2).reshape(k + 1, k + 1)
    tp = np.diag(m)[:k]
    den = m[:, :k].sum(axis=0) + m[:k, :].sum(axis=1)
    f = np.divide(2.0 * tp, den, out=np.zeros(k), where=den > 0)
    return float(np.mean(f[cls]))


def _cluster_ci(yt, yp, groups, labels, n=N_CI, seed=cfg.OFFLINE_SEED):
    """Khoảng tin cậy 95% theo cụm: lấy lại có hoàn lại các NHÓM (strace_sig), mọi Hash của nhóm đi cùng nhau.
    Trả về {5, 4, 3} -> (thấp, cao); 3 lớp lớn là NaN nếu không có lớp hiếm (cùng quy ước metrics.major_f1)."""
    yt, yp = np.asarray(yt, dtype=object), np.asarray(yp, dtype=object)
    k = len(labels)
    code = {l: i for i, l in enumerate(labels)}
    yt_c = np.array([code.get(v, k) for v in yt])
    yp_c = np.array([code.get(v, k) for v in yp])
    major = [l for l in labels if l not in metrics.RARE]
    k3 = len(major)
    code3 = {l: i for i, l in enumerate(major)}
    yt3 = np.array([code3.get(v, k3) for v in yt])
    yp3 = np.array([code3.get(v, k3) for v in yp])
    keep3 = np.isin(yt, major).astype(float)
    use3 = 0 < k3 < k and keep3.sum() > 0
    _, gid = np.unique(np.asarray(groups), return_inverse=True)
    G = int(gid.max()) + 1
    cls5 = np.arange(k)
    cls4 = np.array([i for l, i in code.items() if l != "Generic"])
    rng = np.random.default_rng(seed)
    v5, v4, v3 = [], [], []
    for _ in range(n):
        cnt = np.bincount(rng.integers(0, G, size=G), minlength=G).astype(float)
        w = cnt[gid]
        v5.append(_wmacro(yt_c, yp_c, w, k, cls5))
        v4.append(_wmacro(yt_c, yp_c, w, k, cls4))
        if use3:
            v3.append(_wmacro(yt3, yp3, w * keep3, k3, np.arange(k3)))

    def pct(v):
        return (float(np.percentile(v, 2.5)), float(np.percentile(v, 97.5))) if v else (float("nan"), float("nan"))
    return {5: pct(v5), 4: pct(v4), 3: pct(v3)}


def _fit(X, y, trm, tem, cols, groups):
    mdl = zoo.build("lgbm").fit(X[cols][trm], y[trm])
    p = mdl.predict(X[cols][tem])
    labels = sorted(set(y[tem]) & set(y[trm]))
    r = metrics.evaluate(y[tem], p, labels)
    lo, hi = metrics.bootstrap_ci(y[tem], p, n=N_CI, labels=labels)
    l4 = [x for x in labels if x != "Generic"]
    r4 = metrics.evaluate(y[tem], p, l4)["macro_f1"]
    r3 = metrics.major_f1(y[tem], p, labels)
    cl = _cluster_ci(y[tem], p, np.asarray(groups)[np.asarray(tem)], labels)
    bn = y[tem] == "Benign"
    return mdl, {"macro_f1": r["macro_f1"], "ci_lo": lo, "ci_hi": hi, "mcc": r["mcc"],
                 "benign_bao_nham": float((p[bn] != "Benign").mean()) if bn.any() else float("nan"),
                 "macro_f1_4": r4, "macro_f1_3": r3,
                 "cl_lo5": cl[5][0], "cl_hi5": cl[5][1], "cl_lo4": cl[4][0], "cl_hi4": cl[4][1],
                 "cl_lo3": cl[3][0], "cl_hi3": cl[3][1]}, p


def _rule(cmp_, col, include_f, gate):
    """Áp quy tắc (1)-(3) cho thước đo col. gate=None: bỏ ràng buộc (1). Trả None nếu không còn ứng viên."""
    main_rows = cmp_[cmp_["eval"] == "split chính"].set_index("bo")
    main = main_rows[col]
    worst = cmp_[cmp_["eval"].str.startswith("LOAO")].groupby("bo")[col].min()
    cand = [b for b in main.index
            if (gate is None or main[b] >= main.max() - gate) and (include_f or not b.startswith("F:"))]
    if not cand:
        return None
    best = max(cand, key=lambda b: worst[b])
    near = [b for b in cand if worst[b] >= worst[best] - 0.02]
    near.sort(key=lambda b: (NEED_TARGET.get(b, False), main_rows.loc[b, "n_features"]))
    return {"ung_vien": cand, "tot_nhat_xau_nhat": best, "duoc_chon": near[0]}


def run() -> dict:
    t0 = time.time()
    base = os.path.dirname(cfg.OFFLINE_RESULTS_DIR)
    rd = lambda sub: json.load(open(os.path.join(base, sub, "select", "selected_features.json"), encoding="utf-8"))["selected_features"]  # noqa: E731
    with threadpool_limits(limits=cfg.N_JOBS):
        df = data.aligned()
        sub, _ = data.task_frame(df, "family")
        X, y, info = data.get_xy(df, "family", "all")
        sig_map = dict(zip(sub["Hash"], sub["strace_sig"]))
        groups = np.array([sig_map[h] for h in info["Hash"]])
        allc = list(X.columns)
        ok = lambda cs: [c for c in cs if c in X.columns]  # noqa: E731
        A, B = ok(rd("offline")), ok(rd("offline_archinv"))
        C = [c for c in A if not c.startswith("sar_")]
        E = [c for c in B if not c.startswith("sar_")]
        F = data.feature_columns(df.columns, "strace:common")
        fixed = {"A: K* gốc (100)": A, "B: K* trên cột lọc archinv (100)": B, "C: K* gốc bỏ SAR": C, "E: B bỏ SAR": E, "F: strace dùng chung (tham chiếu)": F}
        nosar = [c for c in allc if not c.startswith("sar_")]
        tr, va, te = splits.masks(info["Hash"], splits.get_split(df))
        folds = {a: (lambda m: (m[0], m[2]))(splits.masks(info["Hash"], splits.loao(df, a))) for a in ARCHS}
        rows = []
        preds_main = {}
        for nm, cols in fixed.items():
            _, r, p = _fit(X, y, tr, te, cols, groups)
            preds_main[nm] = p
            rows.append({"bo": nm, "kieu_chon": "cột cố định", "eval": "split chính", "n_features": len(cols), **r})
            for a, (trm, tem) in folds.items():
                _, r, _ = _fit(X, y, trm, tem, cols, groups)
                rows.append({"bo": nm, "kieu_chon": "cột cố định", "eval": f"LOAO {a}", "n_features": len(cols), **r})
            print(f"[final_features] {nm} xong ({time.time() - t0:.0f}s)")
        nmD = f"D: top-{TOPK} gain trên strace + pcap, chọn lại"
        m0 = zoo.build("lgbm").fit(X[nosar][tr], y[tr])
        g0 = pd.Series(m0.booster.booster_.feature_importance(importance_type="gain"), index=nosar).sort_values(ascending=False)
        colsD = g0.index[:TOPK].tolist()
        _, r, p = _fit(X, y, tr, te, colsD, groups)
        preds_main[nmD] = p
        rows.append({"bo": nmD, "kieu_chon": "chọn lại trong từng lần", "eval": "split chính", "n_features": TOPK, **r})
        for a, (trm, tem) in folds.items():
            m = zoo.build("lgbm").fit(X[nosar][trm], y[trm])
            g = pd.Series(m.booster.booster_.feature_importance(importance_type="gain"), index=nosar).sort_values(ascending=False)
            _, r, _ = _fit(X, y, trm, tem, g.index[:TOPK].tolist(), groups)
            rows.append({"bo": nmD, "kieu_chon": "chọn lại trong từng lần", "eval": f"LOAO {a}", "n_features": TOPK, **r})
        cmp_ = pd.DataFrame(rows)
        report.save_csv(cmp_, EXP, "comparison")

        # ---- kiểm tra B và D ở split chính
        nmB = "B: K* trên cột lọc archinv (100)"
        pB, pD = np.asarray(preds_main[nmB], dtype=object), np.asarray(preds_main[nmD], dtype=object)
        b_vs_d = {"so_cot_trung": int(len(set(B) & set(colsD))), "n_cot_B": len(B), "n_cot_D": len(colsD),
                  "ti_le_du_doan_giong_nhau": float(np.mean(pB == pD)), "so_du_doan_khac_nhau": int(np.sum(pB != pD)),
                  "n_test": int(len(pB))}
        print(f"[final_features] B so với D ở split chính: {b_vs_d}")

        # ---- quy tắc chọn (bản chính, như trước)
        main = cmp_[cmp_["eval"] == "split chính"].set_index("bo")["macro_f1"]
        worst = cmp_[cmp_["eval"].str.startswith("LOAO")].groupby("bo")["macro_f1"].min()
        mean_ = cmp_[cmp_["eval"].str.startswith("LOAO")].groupby("bo")["macro_f1"].mean()
        res = _rule(cmp_, "macro_f1", include_f=False, gate=0.05)
        cand, best, pick = res["ung_vien"], res["tot_nhat_xau_nhat"], res["duoc_chon"]
        summ = pd.DataFrame({"macro_f1_split_chinh": main, "macro_f1_LOAO_xau_nhat": worst, "macro_f1_LOAO_trung_binh": mean_}).round(4)
        print(summ.to_string())
        print(f"[final_features] ứng viên đạt ràng buộc split chính: {cand}; tốt nhất theo trường hợp xấu nhất: {best}; chọn: {pick}")

        # ---- độ bền của quy tắc: thước đo x cho F dự thi x ngưỡng loại
        rob = []
        for mname, col in METRIC_COLS.items():
            for inc in (False, True):
                for gate in (0.05, 0.10, None):
                    rr = _rule(cmp_, col, inc, gate)
                    rob.append({"thuoc_do": mname, "cho_F_du_thi": inc, "nguong_loai_split_chinh": gate if gate is not None else "không loại",
                                "duoc_chon": rr["duoc_chon"] if rr else None, "tot_nhat_xau_nhat": rr["tot_nhat_xau_nhat"] if rr else None,
                                "ung_vien": "; ".join(rr["ung_vien"]) if rr else ""})
        rob = pd.DataFrame(rob)
        report.save_csv(rob, EXP, "rule_robustness")
        print(rob[["thuoc_do", "cho_F_du_thi", "nguong_loai_split_chinh", "duoc_chon"]].to_string())

        chosen = fixed.get(pick)
        out = {"quy_tac": __doc__.split("Quy tắc:")[1].split("Bổ sung sau phản biện")[0].strip(), "bang_tong_hop": summ.reset_index().to_dict("records"),
               "ung_vien_dat_rang_buoc": cand, "tot_nhat_xau_nhat": best, "duoc_chon": pick,
               "luu_y": "Bộ cột cố định lạc quan vì được chọn khi đã thấy mọi kiến trúc; D chỉ cho cách chọn.",
               "B_so_voi_D_split_chinh": b_vs_d, "do_ben_quy_tac": rob.to_dict("records")}
        if chosen is not None:
            out["features"] = chosen
            out["n_features"] = len(chosen)
        report.save_json(out, EXP, "final_features")
    out["runtime_s"] = round(time.time() - t0, 1)
    return out
