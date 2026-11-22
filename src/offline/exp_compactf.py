"""
Mô hình gọn trên bộ đặc trưng nền F (276 cột strace dùng chung, không SAR, không PCAP, không chọn K).

Bộ F không có bước chọn cột, nên "gọn" ở đây chỉ còn là cấu hình mô hình (số cây, độ sâu). Quy trình giống exp_select bước 5-6:
  1. Chọn cấu hình gọn trên VALIDATION: lưới {50, 100, 300 cây} x {sâu 4, sâu 8}; chọn cấu hình nhỏ nhất (KB) có macro-F1 kiểm định
     không thấp hơn giá trị tốt nhất quá TOL = 0,01 (cùng quy tắc exp_select; dung sai này nhỏ hơn nhiễu kiểm định ~0,04, nên chỉ để giữ
     tính tương thích, đã ghi trong báo cáo).
  2. Mở TEST để so thiết kế 2 x 2: {bộ F, đầy đủ 1.558 cột sau bước lọc ban đầu} x {50 cây sâu 4, 300 cây sâu 8}, kèm cấu hình gọn đã chọn:
     macro-F1 5 lớp / 4 lớp (không Generic) / 3 lớp lớn, khoảng tin cậy theo Hash và theo cụm strace_sig, MCC, log-loss, Brier, ECE(Mirai),
     kích thước và độ trễ (Python, máy trạm).
  3. LOAO bốn kiến trúc cho bộ F với cấu hình gọn đã chọn và với 300 cây sâu 8 (cột cố định, không có bước chọn nên không lạc quan).
Chạy: cd src && python -m offline.exp_compactf
Kết quả: outputs/results/offline/compactf/{compact_grid,test_2x2,loao,summary}.csv|json
"""

import json
import time

import numpy as np
import pandas as pd
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, metrics, report, splits, zoo
from offline import exp_select as S
from offline.exp_chooseset import _cluster_ci

EXP = "compactf"
N_CI = 500
TOL = S.TOL
ARCHS = ("ARM", "MIPS", "MIPSEL", "x86")


def _lat(m, Xs, n=150):
    ts = []
    for q in range(min(n, len(Xs))):
        t = time.perf_counter()
        m.predict(Xs.iloc[[q]])
        ts.append((time.perf_counter() - t) * 1e3)
    return {"lat_p50_ms": float(np.percentile(ts, 50)), "lat_p95_ms": float(np.percentile(ts, 95)), "lat_p99_ms": float(np.percentile(ts, 99))}


def _test_metrics(m, Xte, yte, ytr, groups_te):
    pr = np.clip(m.predict_proba(Xte), 1e-15, 1)
    cls = list(m.classes_)
    p = np.array(cls)[pr.argmax(1)]
    labs = sorted(set(yte) & set(ytr))
    r = metrics.evaluate(yte, p, labs)
    lo, hi = metrics.bootstrap_ci(yte, p, n=N_CI, labels=labs)
    cl = _cluster_ci(yte, p, groups_te, labs)
    l4 = [x for x in labs if x != "Generic"]
    tcode = np.array([cls.index(v) for v in yte])
    onehot = np.eye(len(cls))[tcode]
    ll = float(-np.log(pr[np.arange(len(tcode)), tcode]).mean())
    brier = float(((pr - onehot) ** 2).sum(1).mean())
    pm, ym = pr[:, cls.index("Mirai")], (yte == "Mirai").astype(float)
    bins = np.minimum((pm * 10).astype(int), 9)
    ece = float(sum(abs(pm[bins == b].mean() - ym[bins == b].mean()) * (bins == b).mean() for b in range(10) if (bins == b).any()))
    return {"macro_f1": r["macro_f1"], "ci_lo": lo, "ci_hi": hi, "cl_lo5": cl[5][0], "cl_hi5": cl[5][1],
            "macro_f1_4": metrics.evaluate(yte, p, l4)["macro_f1"], "cl_lo4": cl[4][0], "cl_hi4": cl[4][1],
            "macro_f1_3": metrics.major_f1(yte, p, labs), "cl_lo3": cl[3][0], "cl_hi3": cl[3][1],
            "mcc": r["mcc"], "log_loss": ll, "brier": brier, "ece_mirai": ece}


