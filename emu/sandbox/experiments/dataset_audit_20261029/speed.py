"""C3: tốc độ giả lập — cùng hash mã độc, sandbox chậm hơn CIC bao nhiêu?
Mỗi hash: CPU máy IoT trong sar (usr, sys, idle %, trung vị 10–120 s), số dòng strace (= syscall) và số cửa sổ pcap
trong 120 s đầu (theo giờ của dòng, *_time.parquet không có ở dataset nên dùng: strace = tổng dòng / thời lượng sar,
pcap = Number × IAT như đồng hồ pcap của Tâm), so tỉ số sandbox / dataset theo chip và nhóm.
python -I -X utf8 speed.py <nhóm>=<thư mục bố cục dataset> ... > speed.md
"""
import json
import os
import sys

import duckdb
import numpy as np
import pandas as pd

sys.stdout.reconfigure(newline="\n")
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", "..", ".."))
test = set(json.load(open(os.path.join(ROOT, "outputs/results/offline/split_offline.json"), encoding="utf-8"))["test"])
CPU = ["cpu-load[0].usr", "cpu-load[0].sys", "cpu-load[0].idle"]


def per_hash(root, chip, hashes=None):
    con = duckdb.connect()
    w = ""
    if hashes is not None:
        con.register("w", pd.DataFrame({"Hash": list(hashes)}))
        w = "WHERE Hash IN (SELECT Hash FROM w)"
    p = lambda t: os.path.join(root, chip, t + ".parquet")  # noqa: E731
    sar = con.sql(f"SELECT Hash, timestamp, {', '.join(chr(34) + c + chr(34) for c in CPU)} FROM read_parquet('{p('sar')}') {w}").df()
    st = con.sql(f"SELECT Hash, count(*) n FROM read_parquet('{p('strace')}') {w} GROUP BY Hash").df()
    pc = con.sql(f"SELECT Hash, count(*) n, median(IAT) iat, median(Rate) rate FROM read_parquet('{p('pcap')}') {w} GROUP BY Hash").df()
    con.close()
    ts = pd.to_datetime(sar.timestamp)
    sar["sec"] = (ts - ts.groupby(sar.Hash).transform("min")).dt.total_seconds()
    dur = sar.groupby("Hash").sec.max() + 1
    cpu = sar[(sar.sec >= 10) & (sar.sec < 120)].groupby("Hash")[CPU].median()
    out = cpu.join(dur.rename("dur")).join(st.set_index("Hash").n.rename("strace_n")) \
        .join(pc.set_index("Hash")[["n", "iat", "rate"]].rename(columns={"n": "pcap_n"}))
    out["syscall_per_s"] = out.strace_n / out.dur
    return out[~out.index.isin(test)]


print("# Tốc độ giả lập: sandbox vs dataset cùng hash\n")
print("Trung vị theo hash. `busy` = 100 − idle (%). syscall/s = số dòng strace / thời lượng sar. Tỉ số = trung vị"
      " của (sandbox / dataset) từng hash.\n")
print("| Nhóm | chip | hash | busy sb / ds | usr sb / ds | sys sb / ds | syscall/s sb / ds | tỉ số syscall/s |"
      " cửa sổ pcap tỉ số | IAT pcap sb / ds |")
print("|---|---|---|---|---|---|---|---|---|---|")
for a in sys.argv[1:]:
    name, root = a.split("=", 1)
    for chip in sorted(c for c in os.listdir(root) if os.path.isdir(os.path.join(root, c))):
        sb = per_hash(root, chip)
        ds = per_hash(os.path.join(ROOT, "dataset"), chip, set(sb.index))
        j = sb.join(ds, lsuffix="_sb", rsuffix="_ds", how="inner")
        if j.empty:
            continue
        busy_sb, busy_ds = 100 - j["cpu-load[0].idle_sb"], 100 - j["cpu-load[0].idle_ds"]
        r = lambda c: np.nanmedian(j[c + "_sb"] / j[c + "_ds"])  # noqa: E731
        med = lambda c: f"{j[c + '_sb'].median():.3g} / {j[c + '_ds'].median():.3g}"  # noqa: E731
        print(f"| {name} | {chip} | {len(j)} | {busy_sb.median():.0f} / {busy_ds.median():.0f} | {med('cpu-load[0].usr')} |"
              f" {med('cpu-load[0].sys')} | {med('syscall_per_s')} | {r('syscall_per_s'):.2f} | {r('pcap_n'):.2f} |"
              f" {med('iat')} |")
