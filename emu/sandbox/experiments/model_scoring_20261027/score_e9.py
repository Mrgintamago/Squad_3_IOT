"""Mô hình (E9 của Tâm, train trên dataset gốc) có nhìn dữ liệu sandbox như nhìn dataset không?
Chấm CÙNG hash ở dataset và ở sandbox bằng đúng mô hình + đặc trưng cộng dồn của pipeline sống (src/realtime:
replay.Scorer, stream_features.SourceState / Assembler, stream_policy.GRIDS — không sửa code của Tâm), rồi so.

python -I -X utf8 score_e9.py <thư mục kéo về (index.jsonl + runs/)> <file lần chạy> [--task malfam] > score_e9.md
File lần chạy như numbers_table.py: chip | nhãn | từ | đến | ghi chú (hash chạy nhiều lần trong khung lấy lượt mới nhất).

Mỗi lần chạy, mỗi nguồn (strace / sar / pcap): đẩy dòng theo thứ tự vào SourceState, chấm ở từng tầm của lưới (strace /
pcap theo số dòng, sar theo giây; hết dữ liệu trước tầm cuối thì chấm thêm 1 lần ở tầm kế tiếp, như replay._handle).
So (cùng nguồn, cùng tầm, cùng hash): % ra cùng kết luận; |π sandbox − π dataset|.
--task malfam (mặc định): chỉ có lớp Mirai / DarkNexus / Gafgyt / Generic, train không có Benign (src/offline/data.py)
  → mọi đầu vào đều bị gọi là mã độc, nên không in "% mã độc"; chỉ so đoán cùng họ.
--task mirai: Benign vs Mirai → chỉ chấm hash nhãn Mirai; in % lần chấm gọi là Mirai ở sandbox / dataset.
Bỏ hash TEST của split_offline.json ở cả 2 phía (D16: test của mô hình chỉ mở 1 lần, đã mở 22/10). Hash train thì
dataset là "trong mẫu" → báo tách train / val. So theo cặp cùng hash nên hash mô hình đã thấy vẫn so được.
"""
import json
import os
import sys
from collections import defaultdict

import numpy as np
import pandas as pd

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", "..", ".."))
sys.path[:0] = [os.path.join(ROOT, "src"), os.path.join(ROOT, "src", "realtime")]
import config as cfg  # noqa: E402
import replay  # noqa: E402
import stream_features as SF  # noqa: E402
import stream_policy as P  # noqa: E402

sys.stdout.reconfigure(newline="\n")   # Windows: print ra file mặc định CRLF → luôn LF (gửi sang Ubuntu / git)

SRC, RUNS = sys.argv[1:3]
TASK = sys.argv[sys.argv.index("--task") + 1] if "--task" in sys.argv else "malfam"
MAL = TASK == "mirai"   # malfam không có lớp Benign → "% mã độc" luôn 100 %, chỉ có nghĩa với mirai
ARCH = {"arm": "ARM", "mips": "MIPS", "mipsel": "MIPSEL", "x86": "x86"}
scorer = replay.Scorer(TASK)
split = json.load(open(cfg.OFFLINE_SPLIT_PATH, encoding="utf-8"))
part_of = {h: k for k in ("train", "val", "test") for h in split[k]}


def sar_sec(df):
    ts = pd.to_datetime(df["timestamp"])
    return df.assign(sec=(ts - ts.min()).dt.total_seconds()).sort_values("sec", kind="stable").reset_index(drop=True)


def score_run(dfs: dict, arch: str) -> dict:
    """{(nguồn, tầm): (π, họ đoán)} của 1 lần chạy."""
    out = {}
    for mod in P.SOURCES:
        df = dfs.get(mod)
        if df is None or df.empty:
            continue
        sp = SF.spec(mod, arch)
        need = sp.raw_cols if mod == "strace" else sp.in_cols
        X = sp.rows(df.reindex(columns=need))
        st, grid = SF.SourceState(mod, arch), P.GRIDS[mod]

        def fire(h):
            x = scorer.assemble(mod, h, arch, st.vector())
            pi, pred = scorer.score(mod, h, x[None, :])
            out[(mod, h)] = (float(pi[0]), str(pred[0]))

        if mod == "sar":
            sec = df["sec"].to_numpy()
            n_sec = int(round(sec.max() + 1)) if len(sec) else 0
            i = 0
            for T in grid:
                if T > n_sec:
                    while i < len(X):
                        st.push(X[i]); i += 1
                    fire(T)
                    break
                while i < len(X) and sec[i] < T:
                    st.push(X[i]); i += 1
                fire(T)
        else:
            k = 0
            for i in range(len(X)):
                st.push(X[i])
                if k < len(grid) and st.n_rows == grid[k]:
                    fire(grid[k]); k += 1
                if k >= len(grid):
                    break
            if k < len(grid):
                fire(grid[k])
    return out


