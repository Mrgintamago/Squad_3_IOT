"""So mọi lượt MẪU THẬT của sandbox với dataset gốc (cùng hash), theo đợt.

python -I -X utf8 compare.py <thư mục kéo về: index.jsonl + runs/<chip>/<lượt>/features/*.parquet> <dataset> > report.md

Đợt = tập convert (điều kiện: mạng, phần cứng, realtime) + phiên chạy (2 lượt cùng tập cách nhau > 30 phút là đợt mới).
Mỗi đợt × chip so trên các hash có trong dataset; hash chạy nhiều lần trong 1 đợt lấy lượt mới nhất.
"""
import collections
import datetime
import json
import os
import sys
import time

sys.stdout.reconfigure(newline="\n")   # Windows: print ra file mặc định CRLF → luôn LF (gửi sang Ubuntu / git)

import numpy as np
import pandas as pd
import pyarrow as pa
import pyarrow.compute as pc
import pyarrow.parquet as pq

SRC, DS = sys.argv[1:3]
GAP = datetime.timedelta(minutes=30)
PCAP_COLS = ["syn_flag_number", "rst_flag_number", "ack_flag_number", "TCP", "UDP", "Telnet", "HTTP", "DNS",
             "ICMP", "DHCP", "ARP"]
SAR_COLS = ["cpu-load[0].usr", "cpu-load[0].sys", "queue.ldavg-1"]

idx = [json.loads(x) for x in open(os.path.join(SRC, "index.jsonl"), encoding="utf-8")]
for r in idx:
    r["t"] = datetime.datetime.fromisoformat(r["started"]) if r.get("started") else None
    r["subset"] = r.get("subset") or "?"

# --- đợt
batches = collections.defaultdict(list)
for sub in sorted({r["subset"] for r in idx}):
    rs = sorted((r for r in idx if r["subset"] == sub and r["t"]), key=lambda r: r["t"])
    k, last = 0, None
    for r in rs:
        if last and r["t"] - last > GAP:
            k += 1
        last = r["t"]
        r["batch"] = (sub, k)
        batches[(sub, k)].append(r)


def bname(b):
    rs = batches[b]
    t0, t1 = min(r["t"] for r in rs), max(r["t"] for r in rs)
    return f"{b[0]} · {t0:%d/%m %H:%M}–{t1:%H:%M}" if t0.date() == t1.date() else \
        f"{b[0]} · {t0:%d/%m %H:%M}–{t1:%d/%m %H:%M}"


def read_run(r, t):
    p = os.path.join(SRC, "runs", r["chip"], r["run"], "features", t + ".parquet")
    return pd.read_parquet(p) if os.path.isfile(p) else None


# --- giới hạn RAM: dataset strace mỗi row group ~1 triệu dòng × 123 cột (~1 GB giải nén, x3 khi lọc + sang pandas);
# đọc cả row group một lần làm laptop hết RAM khi máy ảo đang giữ 12 GB (26/10). Số cột mỗi lần đọc tính từ RAM trống
# lúc đó; RAM trống dưới ngưỡng sàn thì chờ, chờ lâu thì dừng hẳn thay vì kéo cả máy chết.
RAM_SHARE = float(os.environ.get("CMP_RAM_SHARE", "0.2"))    # phần RAM trống được phép dùng cho 1 lần đọc
RAM_FLOOR = float(os.environ.get("CMP_RAM_FLOOR", "0.15"))   # RAM trống < tỉ lệ này của tổng RAM thì chờ
COPIES = 3                                                    # 1 cột int64: giải nén + lọc + pandas


def ram():
    """(RAM còn dùng được, tổng RAM) byte, dò lúc chạy."""
    if os.name == "nt":
        import ctypes

        class M(ctypes.Structure):
            _fields_ = [("len", ctypes.c_ulong), ("load", ctypes.c_ulong)] + \
                       [(n, ctypes.c_ulonglong) for n in ("tot", "avail", "tpf", "apf", "tv", "av", "ext")]
        m = M()
        m.len = ctypes.sizeof(M)
        ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(m))
        return m.avail, m.tot
    mi = dict(x.split(":") for x in open("/proc/meminfo"))
    return int(mi["MemAvailable"].split()[0]) * 1024, int(mi["MemTotal"].split()[0]) * 1024


def gate():
    """Chờ tới khi RAM trống ≥ sàn (tối đa 2 phút), trả về số byte được dùng cho lần đọc tới."""
    for _ in range(60):
        avail, tot = ram()
        if avail >= RAM_FLOOR * tot:
            return RAM_SHARE * (avail - RAM_FLOOR * tot)
        if _ == 0:
            print(f"<!-- RAM trống {avail / 2**30:.1f} GB < sàn {RAM_FLOOR * tot / 2**30:.1f} GB: chờ -->", file=sys.stderr)
        time.sleep(2)
    sys.exit(f"Dừng: RAM trống vẫn dưới {RAM_FLOOR:.0%} tổng RAM sau 2 phút (CMP_RAM_FLOOR để chỉnh)")


