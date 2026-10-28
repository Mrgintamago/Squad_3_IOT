"""B2: gộp đặc trưng theo lượt (trung bình cửa sổ, bỏ số cửa sổ = độ dài lượt) → HGB, AUC lành / độc.
5-fold phân tầng + bỏ 1 chip (chip đó làm tập kiểm). Đợt INetSim và đợt đêm cô lập, mỗi nguồn riêng."""
import glob, json, os, warnings
from datetime import datetime
import numpy as np, pandas as pd
from sklearn.ensemble import RandomForestClassifier
from sklearn.metrics import roc_auc_score
from sklearn.model_selection import StratifiedKFold, cross_val_predict

warnings.filterwarnings("ignore")
P = "D:/DATN/Squad_3_IOC/emu/sandbox/sandbox_pull/20261026_072450"
T = datetime.fromisoformat
BATCH = {"INetSim": (T("2026-10-25T20:41"), T("2026-10-26T03:16")), "cô lập (đêm)": (T("2026-10-25T02:13"), T("2026-10-25T07:58"))}

rows = {k: {"strace": [], "sar": [], "pcap": []} for k in BATCH}
for f in glob.glob(f"{P}/runs/*/*/run.json"):
    r = json.load(open(f, encoding="utf-8"))
    if r.get("status") != "done" or not r.get("started") or not r.get("convert"):
        continue
    s = T(r["started"])
    b = next((k for k, (a, e) in BATCH.items() if a <= s < e), None)
    if not b:
        continue
    y = 0 if r["kind"] == "benign" else 1
    d = os.path.dirname(f)
    for src in ("strace", "sar", "pcap"):
        p = f"{d}/features/{src}.parquet"
        if not os.path.isfile(p):
            continue
        x = pd.read_parquet(p).select_dtypes("number").drop(columns=["timestamp", "interval"], errors="ignore")
        if x.empty:
            continue
        m = x.mean()
        m["_y"], m["_chip"] = y, r["chip"]
        rows[b][src].append(m)

for b, srcs in rows.items():
    print(f"\n## {b}")
    for src, lst in srcs.items():
        df = pd.DataFrame(lst)
        y = df.pop("_y").astype(int).values; chip = df.pop("_chip").values
        df = df.dropna(axis=1, how="all"); df = df.loc[:, df.nunique() > 1]
        X = np.clip(df.replace([np.inf, -np.inf], np.nan).fillna(-1).values.astype(float), -1e30, 1e30)
        clf = RandomForestClassifier(n_estimators=300, random_state=0, n_jobs=-1)
        pr = cross_val_predict(clf, X, y, cv=StratifiedKFold(5, shuffle=True, random_state=0), method="predict_proba")[:, 1]
        out = [f"{src}: n={len(y)} (lành {int((y == 0).sum())}, độc {int(y.sum())}) 5-fold AUC {roc_auc_score(y, pr):.3f}"]
        for c in ("arm", "mips", "mipsel", "x86"):
            te = chip == c
            if len(set(y[te])) < 2 or len(set(y[~te])) < 2:
                out.append(f"bỏ {c}: -"); continue
            clf.fit(X[~te], y[~te])
            out.append(f"bỏ {c}: {roc_auc_score(y[te], clf.predict_proba(X[te])[:, 1]):.3f}")
        print(" | ".join(out))