idx = [json.loads(l) for l in open(os.path.join(SRC, "index.jsonl"), encoding="utf8")]
runs = [[x.strip() for x in l.split("|")] for l in open(RUNS, encoding="utf8") if l.strip() and not l.startswith("#")]
ds_cache = {}
rows = []
for chip, lab, a, b, note in runs:
    arch = ARCH[chip]
    sel = {}
    for r in sorted(idx, key=lambda r: r["started"]):
        if r["chip"] == chip and r.get("has_features") and a <= r["started"][:16] < b \
                and (not MAL or r.get("label") == "Mirai") and part_of.get(r["sha"]) != "test":
            sel[r["sha"]] = r
    if chip not in ds_cache:
        hs = sorted({r["sha"] for r in idx if r["chip"] == chip and part_of.get(r["sha"]) != "test"})
        loaded = {m: SF.load_runs(m, arch, hs) for m in P.SOURCES}
        ds_cache[chip] = {h: score_run({m: loaded[m].get(h) for m in P.SOURCES}, arch) for h in hs}
    for h, r in sel.items():
        d = os.path.join(SRC, "runs", chip, r["run"], "features")
        dfs = {m: pd.read_parquet(os.path.join(d, m + ".parquet")) for m in P.SOURCES
               if os.path.isfile(os.path.join(d, m + ".parquet"))}
        if "sar" in dfs:
            dfs["sar"] = sar_sec(dfs["sar"])
        sb, ds = score_run(dfs, arch), ds_cache[chip].get(h, {})
        for key in set(sb) & set(ds):
            rows.append(dict(chip=chip, lab=lab, hash=h[:8], part=part_of.get(h, "?"), mod=key[0], h=key[1],
                             pi_sb=sb[key][0], pi_ds=ds[key][0], pred_sb=sb[key][1], pred_ds=ds[key][1]))
df = pd.DataFrame(rows)
df["cung_ho"] = df.pred_sb == df.pred_ds
df["mal_sb"], df["mal_ds"] = df.pred_sb != "Benign", df.pred_ds != "Benign"
df["d_pi"] = (df.pi_sb - df.pi_ds).abs()
print(f"# Mô hình ({TASK}) chấm sandbox vs dataset cùng hash\n")
print("Mỗi ô tính trên mọi (hash, tầm) chấm được ở cả hai bên. `cùng họ` = mô hình ra cùng 1 kết luận; "
      + ("`Mirai` = gọi là Mirai (sandbox / dataset), chỉ hash nhãn Mirai; " if MAL else
         "malfam không có lớp Benign nên không đo được 'nhận ra mã độc' (luôn gọi là mã độc); ")
      + "|Δπ| = chênh điểm tin cậy.\n")
MCOL = " Mirai sandbox | Mirai dataset |" if MAL else ""


def mcells(x):
    return f" {x.mal_sb * 100:.0f} % | {x.mal_ds * 100:.0f} % |" if MAL else ""


for title, g in (("Theo lần chạy và nguồn", ["chip", "lab", "mod"]), ("Theo phần của tập chia (train = dataset trong mẫu)", ["chip", "lab", "part"])):
    print(f"## {title}\n")
    t = df.groupby(g, sort=False).agg(n=("cung_ho", "size"), cung_ho=("cung_ho", "mean"), mal_sb=("mal_sb", "mean"),
                                      mal_ds=("mal_ds", "mean"), d_pi=("d_pi", "mean")).reset_index()
    print("| " + " | ".join(g) + " | lần chấm | cùng họ |" + MCOL + " TB |Δπ| |")
    print("|" + "---|" * (len(g) + (5 if MAL else 3)))
    for _, x in t.iterrows():
        print("| " + " | ".join(str(x[c]) for c in g) + f" | {x.n} | {x.cung_ho * 100:.0f} % |" + mcells(x)
              + f" {x.d_pi:.3f} |")
    print()
last = df.sort_values("h").groupby(["chip", "lab", "hash", "mod"]).tail(1)
print("## Tầm cuối của từng nguồn (kết luận của mô hình cho cả lần chạy)\n")
t = last.groupby(["chip", "lab", "mod"], sort=False).agg(n=("cung_ho", "size"), cung_ho=("cung_ho", "mean"),
                                                         mal_sb=("mal_sb", "mean"), mal_ds=("mal_ds", "mean")).reset_index()
print("| chip | lần chạy | nguồn | hash | cùng họ |" + MCOL + "\n|" + "---|" * (7 if MAL else 5))
for _, x in t.iterrows():
    print(f"| {x.chip} | {x.lab} | {x['mod']} | {x.n} | {x.cung_ho * 100:.0f} % |" + mcells(x))
df.to_csv(os.path.join(os.path.dirname(os.path.abspath(sys.argv[2])), f"score_e9_detail{'_mirai' if MAL else ''}.csv"),
          index=False, lineterminator="\n")
