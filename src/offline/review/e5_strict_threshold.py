"""Phản biện E5: tỉ lệ chặn nhầm khi τ = điểm lành tính cao nhất trên val (FPR val = 0) thay cho ngân sách FPR 1%.
Dùng lại hàm của exp_response (không sửa file đó); chỉ đọc split_offline.json."""
import os
import sys; sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../.."))
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../outputs/results/offline/review")
import numpy as np
from offline import data, splits, zoo, exp_response as R
base = data.aligned(); split = splits.get_split(base)
nst = base.set_index("Hash")["n_strace"]
for task in ("mirai",):
    info, S, tl, ta, tab = R._scores(base, split, task)
    n = nst.loc[info["Hash"]].to_numpy(); chk = R._checks(n)
    # strict tau: refit to get val max; reuse models by recomputing
    strict = []
    for N in R.GRID:
        X, y, inf = data.get_xy(data.with_prefix(base, {"strace": N}), task, "strace")
        tr, va, te = splits.masks(inf["Hash"], split)
        m = zoo.build("lgbm", **R.LGBM_KW).fit(X[tr], y[tr])
        strict.append(m.proba(X[va], "Mirai")[y[va] == "Benign"].max())
    strict = np.array(strict)
    mal = (info["MalwareFamily"] != "Benign").to_numpy()
    rows = []
    for k, mw in R.POLICIES:
        lv = np.array([R._replay(S[h], strict, strict, chk[h], k, mw)[0] for h in range(len(info))])
        lv0 = np.array([R._replay(S[h], tl, ta, chk[h], k, mw)[0] for h in range(len(info))])
        rows.append({"task": task, "policy": f"{k}/{mw}",
                     "chan_ma_doc_goc": (lv0[mal] >= 3).mean(), "chan_ma_doc_nghiem": (lv[mal] >= 3).mean(),
                     "chan_nham_goc": int((lv0[~mal] >= 3).sum()), "chan_nham_nghiem": int((lv[~mal] >= 3).sum()),
                     "n_lanh_tinh": int((~mal).sum())})
        print(rows[-1])
    import pandas as pd
    pd.DataFrame(rows).to_csv(os.path.join(OUT, "e5_strict_threshold.csv"), index=False)
