"""Kiểm chéo thước E9 bằng thước phân phối của luật (KS-D, Wasserstein): mỗi quyết định D18 / D20 (mốc → mới, cùng hash)
có cùng chiều ở 2 thước không. Đọc đúng phần E9 nhìn (sar 120 s đầu, pcap 50 cửa sổ đầu), cột = 15 cột gốc E9 `mirai`
dựa nhiều nhất mỗi nguồn (feature_importance.md, % gain). Strace bỏ: |Δlogit| ≤ 0,2 mọi nhóm.

python -I -X utf8 ks_check.py <contrib_out.parquet> <tên>=<thư mục>[+<thư mục>] ... -- <chip>:<mốc>,<mới>[:benign] ... > ks_check.md
  thư mục: bố cục <chip>/{sar,pcap}.parquet (materialize.py / outputs/results/sandbox/<ngày>/runs/<x>)
  mã độc: so với chính hash đó ở dataset; :benign: so với BENIGN_N hash Benign dataset (train + val) cùng chip.

- KS-D, W/σ (Wasserstein-1 chia độ lệch chuẩn dataset) từng cột trên mọi dòng của các hash chung; tóm tắt = TB theo % gain.
- Nền: dataset so với dataset, 2 bộ hash mã độc khác nhau cùng số hash (REPS lần, trung vị). Sandbox ≤ nền = coi như khớp.
- |Δlogit| sar / pcap lấy từ <contrib_out.parquet> (e9_contrib.py) để đặt cạnh.
Bỏ hash test (D16).
"""
import json
import os
import random
import re
import sys

import duckdb
import numpy as np
from scipy.stats import ks_2samp, wasserstein_distance

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", "..", ".."))
sys.path[:0] = [os.path.join(ROOT, "src"), os.path.join(ROOT, "src", "realtime")]
import config as cfg  # noqa: E402
import stream_features as SF  # noqa: E402

sys.stdout.reconfigure(newline="\n")
ARCH = {"arm": "ARM", "mips": "MIPS", "mipsel": "MIPSEL", "x86": "x86"}
MODS, BENIGN_N, REPS, TOP = ("sar", "pcap"), 150, 5, 15
DS_ROOT = cfg.DATASET_ROOT
split = json.load(open(cfg.OFFLINE_SPLIT_PATH, encoding="utf-8"))
test, seen = set(split["test"]), set(split["train"]) | set(split["val"])


def gains():
    """{nguồn: {cột gốc: % gain}} của mirai từ feature_importance.md (TOP dòng đầu mỗi bảng)."""
    out, mod, task = {}, None, None
    for line in open(os.path.join(HERE, "feature_importance.md"), encoding="utf-8"):
        if line.startswith("## "):
            task = line[3:].strip()
        elif line.startswith("### "):
            mod = line[4:].split()[0]
        elif task == "mirai" and mod in MODS and re.match(r"\| \S", line) and not line.startswith(("| Cột", "|---")):
            c, g = [x.strip() for x in line.strip("|\n").split("|")[:2]]
            if len(out.setdefault(mod, {})) < TOP:
                out[mod][c] = float(g)
    return out


G = gains()
norm = lambda c: re.sub(r"[^0-9A-Za-z]+", "_", c).strip("_")


def load(roots, arch, hashes):
    """{nguồn: {cột gốc: mảng giá trị gộp mọi hash}} trong phần E9 nhìn."""
    out = {m: {} for m in MODS}
    for root in roots:
        cfg.DATASET_ROOT = root
        try:
            for m in MODS:
                for h, df in SF.load_runs(m, arch, hashes, max_rows=50 if m == "pcap" else None).items():
                    if m == "sar":
                        df = df[df["sec"] < 120]
                    for c in df.columns:
                        if norm(c) in G[m]:
                            out[m].setdefault(norm(c), []).append(df[c].to_numpy(dtype=float))
        finally:
            cfg.DATASET_ROOT = DS_ROOT
    return {m: {c: np.concatenate(v) for c, v in d.items()} for m, d in out.items()}


def score(sb, ds):
    """{nguồn: (KS TB theo gain, W/σ TB theo gain, {cột: (KS, W/σ)})}."""
    res = {}
    for m in MODS:
        cols, ks, ws, wt = {}, [], [], []
        for c, g in G[m].items():
            a, b = sb[m].get(c), ds[m].get(c)
            a = a[np.isfinite(a)] if a is not None else a      # pcap Rate có inf
            b = b[np.isfinite(b)] if b is not None else b
            if a is None or b is None or not len(a) or not len(b):
                continue
            k = ks_2samp(a, b).statistic
            sd = b.std()
            w = wasserstein_distance(a, b) / sd if sd > 0 else (0.0 if np.allclose(a, b[0]) else np.nan)
            cols[c] = (k, w)
            ks.append(k), ws.append(w), wt.append(g)
        wt = np.array(wt)
        ws = np.array(ws)
        ok = ~np.isnan(ws)
        res[m] = (np.dot(ks, wt) / wt.sum(), np.dot(ws[ok], wt[ok]) / wt[ok].sum(), cols)
    return res


def hashes_of(roots, chip):
    hs = set()
    for r in roots:
        p = os.path.join(r, chip, "sar.parquet")
        if os.path.isfile(p):
            hs |= {x[0] for x in duckdb.sql(f"SELECT DISTINCT Hash FROM '{p}'").fetchall()}
    return hs - test


