"""Phản biện: kiểm tra trực tiếp trên parquet thô (không qua cache của pipeline):
(A) ngữ nghĩa cửa sổ STRACE, (B) syscall thứ 1-2 của từng Hash, (C) có gọi set_thread_area/set_tls cả lần chạy."""
import os
import duckdb, pandas as pd, numpy as np, sys
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../dataset")
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../outputs/results/offline/review")
con = duckdb.connect(); con.sql("SET threads=2")
out = []
for arch in ["arm", "mips", "mipsel", "x86"]:
    p = f"{ROOT}/{arch}/strace.parquet"
    cols = [r[0] for r in con.sql(f"DESCRIBE SELECT * FROM read_parquet('{p}')").fetchall()]
    calls = [c for c in cols if c.startswith("Call_")]
    df = con.sql(f"""WITH r AS (SELECT *, file_row_number rn FROM read_parquet('{p}', file_row_number=true)),
                     s AS (SELECT Hash, min(rn) s, count(*) n FROM r GROUP BY Hash)
                     SELECT r.*, r.rn - s.s AS k, s.n FROM r JOIN s USING(Hash) WHERE r.rn - s.s < 22""").df()
    M = df[calls].fillna(0).to_numpy()
    df["rowsum"] = M.sum(1)
    # A. window semantics: row k sum == min(k+1, 20)?
    a = (df["rowsum"] == np.minimum(df["k"] + 1, 20)).mean()
    # B. syscall at position 0 and 1 (row1 - row0)
    df = df.sort_values(["Hash", "k"])
    g0 = df[df.k == 0].set_index("Hash"); g1 = df[df.k == 1].set_index("Hash")
    first = pd.Series([calls[i] for i in g0[calls].fillna(0).to_numpy().argmax(1)], index=g0.index)
    d = (g1[calls].fillna(0) - g0.loc[g1.index, calls].fillna(0)).to_numpy()
    second = pd.Series([calls[i] if d[j].max() > 0 else "(het)" for j, i in enumerate(d.argmax(1))], index=g1.index)
    lab = g0["MalwareFamily"]
    t = pd.DataFrame({"first": first, "second": second.reindex(first.index).fillna("(het)"), "label": lab, "n": g0["n"]})
    t["arch"] = arch
    out.append(t)
    print(arch, "window_ok_frac", round(a, 4), file=sys.stderr)
    # C. whole-run: does Hash ever call set_thread_area / set_tls?
    tls = [c for c in calls if c in ("Call_set_thread_area", "Call_set_tls")]
    q = " + ".join(f'coalesce("{c}",0)' for c in tls)
    w = con.sql(f"SELECT Hash, any_value(MalwareFamily) lab, max({q}) > 0 tls FROM read_parquet('{p}') GROUP BY Hash").df()
    print(arch, tls, w.groupby("lab")["tls"].agg(["mean", "size"]).to_dict(), file=sys.stderr)
t = pd.concat(out)
t.to_csv(os.path.join(OUT, "first_two_syscalls.csv"))
t["lab2"] = np.where(t.label.isin(["Benign", "Mirai"]), t.label, "Other")
print(t.groupby(["arch", "lab2"]).apply(lambda g: g.groupby(["first", "second"]).size().sort_values(ascending=False).head(4).to_dict()).to_string())