def read_ds(path, cols, hs, sar=False):
    """Tổng theo hash các cột `cols` của dataset, chỉ các hash trong hs. Đọc từng row group: cột Hash trước, row group
    không có hash cần thì bỏ; có thì đọc từng nhóm cột vừa ngân sách RAM."""
    f = pq.ParquetFile(path)
    want = pa.array(hs, pa.string())
    parts = []
    for i in range(f.num_row_groups):
        gate()
        h = f.read_row_group(i, columns=["Hash"], use_threads=False).column(0).cast(pa.string())
        mask = pc.is_in(h, value_set=want)
        if not pc.any(mask).as_py():
            continue
        keys = h.filter(mask).to_pandas().values
        rows = f.metadata.row_group(i).num_rows
        aggs = []
        j = 0
        while j < len(cols):
            step = max(1, int(gate() // (rows * 8 * COPIES)))
            df = f.read_row_group(i, columns=cols[j:j + step], use_threads=False).filter(mask).to_pandas()
            df.index = keys
            g = df.groupby(level=0)
            a = g.sum()
            aggs.append(pd.concat([a.add_prefix("sum:"), g.count().add_prefix("cnt:")], axis=1) if sar else a)
            j += step
        agg = pd.concat(aggs, axis=1)
        agg["_n"] = pd.Series(keys).value_counts()
        parts.append(agg)
    return pd.concat(parts).groupby(level=0).sum() if parts else pd.DataFrame()


# --- dataset: chỉ đọc hash sandbox có, gộp theo hash ngay (strace mips ~30 triệu dòng)
ds = {}
for chip in sorted({r["chip"] for r in idx}):
    hs = sorted({r["sha"] for r in idx if r["chip"] == chip})
    out = {}
    for t in ("strace", "sar", "pcap"):
        path = os.path.join(DS, chip, t + ".parquet")
        names = pq.read_schema(path).names
        if t == "strace":
            cols = [c for c in names if c.startswith("Call_")]
        elif t == "sar":
            cols = [c for c in SAR_COLS if c in names]
        else:
            cols = [c for c in PCAP_COLS if c in names]
        out[t] = read_ds(path, cols, hs, sar=(t == "sar"))
    ds[chip] = out
    print(f"<!-- dataset {chip}: {len(out['strace'])} / {len(hs)} hash sandbox có trong dataset -->", file=sys.stderr)


def sb_tables(rs):
    """Gộp bảng các lượt (lượt mới nhất mỗi hash) → tổng theo hash, cùng dạng với ds."""
    latest = {}
    for r in sorted(rs, key=lambda r: r["t"]):
        if r.get("has_features"):
            latest[r["sha"]] = r
    out = {"strace": [], "sar": [], "pcap": []}
    for sha, r in latest.items():
        for t in out:
            df = read_run(r, t)
            if df is None:
                continue
            if t == "strace":
                cols = [c for c in df.columns if c.startswith("Call_")]
                row = df[cols].sum()
            elif t == "sar":
                cols = [c for c in SAR_COLS if c in df.columns]
                row = pd.concat([df[cols].sum().add_prefix("sum:"), df[cols].count().add_prefix("cnt:")])
            else:
                cols = [c for c in PCAP_COLS if c in df.columns]
                row = df[cols].sum()
            row["_n"] = len(df)
            out[t].append(row.rename(sha))
    return {t: pd.DataFrame(v) for t, v in out.items()}


def q(s, p):
    return float(np.quantile(s, p)) if len(s) else float("nan")


def compare(chip, rs):
    sb, d = sb_tables(rs), ds[chip]
    m = {"runs": len(rs), "conv": sum(1 for r in rs if r.get("has_features")),
         "skip": sum(1 for r in rs if r.get("skipped"))}
    common = sorted(set(sb["strace"].index) & set(d["strace"].index)) if len(sb["strace"]) else []
    m["hash"] = len(common)
    if not common:
        return m
    # strace: số cửa sổ + phân bố syscall
    rw = sb["strace"].loc[common, "_n"] / d["strace"].loc[common, "_n"]
    m["st_ratio"], m["st_ok"], m["st_low"] = rw.median(), ((rw > .8) & (rw < 1.25)).mean(), (rw < .5).mean()
    calls = sorted(set(c for c in sb["strace"].columns if c.startswith("Call_")) & set(d["strace"].columns))
    a = sb["strace"].loc[common, calls].fillna(0).values.astype(float)
    b = d["strace"].loc[common, calls].fillna(0).values.astype(float)
    a /= np.maximum(a.sum(1, keepdims=True), 1)
    b /= np.maximum(b.sum(1, keepdims=True), 1)
    cos = (a * b).sum(1) / np.maximum(np.linalg.norm(a, axis=1) * np.linalg.norm(b, axis=1), 1e-12)
    m["cos"], m["cos10"] = np.median(cos), q(cos, .1)
    diff = pd.Series(b.mean(0) - a.mean(0), index=[c[5:] for c in calls]).sort_values()
    m["ds_more"] = ", ".join(f"{k} {v * 100:+.1f}" for k, v in diff[::-1][:3].items() if v > .005)
    m["sb_more"] = ", ".join(f"{k} {-v * 100:+.1f}" for k, v in diff[:3].items() if v < -.005)
    # sar
    sc = [h for h in common if h in sb["sar"].index and h in d["sar"].index]
    if sc:
        m["sar_rows"] = (sb["sar"].loc[sc, "_n"].median(), d["sar"].loc[sc, "_n"].median())
        for c in SAR_COLS:
            k = c.split(".")[-1]
            x = sb["sar"].loc[sc, "sum:" + c] / sb["sar"].loc[sc, "cnt:" + c]
            y = d["sar"].loc[sc, "sum:" + c] / d["sar"].loc[sc, "cnt:" + c]
            m["sar_" + k] = (x.median(), y.median())
    # pcap
    pcs = [h for h in common if h in d["pcap"].index]
    have = [h for h in pcs if h in sb["pcap"].index]
    m["pc_hash"] = (len(have), len(pcs))
    if have:
        rp = sb["pcap"].loc[have, "_n"] / d["pcap"].loc[have, "_n"]
        m["pc_ratio"], m["pc_low"] = rp.median(), (rp < .5).mean()
        ssum, dsum = sb["pcap"].loc[have].sum(), d["pcap"].loc[have].sum()
        m["pc"] = {c: (ssum.get(c, np.nan) / ssum["_n"], dsum.get(c, np.nan) / dsum["_n"]) for c in PCAP_COLS}
    return m


def f(x, n=2):
    return "–" if x is None or (isinstance(x, float) and np.isnan(x)) else f"{x:.{n}f}"


def pct(x):
    return "–" if x is None or np.isnan(x) else f"{x * 100:.0f}"


rows = []
for b in sorted(batches, key=lambda b: min(r["t"] for r in batches[b])):
    for chip in ("arm", "mips", "mipsel", "x86"):
        rs = [r for r in batches[b] if r["chip"] == chip]
        if rs:
            rows.append((b, chip, compare(chip, rs)))

print("# So sandbox (mẫu thật) với dataset theo đợt\n")
print(f"Nguồn: `{os.path.basename(os.path.abspath(SRC))}`, {len(idx)} lượt mẫu thật, {len(batches)} đợt. "
      "Chỉ hash có trong dataset; mỗi hash lấy lượt mới nhất trong đợt. Tỉ lệ = sandbox / dataset trên cùng hash.\n")
print("## 1. Số lượng + strace + sar\n")
print("| Đợt | Chip | Lượt | Convert / bỏ | Hash chung | strace cửa sổ sb/ds trung vị | trong 0,8–1,25 % | < ½ % "
      "| cosine syscall trung vị / p10 | sar dòng sb / ds | usr % TB sb / ds | ldavg-1 TB sb / ds |")
print("|---|---|---|---|---|---|---|---|---|---|---|---|")
for b, chip, m in rows:
    sr = m.get("sar_rows", (np.nan, np.nan))
    u = m.get("sar_usr", (np.nan, np.nan))
    la = m.get("sar_ldavg-1", (np.nan, np.nan))
    print(f"| {bname(b)} | {chip} | {m['runs']} | {m['conv']} / {m['skip']} | {m['hash']} | {f(m.get('st_ratio'))} "
          f"| {pct(m.get('st_ok', np.nan))} | {pct(m.get('st_low', np.nan))} | {f(m.get('cos'))} / {f(m.get('cos10'))} "
          f"| {f(sr[0], 0)} / {f(sr[1], 0)} | {f(u[0])} / {f(u[1])} | {f(la[0])} / {f(la[1])} |")
print("\n## 2. pcap (tỉ lệ cửa sổ có cờ / giao thức, %, sandbox / dataset)\n")
print("| Đợt | Chip | hash có pcap sb / ds | cửa sổ sb/ds trung vị | < ½ % | " + " | ".join(
    c.replace("_flag_number", "") for c in PCAP_COLS) + " |")
print("|---|---|---|---|---|" + "---|" * len(PCAP_COLS))
for b, chip, m in rows:
    pcm = m.get("pc") or {}
    ph = m.get("pc_hash", (0, 0))
    print(f"| {bname(b)} | {chip} | {ph[0]} / {ph[1]} | {f(m.get('pc_ratio'))} | {pct(m.get('pc_low', np.nan))} | "
          + " | ".join(f"{pct(pcm[c][0])} / {pct(pcm[c][1])}" if c in pcm else "–" for c in PCAP_COLS) + " |")
print("\n## 3. Syscall lệch nhất (điểm % trong phân bố, trung bình theo hash)\n")
print("| Đợt | Chip | dataset nhiều hơn | sandbox nhiều hơn |\n|---|---|---|---|")
for b, chip, m in rows:
    if m.get("hash"):
        print(f"| {bname(b)} | {chip} | {m.get('ds_more', '')} | {m.get('sb_more', '')} |")
