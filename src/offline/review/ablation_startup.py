"""Phản biện E1/E5: Mirai vs Benign trên STRACE còn tách được không khi mô hình KHÔNG thấy phần khởi động?
Đặc trưng = mean/std/max số đếm syscall (tên đã gộp) trên các dòng [S, S+N) (dòng k = cửa sổ 20 syscall
kết thúc ở syscall k, nên S=21 không còn chứa syscall 0-1). Biến thể no_tls bỏ thêm cột set_thread_area/set_tls.
Train trên train-split, τ trên val (FPR lành tính <= 1%), báo cáo test. Chỉ chấm Hash có > S dòng.
Chạy: python ablation_startup.py 21   (hoặc 100)"""
import os
import json, sys
import duckdb, pandas as pd
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../.."))
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../outputs/results/offline/review")
import config as cfg
from offline import features as F, metrics, zoo

S = int(sys.argv[1]) if len(sys.argv) > 1 else 21
NS = [10, 50, 200]
split = json.load(open(cfg.OFFLINE_SPLIT_PATH))
part = {h: k for k in ("train", "val", "test") for h in split[k]}
con = duckdb.connect(); con.sql("SET threads=2")
trunc = set(F.truncated_calls())
tabs = {n: [] for n in NS}
for arch in cfg.ARCHITECTURES:
    p = cfg.get_arch_paths(arch)["strace"]
    calls = [c for c in F._schema(p) if c.startswith("Call_")]
    groups = F._sem_groups(calls, trunc)
    expr = {F.clean_name(n): F._sem_expr(m) for n, m in groups.items()}
    sel_cols = ", ".join(f'{e} AS "{n}"' for n, e in expr.items())
    con.sql(f"""CREATE OR REPLACE TEMP TABLE pre AS
        WITH st AS (SELECT Hash, min(file_row_number) s FROM {F._src(p)} GROUP BY Hash)
        SELECT r.Hash, r.MalwareFamily AS lab, r.file_row_number - st.s AS k, {sel_cols}
        FROM {F._src(p)} r JOIN st USING (Hash) WHERE r.file_row_number - st.s >= {S} AND r.file_row_number - st.s < {S + max(NS)}""")
    for n in NS:
        aggs = []
        for name in expr:
            aggs += F._aggs(f'"{name}"', f"s_{name}")
        tabs[n].append(con.sql(f"SELECT Hash, any_value(lab) lab, {', '.join(aggs)} FROM pre WHERE k < {S + n} GROUP BY Hash").df())
rows = []
for n in NS:
    df = pd.concat(tabs[n], ignore_index=True, sort=False).fillna(0)
    df = df[df["lab"].isin(["Benign", "Mirai"]) & df["Hash"].isin(part)]
    df["part"] = df["Hash"].map(part)
    for variant in ("skip_startup", "skip_startup_no_tls"):
        cols = [c for c in df.columns if c.startswith("s_")]
        if variant.endswith("no_tls"):
            cols = [c for c in cols if "set_thread_area" not in c and "set_tls" not in c]
        X, y = df[cols].astype("float32"), df["lab"].to_numpy()
        tr, va, te = tuple((df["part"] == k).to_numpy() for k in ("train", "val", "test"))
        m = zoo.build("lgbm", n_estimators=150, learning_rate=0.2).fit(X[tr], y[tr])
        sv, st = m.proba(X[va], "Mirai"), m.proba(X[te], "Mirai")
        tau = metrics.threshold_at_fpr(sv[y[va] == "Benign"], 0.01)
        a = st > tau
        rows.append({"S": S, "N": n, "variant": variant, "n_test_mirai": int((y[te] == "Mirai").sum()),
                     "n_test_benign": int((y[te] == "Benign").sum()),
                     "tpr": float(a[y[te] == "Mirai"].mean()), "fpr": float(a[y[te] == "Benign"].mean())})
        print(rows[-1], flush=True)
pd.DataFrame(rows).to_csv(os.path.join(OUT, f"ablation_startup_S{S}.csv"), index=False)