def run() -> dict:
    t0 = time.time()
    out = {}
    with threadpool_limits(limits=cfg.N_JOBS):
        df = data.aligned()
        sub, _ = data.task_frame(df, "family")
        X, y, info = data.get_xy(df, "family", "all")
        sig_map = dict(zip(sub["Hash"], sub["strace_sig"]))
        groups = np.array([sig_map[h] for h in info["Hash"]])
        tr, va, te = splits.masks(info["Hash"], splits.get_split(df))
        F = [c for c in data.feature_columns(df.columns, "strace:common") if c in X.columns]
        keep = list(S._informative(X[tr]))
        labels = sorted(set(y))
        print(f"[compactf] F {len(F)} cột; đầy đủ sau lọc {len(keep)} cột")

        # ---- 1. cấu hình gọn chọn trên validation (chỉ nhìn train + val)
        rows = []
        for n_est in (50, 100, 300):
            for depth in (4, 8):
                m = zoo.build("lgbm", n_estimators=n_est, max_depth=depth).fit(X[F][tr], y[tr])
                rows.append({"config": f"{n_est} cây, sâu {depth}", "n_estimators": n_est, "max_depth": depth,
                             "val_macro_f1": S._f1(y[va], m.predict(X[F][va]), labels), "size_kb": m.size_bytes() / 1024, **S._latency(m, X[F][va])})
                print(f"[compactf] lưới {rows[-1]['config']}: val {rows[-1]['val_macro_f1']:.3f} {rows[-1]['size_kb']:.0f} KB")
        grid = pd.DataFrame(rows)
        ok = grid[grid["val_macro_f1"] >= grid["val_macro_f1"].max() - TOL]
        best = ok.sort_values("size_kb").iloc[0]
        report.save_csv(grid, EXP, "compact_grid")
        chosen = {"n_estimators": int(best["n_estimators"]), "max_depth": int(best["max_depth"])}
        out["chosen_config"] = {**chosen, "config": best["config"], "val_macro_f1": float(best["val_macro_f1"])}
        print(f"[compactf] cấu hình gọn chọn trên kiểm định: {best['config']}")

        # ---- 2. thiết kế 2 x 2 + cấu hình gọn đã chọn, trên test
        specs = [("Bộ F (276 cột)", F, "50 cây, sâu 4", {"n_estimators": 50, "max_depth": 4}),
                 ("Bộ F (276 cột)", F, "300 cây, sâu 8", {}),
                 (f"Đầy đủ ({len(keep)} cột)", keep, "50 cây, sâu 4", {"n_estimators": 50, "max_depth": 4}),
                 (f"Đầy đủ ({len(keep)} cột)", keep, "300 cây, sâu 8", {})]
        if (chosen["n_estimators"], chosen["max_depth"]) not in {(50, 4), (300, 8)}:
            specs.append(("Bộ F (276 cột)", F, best["config"] + " (gọn đã chọn)", chosen))
        rows = []
        for fn, cols, cn, kw in specs:
            m = zoo.build("lgbm", **kw).fit(X[cols][tr], y[tr])
            r = _test_metrics(m, X[cols][te], y[te], y[tr], groups[te])
            rows.append({"bo_cot": fn, "cau_hinh": cn, "n_features": len(cols), "size_kb": m.size_bytes() / 1024, **r, **_lat(m, X[cols][te])})
            print(f"[compactf] test {fn} | {cn}: macro-F1 {r['macro_f1']:.3f} log-loss {r['log_loss']:.4f} ({time.time() - t0:.0f}s)")
        report.save_csv(pd.DataFrame(rows), EXP, "test_2x2")

        # ---- 3. LOAO với bộ F, cấu hình gọn đã chọn và 300 cây sâu 8
        rows = []
        for cn, kw in ((f"{best['config']} (gọn đã chọn)", chosen), ("300 cây, sâu 8", {})):
            for a in ARCHS:
                trm, _, tem = splits.masks(info["Hash"], splits.loao(df, a))
                m = zoo.build("lgbm", **kw).fit(X[F][trm], y[trm])
                p = m.predict(X[F][tem])
                labs = sorted(set(y[tem]) & set(y[trm]))
                r = metrics.evaluate(y[tem], p, labs)
                cl = _cluster_ci(y[tem], p, groups[tem], labs)
                bn = y[tem] == "Benign"
                rows.append({"cau_hinh": cn, "giu_lai": a, "macro_f1": r["macro_f1"], "cl_lo5": cl[5][0], "cl_hi5": cl[5][1],
                             "macro_f1_4": metrics.evaluate(y[tem], p, [x for x in labs if x != "Generic"])["macro_f1"],
                             "macro_f1_3": metrics.major_f1(y[tem], p, labs), "mcc": r["mcc"],
                             "benign_bao_nham": float((p[bn] != "Benign").mean()) if bn.any() else float("nan")})
                print(f"[compactf] LOAO {a} | {cn}: {r['macro_f1']:.3f}")
        report.save_csv(pd.DataFrame(rows), EXP, "loao")
    out["runtime_s"] = round(time.time() - t0, 1)
    report.save_json(out, EXP, "summary")
    return out


if __name__ == "__main__":
    print(json.dumps(run(), ensure_ascii=False, default=str)[:1500])
