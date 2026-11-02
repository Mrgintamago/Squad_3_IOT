"""A2 vòng điều tra: E9 nhìn sandbox khác dataset ở đâu — đóng góp từng đặc trưng (TreeSHAP, LightGBM pred_contrib)
vào đầu ra của từng mô hình tầm, tính bằng đúng đường đặc trưng sống của Tâm (stream_features: SourceState / Assembler,
lưới stream_policy.GRIDS) như model_scoring_20261027/score_e9.py.

python -I -X utf8 e9_contrib.py <ra.parquet> <nhóm>=<thư mục bố cục dataset>[:benign] ...
  thư mục: <chip>/{strace,sar,pcap}.parquet (outputs/results/sandbox/<ngày>/runs/<x>, materialize.py)
  mã độc: so cùng hash ở dataset; :benign: so với BENIGN_N hash Benign dataset (train + val) mỗi chip (nhóm "ds_benign").
Bỏ hash test (D16). Chỉ đọc phần mô hình nhìn: strace 1000 dòng đầu, pcap 50 cửa sổ đầu, sar 120 s đầu.
E9_BUNDLE=<thư mục>: chấm bằng bundle_mirai khác (vd outputs/models/shortcut/bo100_nosar, thước 2 của D21): chỉ bài
mirai, chỉ nguồn bundle có, strace bỏ `strace_start` dòng đầu như bundle ghi.

Ra <ra.parquet>  (1 dòng / nhóm, chip, hash, bên, bài toán, nguồn, tầm, đặc trưng có đóng góp ≠ 0):
   value (giá trị đặc trưng), contrib (đóng góp vào logit của lớp: mirai → Mirai, malfam → họ thật của hash)
   <ra>_out.parquet (1 dòng / nhóm, chip, hash, bên, bài toán, nguồn, tầm): logit, pi, pred
"""
import json
import os
import pickle
import random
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

sys.stdout.reconfigure(newline="\n")
ARCH = {"arm": "ARM", "mips": "MIPS", "mipsel": "MIPSEL", "x86": "x86"}
MAXROWS = {"strace": max(P.GRIDS["strace"]), "pcap": max(P.GRIDS["pcap"]), "sar": None}
BENIGN_N = 150
DS_ROOT = cfg.DATASET_ROOT
split = json.load(open(cfg.OFFLINE_SPLIT_PATH, encoding="utf-8"))
test = set(split["test"])
seen = set(split["train"]) | set(split["val"])
BUNDLE = os.environ.get("E9_BUNDLE")
START = {}
if BUNDLE:
    replay.MODEL_DIR = os.path.abspath(BUNDLE)
    with open(os.path.join(replay.MODEL_DIR, "bundle_mirai.pkl"), "rb") as f:
        START["strace"] = pickle.load(f).get("strace_start", 0)
scorers = {t: replay.Scorer(t) for t in (("mirai",) if BUNDLE else ("mirai", "malfam"))}
SOURCES = sorted({k[0] for sc in scorers.values() for k in sc.models})
for arch in ARCH.values():                         # spec (cột vào) dựng từ dataset trước khi đổi DATASET_ROOT
    for mod in P.SOURCES:
        SF.spec(mod, arch)


def load(root, arch, hashes):
    cfg.DATASET_ROOT = root
    try:
        return {m: SF.load_runs(m, arch, hashes, max_rows=MAXROWS[m], start_row=START.get(m, 0)) for m in SOURCES}
    finally:
        cfg.DATASET_ROOT = DS_ROOT


def vectors(dfs, arch):
    """{(nguồn, tầm): vector trạng thái} như score_e9.score_run (sar theo giây, strace / pcap theo số dòng)."""
    out = {}
    for mod in P.SOURCES:
        df = dfs.get(mod)
        if df is None or df.empty:
            continue
        sp = SF.spec(mod, arch)
        X = sp.rows(df.reindex(columns=sp.raw_cols if mod == "strace" else sp.in_cols))
        st, grid = SF.SourceState(mod, arch), P.GRIDS[mod]
        if mod == "sar":
            sec = df["sec"].to_numpy()
            n_sec = int(round(sec.max() + 1)) if len(sec) else 0
            i = 0
            for T in grid:
                if T > n_sec:
                    while i < len(X):
                        st.push(X[i]); i += 1
                    out[(mod, T)] = st.vector()
                    break
                while i < len(X) and sec[i] < T:
                    st.push(X[i]); i += 1
                out[(mod, T)] = st.vector()
        else:
            k = 0
            for i in range(len(X)):
                st.push(X[i])
                if k < len(grid) and st.n_rows == grid[k]:
                    out[(mod, grid[k])] = st.vector(); k += 1
                if k >= len(grid):
                    break
            if k < len(grid):
                out[(mod, grid[k])] = st.vector()
    return out


