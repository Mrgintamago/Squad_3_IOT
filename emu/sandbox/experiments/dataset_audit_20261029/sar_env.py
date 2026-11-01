"""C2: các cột sar E9 dựa nhiều (đĩa / filesystem / bộ nhớ / cpu-frequency / tcpsck) trong 120 s đầu — dataset vs sandbox.
Trung vị theo hash (mỗi hash: trung vị các dòng trong cửa sổ), so 3 khúc: 0–10 s (khởi động, gần như chưa có tác động
của mẫu), 10–60 s, 60–120 s. Mã độc: cùng hash; lành tính: Benign dataset (train + val, mẫu 150 / chip) vs lành tính sandbox.
python -I -X utf8 sar_env.py <thư mục sandbox mã độc> <thư mục sandbox lành tính> > sar_env.md   (bố cục <chip>/sar.parquet)
"""
import json
import os
import random
import sys

import duckdb
import pandas as pd

sys.stdout.reconfigure(newline="\n")
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", "..", ".."))
COLS = ["disk[0].avgqu-sz", "disk[0].await", "disk[0].tps", "disk[0].wkB", "filesystems[0].MBfsused",
        "filesystems[0].MBfsfree", "filesystems[0].%fsused", "memory.dirty", "memory.cached", "memory.commit",
        "power-management.cpu-frequency[0].frequency", "network.net-sock.tcpsck", "process-and-context-switch.cswch"]
SEG = [(0, 10), (10, 60), (60, 120)]
split = json.load(open(os.path.join(ROOT, "outputs/results/offline/split_offline.json"), encoding="utf-8"))
seen, test = set(split["train"]) | set(split["val"]), set(split["test"])
MAL, BEN = sys.argv[1:3]


def read(path, hashes=None):
    q = ", ".join(f'"{c}"' for c in ["Hash", "timestamp"] + COLS)
    con = duckdb.connect()
    if hashes is not None:
        con.register("w", pd.DataFrame({"Hash": list(hashes)}))
        df = con.sql(f"SELECT {q} FROM read_parquet('{path}') WHERE Hash IN (SELECT Hash FROM w)").df()
    else:
        df = con.sql(f"SELECT {q} FROM read_parquet('{path}')").df()
    con.close()
    df = df[~df.Hash.isin(test)]
    ts = pd.to_datetime(df.timestamp)
    df["sec"] = (ts - ts.groupby(df.Hash).transform("min")).dt.total_seconds()
    return df[df.sec < 120]


def profile(df):
    out = {}
    for a, b in SEG:
        g = df[(df.sec >= a) & (df.sec < b)].groupby("Hash")[COLS].median()
        out[(a, b)] = g.median()
    return pd.DataFrame(out)


print("# sar môi trường: dataset vs sandbox, 120 s đầu (trung vị của trung vị theo hash)\n")
print("Cột = khúc giây. Mã độc: cùng hash (đợt 29/10). Lành tính: Benign dataset (train + val) vs lành tính Phần I 29/10.\n")
for chip in ["arm", "mips", "mipsel", "x86"]:
    mp = os.path.join(MAL, f"{chip}_malware_" + ("1vm" if chip == "x86" else "nb"), chip, "sar.parquet")
    bp = os.path.join(BEN, f"{chip}_benign_" + ("1vm" if chip == "x86" else "nb"), chip, "sar.parquet")
    ds_path = os.path.join(ROOT, "dataset", chip, "sar.parquet")
    sm = read(mp)
    dm = read(ds_path, set(sm.Hash))
    sb = read(bp)
    lab = duckdb.sql(f"SELECT DISTINCT Hash FROM read_parquet('{ds_path}') WHERE MalwareFamily = 'Benign'").df().Hash
    ref = random.Random(0).sample(sorted(set(lab) & seen), 150)
    db = read(ds_path, ref)
    P = {k: profile(v) for k, v in (("ds mã độc", dm), ("sb mã độc", sm), ("ds Benign", db), ("sb lành", sb))}
    print(f"## {chip} (mã độc {sm.Hash.nunique()} hash, Benign ds {db.Hash.nunique()}, lành sb {sb.Hash.nunique()})\n")
    print("| Cột | " + " | ".join(f"{k} {a}–{b}s" for k in P for a, b in SEG) + " |")
    print("|---|" + "---|" * (len(P) * len(SEG)))
    for c in COLS:
        print(f"| {c} | " + " | ".join(f"{P[k].loc[c, (a, b)]:.3g}" for k in P for a, b in SEG) + " |")
    print()
