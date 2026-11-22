"""
Độ ổn định của xếp hạng SHAP theo bootstrap dữ liệu huấn luyện (bổ sung cho exp_explain).

exp_explain so top-20 giữa các PHƯƠNG PHÁP (Jaccard 0,21-0,33) và giữa các KIẾN TRÚC (0,05-0,18, nền nhiễu 0,14-0,21).
Ở đây đo phần nhiễu của chính SHAP: huấn luyện B mô hình LightGBM (cấu hình như mô hình chính) trên B mẫu bootstrap PHÂN TẦNG
của tập huấn luyện (lấy lại trong từng lớp, giữ nguyên số mẫu mỗi lớp), tính SHAP cân bằng theo lớp trên CÙNG một mẫu test cố định
(như exp_explain), rồi so top-K giữa các bản sao. Seed LightGBM không có tác dụng (không lấy mẫu con), nên nhiễu này chỉ đến từ dữ liệu.

Kết quả: outputs/results/offline/shapstab/{freq,pairwise,replicates}.csv, summary.json
  freq.csv       tần suất mỗi đặc trưng nằm trong top-K qua B bản sao, thêm hạng trong mô hình chính (exp_explain)
  pairwise.csv   Jaccard top-K và Spearman toàn bộ vector độ quan trọng giữa từng cặp bản sao
"""

import time

import numpy as np
import pandas as pd
from scipy.stats import spearmanr
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, report, splits, zoo
from offline.exp_explain import SHAP_ROWS, _jaccard, _per_class, _sample, _shap_values, _top

EXP = "shapstab"
B = 8
TOPS = (10, 20)


def _boot_idx(y, rng):
    idx = []
    for c in np.unique(y):
        ids = np.flatnonzero(y == c)
        idx += list(rng.choice(ids, len(ids), replace=True))
    return np.array(idx)


def run() -> dict:
    t0 = time.time()
    with threadpool_limits(limits=cfg.N_JOBS):
        df = data.aligned()
        split = splits.get_split(df)
        X, y, info = data.get_xy(df, "family", "all")
        tr, va, te = splits.masks(info["Hash"], split)
        Xtr, ytr, Xte, yte = X[tr].reset_index(drop=True), y[tr], X[te].reset_index(drop=True), y[te]
        idx = _sample(Xte, yte, SHAP_ROWS)
        Xs, ys = Xte.iloc[idx], yte[idx]
        rng = np.random.default_rng(cfg.OFFLINE_SEED)
        imps = []
        for b in range(B):
            t = time.time()
            bi = _boot_idx(ytr, rng)
            m = zoo.build("lgbm").fit(Xtr.iloc[bi], ytr[bi])
            pc = _per_class(_shap_values(m, Xs), ys, m.classes_, X.columns)
            imps.append(pc["balanced"].rename(f"b{b}"))
            print(f"[shapstab] bản sao {b + 1}/{B} ({time.time() - t:.0f}s)")
        imp = pd.concat(imps, axis=1)
        main = pd.read_csv(f"{cfg.OFFLINE_RESULTS_DIR}/explain/global_top.csv").set_index("feature")["shap_balanced"]
        rows = []
        for i in range(B):
            for j in range(i + 1, B):
                r = {"a": i, "b": j, "spearman_all": spearmanr(imp.iloc[:, i], imp.iloc[:, j])[0]}
                for k in TOPS:
                    r[f"jaccard_top{k}"] = _jaccard(_top(imp.iloc[:, i], k), _top(imp.iloc[:, j], k))
                rows.append(r)
        pw = pd.DataFrame(rows)
        K = 20
        freq = pd.Series([f for c in imp for f in _top(imp[c], K)]).value_counts() / B
        fr = freq.rename_axis("feature").reset_index(name=f"freq_top{K}")
        fr["rank_main"] = fr["feature"].map(main.rank(ascending=False, method="min"))
        fr["mean_shap_boot"] = fr["feature"].map(imp.mean(axis=1))
        fr["sd_shap_boot"] = fr["feature"].map(imp.std(axis=1))
        fr["cv"] = fr["sd_shap_boot"] / fr["mean_shap_boot"]
        top_main = list(main.sort_values(ascending=False).index[:K])
        vs_main = [_jaccard(_top(imp[c], K), top_main) for c in imp]
    report.save_csv(fr, EXP, "freq")
    report.save_csv(pw, EXP, "pairwise")
    report.save_csv(imp.rename_axis("feature").reset_index(), EXP, "replicates")
    out = {"B": B, "n_shap_rows": int(len(idx)),
           "jaccard_top10_mean": float(pw["jaccard_top10"].mean()), "jaccard_top10_min": float(pw["jaccard_top10"].min()),
           "jaccard_top20_mean": float(pw["jaccard_top20"].mean()), "jaccard_top20_min": float(pw["jaccard_top20"].min()),
           "spearman_all_mean": float(pw["spearman_all"].mean()),
           "jaccard_top20_vs_main_mean": float(np.mean(vs_main)),
           "n_in_top20_all_replicates": int((freq == 1.0).sum()), "n_in_top20_ge_half": int((freq >= 0.5).sum()),
           "top10_main_freq": {f: float(freq.get(f, 0)) for f in top_main[:10]},
           "runtime_s": round(time.time() - t0, 1),
           "caveats": ["Bootstrap có hoàn lại trong từng lớp; Gafgyt/Generic chỉ 38/29 Hash train nên bản sao rất khác nhau ở các lớp này.",
                       "SHAP trên cùng mẫu test cố định (exp_explain); cấu hình LightGBM như mô hình chính (300 cây, sâu 8)."]}
    report.save_json(out, EXP, "summary")
    return out
