"""So PHÂN PHỐI từng đặc trưng (theo cửa sổ) giữa sandbox và dataset cùng hash, kèm mức nhiễu nền của dataset.

python -I -X utf8 dist.py <thư mục: index.jsonl + runs/<chip>/<lượt>/features/*.parquet> <dataset> [--groups g1,g2] > dist.md

- Nhóm = tập convert + bản QEMU + phiên chạy (2 lượt cùng nhóm cách nhau > 30 phút là nhóm mới); hash chạy nhiều lần
  trong 1 nhóm lấy lượt mới nhất. --groups lọc theo tên nhóm (chuỗi con).
- Thước đo mỗi đặc trưng: KS-D (0 = trùng, 1 = tách hẳn) và Wasserstein-1 / độ lệch chuẩn dataset (W/σ). Không dùng
  p-value: hàng nghìn cửa sổ thì p luôn nhỏ (docs/sandbox/05_compare_with_cic.md mục 3).
- Nhiễu nền: dataset so với chính dataset, 2 bộ hash KHÁC nhau cùng tỉ lệ họ, cùng số hash với nhóm sandbox, lặp REPS
  lần, lấy trung vị. Bộ nền cố định theo chip + bộ hash (seed), để các nhóm cùng hash (A/B) so với cùng một nền. Sandbox lệch ≤ nhiễu nền thì coi như khớp (khác hash còn lệch chừng đó).
- RAM: chỉ đọc cột đặc trưng chọn sẵn + Hash, lọc hash ngay khi đọc từng row group (pyarrow filters).
"""
import collections
import datetime
import json
import os
import random
import sys

import numpy as np
import pandas as pd
import pyarrow.parquet as pq
from scipy.stats import ks_2samp, wasserstein_distance

sys.stdout.reconfigure(newline="\n")   # Windows: print ra file mặc định CRLF → luôn LF (gửi sang Ubuntu / git)

SRC, DS = sys.argv[1:3]
GROUPS = sys.argv[sys.argv.index("--groups") + 1].split(",") if "--groups" in sys.argv else None
REPS, GAP, TOP_CALLS = 10, datetime.timedelta(minutes=30), 15
SAR = ["cpu-load[0].usr", "cpu-load[0].sys", "cpu-load[0].idle", "queue.ldavg-1", "queue.runq-sz",
       "process-and-context-switch.proc", "process-and-context-switch.cswch", "memory.memused-percent", "paging.fault",
       "network.net-dev[0].rxpck", "network.net-dev[0].txpck", "network.net-dev[1].rxpck", "network.net-dev[1].txpck"]
PCAP = ["Header_Length", "Protocol Type", "Time_To_Live", "Rate", "syn_flag_number", "rst_flag_number",
        "ack_flag_number", "TCP", "UDP", "DNS", "Telnet", "HTTP", "ICMP", "Tot sum", "AVG", "Std", "IAT", "Number"]

idx = [json.loads(x) for x in open(os.path.join(SRC, "index.jsonl"), encoding="utf-8")]
for r in idx:
    r["t"] = datetime.datetime.fromisoformat(r["started"]) if r.get("started") else None
    r["key"] = f"{r.get('subset') or '?'} qemu{r.get('qemu') or '?'}"
groups = collections.defaultdict(list)
for key in sorted({r["key"] for r in idx}):
    k, last = 0, None
    for r in sorted((r for r in idx if r["key"] == key and r["t"] and r.get("has_features")), key=lambda r: r["t"]):
        if last and r["t"] - last > GAP:
            k += 1
        last = r["t"]
        groups[(key, k)].append(r)


def gname(g):
    t0 = min(r["t"] for r in groups[g])
    return f"{g[0]} · {t0:%d/%m %H:%M}"


if GROUPS:
    groups = {g: v for g, v in groups.items() if any(s in gname(g) for s in GROUPS)}

# --- hash dataset theo họ (để chọn bộ nhiễu nền cùng tỉ lệ họ)
fam = {}
for chip in {r["chip"] for g in groups.values() for r in g}:
    t = pq.read_table(os.path.join(DS, chip, "sar.parquet"), columns=["Hash", "MalwareFamily"]).to_pandas()
    fam[chip] = t.drop_duplicates("Hash").set_index("Hash")["MalwareFamily"].astype(str)
    del t


def read_ds(chip, tab, cols, hashes):
    path = os.path.join(DS, chip, tab + ".parquet")
    have = set(pq.read_schema(path).names)
    cols = [c for c in cols if c in have]
    t = pq.read_table(path, columns=["Hash"] + cols, filters=[("Hash", "in", sorted(hashes))]).to_pandas()
    return t


def read_sb(rs, tab):
    parts = []
    for r in rs:
        p = os.path.join(SRC, "runs", r["chip"], r["run"], "features", tab + ".parquet")
        if os.path.isfile(p):
            d = pd.read_parquet(p)
            d["Hash"] = r["sha"]
            parts.append(d)
    return pd.concat(parts, ignore_index=True) if parts else pd.DataFrame()


def num(s):
    return pd.to_numeric(s, errors="coerce").dropna().to_numpy(float)


def dist(a, b, sd):
    if len(a) < 5 or len(b) < 5:
        return np.nan, np.nan
    return ks_2samp(a, b).statistic, (wasserstein_distance(a, b) / sd if sd > 0 else np.nan)