def contribs(meta, vecs, arch):
    """meta: [(nhóm, chip, hash, bên, họ)], vecs: [{(nguồn, tầm): vector}] → (dòng đóng góp, dòng đầu ra)."""
    rows, outs = [], []
    for task, sc in scorers.items():
        for key, m in sc.models.items():
            ii = [i for i, v in enumerate(vecs) if key in v]
            if not ii:
                continue
            X = np.stack([sc.assemble(key[0], key[1], arch, vecs[i][key]) for i in ii])
            model = m["model"]
            b = model.booster.booster_
            classes = list(np.asarray(model.classes_, dtype=object))
            nf = X.shape[1]
            C = b.predict(X, pred_contrib=True, num_threads=1)
            pi, pred = sc.score(key[0], key[1], X)
            names = b.feature_name()
            for r, i in enumerate(ii):
                g, chip, h, side, fam = meta[i]
                if task == "mirai":
                    c = C[r, :nf] * (1 if classes[1] == "Mirai" else -1)
                    logit = C[r].sum() * (1 if classes[1] == "Mirai" else -1)
                else:
                    if fam not in classes:
                        continue
                    k = classes.index(fam)
                    blk = C[r, k * (nf + 1):(k + 1) * (nf + 1)]
                    c, logit = blk[:nf], blk.sum()
                outs.append((g, chip, h, side, task, key[0], key[1], float(logit), float(pi[r]), str(pred[r])))
                for j in np.flatnonzero(c):
                    rows.append((g, chip, h, side, task, key[0], key[1], names[j], float(X[r, j]), float(c[j])))
    return rows, outs


OUT = sys.argv[1]
groups = []
for a in sys.argv[2:]:
    name, path = a.split("=", 1)
    benign = path.endswith(":benign")
    groups.append((name, path[:-len(":benign")] if benign else path, benign))

all_rows, all_outs = [], []
ds_done = set()
fam_ds = {}
for name, path, benign in groups:
    for chip in sorted(os.listdir(path)):
        if chip not in ARCH or not os.path.isfile(os.path.join(path, chip, "strace.parquet")):
            continue
        arch = ARCH[chip]
        hs = sorted(set(pd.read_parquet(os.path.join(path, chip, "strace.parquet"), columns=["Hash"]).Hash) - test)
        sb = load(path, arch, hs)
        fam = pd.read_parquet(os.path.join(path, chip, "strace.parquet"), columns=["Hash", "MalwareFamily"]) \
            .drop_duplicates("Hash").set_index("Hash").MalwareFamily.to_dict()
        meta, vecs = [], []
        for h in hs:
            meta.append((name, chip, h, "sb", fam.get(h)))
            vecs.append(vectors({m: sb[m].get(h) for m in SOURCES}, arch))
        # phía dataset: cùng hash (mã độc) hoặc mẫu Benign train + val (lành tính), mỗi hash 1 lần cho mọi nhóm
        if benign:
            if ("ds_benign", chip) not in ds_done:
                lab = pd.read_parquet(cfg.get_arch_paths(arch)["strace"], columns=["Hash", "MalwareFamily"]).drop_duplicates("Hash")
                pool = sorted(set(lab[lab.MalwareFamily == "Benign"].Hash) & seen)
                ref = random.Random(0).sample(pool, min(BENIGN_N, len(pool)))
                ds = load(DS_ROOT, arch, ref)
                for h in ref:
                    meta.append(("ds_benign", chip, h, "ds", "Benign"))
                    vecs.append(vectors({m: ds[m].get(h) for m in SOURCES}, arch))
                ds_done.add(("ds_benign", chip))
        else:
            need = [h for h in hs if (chip, h) not in ds_done]
            if need:
                ds = load(DS_ROOT, arch, need)
                lab = pd.read_parquet(cfg.get_arch_paths(arch)["strace"], columns=["Hash", "MalwareFamily"])
                lab = lab[lab.Hash.isin(need)].drop_duplicates("Hash").set_index("Hash").MalwareFamily.to_dict()
                for h in need:
                    if any(h in ds[m] for m in SOURCES):
                        meta.append(("ds", chip, h, "ds", lab.get(h)))
                        vecs.append(vectors({m: ds[m].get(h) for m in SOURCES}, arch))
                    ds_done.add((chip, h))
        r, o = contribs(meta, vecs, arch)
        all_rows += r
        all_outs += o
        print(f"{name} {chip}: {len(hs)} hash, {len(r)} dòng đóng góp", file=sys.stderr, flush=True)

cols = ["group", "chip", "hash", "side", "task", "mod", "h"]
pd.DataFrame(all_rows, columns=cols + ["feature", "value", "contrib"]).astype(
    {"value": "float32", "contrib": "float32"}).to_parquet(OUT, index=False)
pd.DataFrame(all_outs, columns=cols + ["logit", "pi", "pred"]).to_parquet(OUT.replace(".parquet", "_out.parquet"), index=False)
