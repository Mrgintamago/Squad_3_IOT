"""Phản biện: macro-F1 test family (lgbm mặc định, 'all') dao động bao nhiêu khi chia lại train/val/test?
Dùng splits.make_split(seed) trong bộ nhớ - KHÔNG ghi đè split_offline.json."""
import os
import sys; sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../.."))
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../outputs/results/offline/review")
import pandas as pd
from threadpoolctl import threadpool_limits
from offline import data, splits, zoo, metrics
df = data.aligned()
X, y, info = data.get_xy(df, "family", "all")
rows = []
with threadpool_limits(2):
    for seed in [42, 1, 2, 3, 4, 5, 6, 7]:
        sp = splits.make_split(df, seed=seed)
        tr, va, te = splits.masks(info["Hash"], sp)
        m = zoo.build("lgbm").fit(X[tr], y[tr])
        p = m.predict(X[te]); labels = sorted(set(y[tr]))
        r = metrics.evaluate(y[te], p, labels)
        rows.append({"seed": seed, "macro_f1": r["macro_f1"], "mcc": r["mcc"],
                     **{f"f1_{k}": v["f1"] for k, v in r["per_class"].items()},
                     **{f"n_{k}": v["support"] for k, v in r["per_class"].items()}})
        print(rows[-1], flush=True)
t = pd.DataFrame(rows); t.to_csv(os.path.join(OUT, "split_variance.csv"), index=False)
print(t[["macro_f1", "mcc", "f1_Gafgyt", "f1_Generic", "f1_DarkNexus"]].describe().round(4))
