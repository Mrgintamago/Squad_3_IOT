"""Kiểm tra đặc trưng cộng dồn (stream_features) khớp bảng tiền tố offline (features.load_prefix), trên VALIDATION.

1. Với mỗi Hash validation và mỗi tầm của lưới (N syscall, T giây sar, N dòng pcap): đưa từng dòng của dataset vào
   SourceState, lấy vector ở đúng tầm, so với dòng của bảng tiền tố (float32). Cột của chip khác trong bảng phải là
   0 (strace) / NaN (sar, pcap), đúng như Assembler điền.
2. strace: suy ngược dãy syscall từ dòng dataset, dựng lại bằng SyscallWindow, so từng dòng (phải trùng hết).

Chạy: python src/realtime/test_stream_features.py [--max-hash N]
Ghi outputs/results/realtime/stream_parity.json
"""
from __future__ import annotations

import argparse
import json
import os
import sys
import time

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import stream_features as SF  # noqa: E402
from stream_features import F, cfg  # noqa: E402
from offline import data, splits  # noqa: E402

OUT = os.path.join(cfg.RESULTS_DIR, "realtime")
GRIDS = {"strace": list(cfg.PREFIX_STRACE_N), "sar": list(cfg.PREFIX_SAR_T), "pcap": list(cfg.PREFIX_PCAP_N)}
RTOL, ATOL = 1e-5, 1e-6


def snapshots(mod, st, X, df, grid):
    """{tầm: vector} khi đưa lần lượt từng dòng vào st."""
    out = {}
    if mod == "sar":
        sec = df["sec"].to_numpy()
        for t in grid:
            while st.n_rows < len(X) and sec[st.n_rows] < t:
                st.push(X[st.n_rows])
            out[t] = (st.vector(), st.n_rows)
        return out
    for n in grid:
        while st.n_rows < min(n, len(X)):
            st.push(X[st.n_rows])
        out[n] = (st.vector(), st.n_rows)
    return out


def check_source(mod, val, max_hash):
    grid = GRIDS[mod]
    tabs = {n: F.load_prefix(mod, n).set_index("Hash") for n in grid}
    res = {"n_hash": 0, "n_values": 0, "n_exact": 0, "n_close": 0, "max_abs": 0.0, "max_rel": 0.0,
           "n_avail_mismatch": 0, "other_arch_bad": 0, "worst": []}
    for arch, hashes in val.groupby("Arch")["Hash"]:
        hashes = list(hashes)[:max_hash]
        sp = SF.spec(mod, arch)
        runs = SF.load_runs(mod, arch, hashes, max_rows=None if mod == "sar" else max(grid))
        own = set(sp.out_names)
        other_cols = {n: [c for c in tabs[n].columns if c.startswith(sp.prefix) and c not in own] for n in grid}
        for h, df in runs.items():
            X = sp.rows(df)
            snaps = snapshots(mod, SF.SourceState(mod, arch), X, df, grid)
            res["n_hash"] += 1
            for n, (vec, n_rows) in snaps.items():
                row = tabs[n].loc[h]
                if int(row[f"n_avail_{mod}"]) != n_rows:
                    res["n_avail_mismatch"] += 1
                ref = row[sp.out_names].to_numpy(dtype=np.float32)
                both_nan = np.isnan(ref) & np.isnan(vec)
                exact = (ref == vec) | both_nan
                close = np.isclose(vec, ref, rtol=RTOL, atol=ATOL) | both_nan
                res["n_values"] += len(ref)
                res["n_exact"] += int(exact.sum())
                res["n_close"] += int(close.sum())
                fin = np.isfinite(ref) & np.isfinite(vec)
                if fin.any():
                    d = np.abs(vec[fin].astype(np.float64) - ref[fin])
                    rel = d / np.maximum(np.abs(ref[fin]), 1e-12)
                    res["max_abs"] = max(res["max_abs"], float(d.max()))
                    res["max_rel"] = max(res["max_rel"], float(rel[d > ATOL].max()) if (d > ATOL).any() else 0.0)
                bad = np.flatnonzero(~close)
                for i in bad[:3]:
                    if len(res["worst"]) < 20:
                        res["worst"].append({"arch": arch, "hash": h[:12], "n": n, "col": sp.out_names[i],
                                             "ours": float(vec[i]), "ref": float(ref[i])})
                # cột của chip khác: strace phải 0, sar/pcap phải NaN
                other = other_cols[n]
                if other:
                    o = row[other].to_numpy(dtype=np.float64)
                    res["other_arch_bad"] += int((o != 0).sum() if mod == "strace" else (~np.isnan(o)).sum())
    res["share_exact"] = res["n_exact"] / max(res["n_values"], 1)
    res["share_close"] = res["n_close"] / max(res["n_values"], 1)
    res["pass"] = (res["n_close"] == res["n_values"] and res["n_avail_mismatch"] == 0
                   and res["other_arch_bad"] == 0)
    return res


def check_window(val, max_hash):
    """Dựng lại dòng strace từ dãy syscall: mọi dòng phải trùng dataset."""
    res = {"n_hash": 0, "n_rows": 0, "n_rows_equal": 0, "n_unrecoverable": 0}
    for arch, hashes in val.groupby("Arch")["Hash"]:
        sp = SF.spec("strace", arch)
        runs = SF.load_runs("strace", arch, list(hashes)[:max_hash], max_rows=2000)
        for h, df in runs.items():
            raw = df[sp.raw_cols].to_numpy(dtype=np.float64)
            try:
                names = SF.syscalls_from_rows(raw, sp.raw_cols)
            except ValueError:
                res["n_unrecoverable"] += 1
                continue
            w = SF.SyscallWindow(arch)
            pos = {c: i for i, c in enumerate(sp.raw_cols)}
            eq = 0
            for i, name in enumerate(names):
                w.push(name)
                rebuilt = np.zeros(len(sp.raw_cols))
                for c, k in w.raw_row().items():
                    rebuilt[pos[c]] = k
                eq += bool(np.array_equal(rebuilt, raw[i]))
            res["n_hash"] += 1
            res["n_rows"] += len(names)
            res["n_rows_equal"] += eq
    res["pass"] = res["n_rows"] == res["n_rows_equal"] and res["n_unrecoverable"] == 0
    return res


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--max-hash", type=int, default=None, help="tối đa bao nhiêu Hash mỗi chip (mặc định: tất cả)")
    a = ap.parse_args()
    base = data.aligned()
    split = splits.get_split(base)
    val = base[base["Hash"].isin(set(split["val"]))][["Hash", "Arch"]]
    out = {"split_id": split["split_id"], "part": "val", "rtol": RTOL, "atol": ATOL}
    for mod in SF.SOURCES:
        t = time.time()
        out[mod] = check_source(mod, val, a.max_hash)
        out[mod]["seconds"] = round(time.time() - t, 1)
        print(mod, json.dumps({k: v for k, v in out[mod].items() if k != "worst"}))
    t = time.time()
    out["strace_window"] = check_window(val, a.max_hash if a.max_hash else 300)
    out["strace_window"]["seconds"] = round(time.time() - t, 1)
    print("strace_window", json.dumps(out["strace_window"]))
    out["pass"] = all(out[k]["pass"] for k in (*SF.SOURCES, "strace_window"))
    os.makedirs(OUT, exist_ok=True)
    with open(os.path.join(OUT, "stream_parity.json"), "w", encoding="utf-8") as f:
        json.dump(out, f, indent=1, ensure_ascii=False)
    print("PASS" if out["pass"] else "FAIL")
    return 0 if out["pass"] else 1


if __name__ == "__main__":
    sys.exit(main())