def compare(x, y, cols):
    out = {}
    for c in cols:
        if c in x and c in y:
            a, b = num(x[c]), num(y[c])
            out[c] = dist(a, b, b.std() if len(b) else 0)
    return out


def floor_sets(chip, hs, rng):
    """2 bộ hash dataset khác hs, cùng tỉ lệ họ với hs."""
    f = fam[chip]
    want = collections.Counter(f.get(h, "?") for h in hs)
    pool = {k: [h for h in f.index[f == k] if h not in hs] for k in want}
    sets = ([], [])
    for k, n in sorted(want.items()):        # sorted: thứ tự set chuỗi đổi theo tiến trình → seed cố định vẫn ra bộ khác
        cand = rng.sample(pool.get(k, []), min(len(pool.get(k, [])), 2 * n))
        sets[0].extend(cand[:n])
        sets[1].extend(cand[n:2 * n])
    return sets


summary = collections.defaultdict(lambda: collections.defaultdict(list))
print("# Phân phối từng đặc trưng: sandbox vs dataset cùng hash (KS-D, W/σ) và nhiễu nền dataset\n")
print("Mỗi ô: `KS-D / W/σ`. **Nền** = trung vị dataset-vs-dataset (hash khác, cùng tỉ lệ họ). Lệch ≤ nền ≈ khớp.\n")
for g in sorted(groups, key=lambda g: min(r["t"] for r in groups[g])):
    for chip in ("arm", "mips", "mipsel", "x86"):
        latest = {}
        for r in sorted((r for r in groups[g] if r["chip"] == chip), key=lambda r: r["t"]):
            latest[r["sha"]] = r
        rs = [r for h, r in latest.items() if h in fam.get(chip, {})]
        if not rs:
            continue
        hs = {r["sha"] for r in rs}
        print(f"## {gname(g)} · {chip} · {len(hs)} hash\n")
        print("| Bảng | Đặc trưng | sandbox vs dataset | nền | lệch / nền |\n|---|---|---|---|---|")
        rng = random.Random(f"{chip}:{','.join(sorted(hs))}")
        floors = [floor_sets(chip, hs, rng) for _ in range(REPS)]
        for tab, base in (("strace", None), ("sar", SAR), ("pcap", PCAP)):
            sb = read_sb(rs, tab)
            if sb.empty:
                continue
            if tab == "strace":
                ds_cols = [c for c in pq.read_schema(os.path.join(DS, chip, "strace.parquet")).names if c.startswith("Call_")]
                d0 = read_ds(chip, tab, ds_cols, hs)
                cols = list(d0[ds_cols].sum().sort_values(ascending=False).index[:TOP_CALLS])
                d0 = d0[["Hash"] + cols]
            else:
                cols = base
                d0 = read_ds(chip, tab, cols, hs)
            main = compare(sb, d0, cols)
            fl = collections.defaultdict(list)
            for s1, s2 in floors:
                both = read_ds(chip, tab, cols, set(s1) | set(s2))
                for c, v in compare(both[both.Hash.isin(s1)], both[both.Hash.isin(s2)], cols).items():
                    fl[c].append(v)
                del both
            for c, (dk, dw) in main.items():
                fk = np.nanmedian([v[0] for v in fl[c]]) if fl[c] else np.nan
                fw = np.nanmedian([v[1] for v in fl[c]]) if fl[c] else np.nan
                ratio = dk / fk if fk and fk > 0 else np.nan
                mark = "" if np.isnan(ratio) else (" ✅" if ratio <= 1 else (" ⚠️" if ratio <= 2 else " ❌"))
                print(f"| {tab} | {c} | {dk:.2f} / {dw:.2f} | {fk:.2f} / {fw:.2f} | {ratio:.1f}{mark} |")
                summary[(gname(g), chip)][tab].append((c, dk, ratio))
            del d0, sb
        print()

print("## Tóm tắt\n")
print("Đếm đặc trưng theo lệch / nền: ✅ ≤ 1, ⚠️ 1–2, ❌ > 2 (bỏ đặc trưng không tính được nền). KS-D TB không phụ thuộc nền.\n")
print("| Nhóm | Chip | strace ✅/⚠️/❌ | sar ✅/⚠️/❌ | pcap ✅/⚠️/❌ | KS-D TB strace / sar / pcap | ❌ |")
print("|---|---|---|---|---|---|---|")
for (gn, chip), tabs in summary.items():
    cells, means, bad = [], [], []
    for tab in ("strace", "sar", "pcap"):
        v = [x for x in tabs.get(tab, []) if not np.isnan(x[2])]
        cells.append(f"{sum(x[2] <= 1 for x in v)}/{sum(1 < x[2] <= 2 for x in v)}/{sum(x[2] > 2 for x in v)}")
        k = [x[1] for x in tabs.get(tab, []) if not np.isnan(x[1])]
        means.append(f"{np.mean(k):.3f}" if k else "–")
        bad += [x[0].replace("network.", "").replace("_flag_number", "") for x in v if x[2] > 2]
    print(f"| {gn} | {chip} | {' | '.join(cells)} | {' / '.join(means)} | {', '.join(bad) or '–'} |")