def ds_hashes(chip, benign):
    p = cfg.get_arch_paths(ARCH[chip])["pcap"]
    op = "=" if benign else "<>"
    return sorted({h for (h,) in duckdb.sql(f"SELECT DISTINCT Hash FROM '{p}' WHERE MalwareFamily {op} 'Benign'").fetchall()} & seen)


C = sys.argv[1]
O = C if C.endswith("_out.parquet") else C.replace(".parquet", "_out.parquet")
sep = sys.argv.index("--")
DIRS = {a.split("=", 1)[0]: a.split("=", 1)[1].split("+") for a in sys.argv[2:sep]}
PAIRS = [(a.split(":")[0], a.split(":")[1].split(","), a.endswith(":benign")) for a in sys.argv[sep + 1:]]


def dlogit(chip, g, hs):
    lst = ",".join(f"'{h}'" for h in hs)
    q = f"""SELECT s.mod, avg(abs(s.logit - d.logit)) FROM '{O}' s JOIN '{O}' d ON d."group"='ds' AND d.side='ds'
            AND s.chip=d.chip AND s.hash=d.hash AND s.task=d.task AND s.mod=d.mod AND s.h=d.h
            WHERE s.side='sb' AND s.chip='{chip}' AND s.task='mirai' AND s."group"='{g}' AND s.hash IN ({lst}) GROUP BY 1"""
    return dict(duckdb.sql(q).fetchall())


def bmirai(chip, g, hs):
    lst = ",".join(f"'{h}'" for h in hs)
    q = f"""SELECT mod, avg(logit) FROM '{O}' WHERE side='sb' AND chip='{chip}' AND task='mirai' AND "group"='{g}'
            AND hash IN ({lst}) GROUP BY 1"""
    return dict(duckdb.sql(q).fetchall())


print("# Kiểm chéo thước E9 bằng KS-D / Wasserstein (phần E9 nhìn, 15 cột gốc `mirai` mỗi nguồn)\n")
print("KS / W = TB theo % gain của 15 cột. Nền = dataset so với dataset (2 bộ hash mã độc khác nhau, cùng số hash).")
print("Mã độc: so cùng hash ở dataset, |Δlogit| càng nhỏ càng tốt. Lành tính: so 150 hash Benign dataset, cột E9 = logit")
print("Mirai TB (càng âm càng giống). Chiều: ↓ = mới gần dataset hơn mốc.\n")
noise = {}
rows, detail = [], []
for chip, gs, benign in PAIRS:
    hs = set.intersection(*(hashes_of(DIRS[g], chip) for g in gs))
    rnd = random.Random(f"{chip}{len(hs)}")
    if benign:
        ref = rnd.sample(ds_hashes(chip, True), BENIGN_N)
        ds = load([DS_ROOT], ARCH[chip], ref)
    else:
        ds = load([DS_ROOT], ARCH[chip], sorted(hs))
        key = (chip, len(hs))
        if key not in noise:
            pool, reps = ds_hashes(chip, False), []
            for _ in range(REPS):
                a = rnd.sample(pool, 2 * len(hs))
                r = score(load([DS_ROOT], ARCH[chip], a[:len(hs)]), load([DS_ROOT], ARCH[chip], a[len(hs):]))
                reps.append([r[m][0] for m in MODS] + [r[m][1] for m in MODS])
            noise[key] = np.median(reps, axis=0)
    res = {g: score(load(DIRS[g], ARCH[chip], sorted(hs)), ds) for g in gs}
    e9 = {g: (bmirai if benign else dlogit)(chip, g, sorted(hs)) for g in gs}
    for m in MODS:
        nz = "" if benign else f"{noise[(chip, len(hs))][MODS.index(m)]:.3f}"
        cell = lambda f: " → ".join(f(g) for g in gs)
        arrow = lambda a, b: "↓" if b < a else "↑"
        ksv = [res[g][m][0] for g in gs]
        e9v = [e9[g].get(m, np.nan) for g in gs]
        rows.append(f"| {chip}{' lành' if benign else ''} | {' → '.join(gs)} | {len(hs)} | {m} | "
                    f"{cell(lambda g: f'{e9[g].get(m, np.nan):.2f}')} {arrow(e9v[0], e9v[-1])} | "
                    f"{cell(lambda g: f'{res[g][m][0]:.3f}')} {arrow(ksv[0], ksv[-1])} | "
                    f"{cell(lambda g: f'{res[g][m][1]:.2f}')} | {nz} | {'cùng' if arrow(e9v[0], e9v[-1]) == arrow(ksv[0], ksv[-1]) else '**ngược**'} |")
        a, b = res[gs[0]][m][2], res[gs[-1]][m][2]
        ch = sorted(((b[c][0] - a[c][0], c) for c in a if c in b), key=lambda x: -abs(x[0]))[:5]
        detail.append(f"- {chip}{' lành' if benign else ''} {gs[0]} → {gs[-1]} {m}: " +
                      ", ".join(f"`{c}` {a[c][0]:.2f} → {b[c][0]:.2f}" for _, c in ch))
    print(f"... {chip} {gs} xong", file=sys.stderr)

print("| chip | mốc → mới | hash | nguồn | E9 | KS-D | W/σ | KS nền | E9 vs KS |")
print("|---|---|---|---|---|---|---|---|---|")
print("\n".join(rows))
print("\n## Cột đổi KS-D nhiều nhất (mốc → mới)\n")
print("\n".join(detail))
