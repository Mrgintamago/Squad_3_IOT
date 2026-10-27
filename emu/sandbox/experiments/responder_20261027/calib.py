"""Tỉ lệ "Internet trả lời" theo chip, đo từ dataset (mọi hash mã độc, bỏ Benign) → hiệu chỉnh responder (k).
  python -I -X utf8 calib.py <dataset> > calib.md      (in thêm khối responder.conf ở cuối)

sar: bộ đếm trong kernel máy IoT, đổi về tổng mỗi lượt (giá trị / giây × interval), trung vị theo hash.
  card chính: card không phải lo / br-lan / hwsim0 có txpck lớn nhất. ARM không có net-tcp / net-ip (cả dataset lẫn
  sandbox) → chỉ net-dev.
pcap: phần trăm cửa sổ (10 gói) có cờ / giao thức; TTL là TB cửa sổ (trộn gói đi 64 với gói về) → chỉ dùng phân vị.
"""
import os
import sys

import numpy as np
import pandas as pd
import pyarrow.parquet as pq

sys.stdout.reconfigure(newline="\n")   # Windows: print ra file mặc định CRLF → luôn LF (gửi sang Ubuntu / git)

DS = sys.argv[1]
SAR = ["network.net-tcp.active", "network.net-etcp.atmptf", "network.net-tcp.iseg", "network.net-tcp.oseg",
       "network.net-etcp.orsts", "network.net-etcp.estres", "network.net-ip.irec", "network.net-ip.idel",
       "network.net-icmp.imsg", "network.net-eicmp.idstunr", "network.net-eicmp.itmex", "network.net-udp.idgm",
       "network.net-udp.odgm", "network.net-udp.noport"]
DEV = [f"network.net-dev[{i}].{k}" for i in range(4) for k in ("iface", "rxpck", "txpck")]
PCAP = ["syn_flag_number", "rst_flag_number", "ack_flag_number", "fin_flag_number", "ICMP", "DNS", "UDP", "TCP",
        "Time_To_Live", "IAT"]
conf = []
for chip in ("arm", "mips", "mipsel", "x86"):
    p = os.path.join(DS, chip, "sar.parquet")
    have = set(pq.read_schema(p).names)
    t = pq.read_table(p, columns=["Hash", "MalwareFamily", "interval"] + [c for c in SAR + DEV if c in have]).to_pandas()
    t = t[t.MalwareFamily.astype(str) != "Benign"]
    iv = pd.to_numeric(t["interval"], errors="coerce").fillna(1)
    tot = {}
    for c in SAR:
        if c in t:
            tot[c.split(".")[-1]] = pd.to_numeric(t[c], errors="coerce") * iv
    best, bi = -1, None
    for i in range(4):
        n = f"network.net-dev[{i}].iface"
        if n not in t:
            continue
        name = t[n].dropna().astype(str).mode()
        if name.empty or name.iloc[0] in ("lo", "br-lan", "hwsim0"):
            continue
        tx = pd.to_numeric(t[f"network.net-dev[{i}].txpck"], errors="coerce").sum()
        if tx > best:
            best, bi = tx, i
    tot["rxpck"] = pd.to_numeric(t[f"network.net-dev[{bi}].rxpck"], errors="coerce") * iv
    tot["txpck"] = pd.to_numeric(t[f"network.net-dev[{bi}].txpck"], errors="coerce") * iv
    df = pd.DataFrame(tot)
    df["Hash"] = t["Hash"].values
    per = df.groupby("Hash").sum(min_count=1)
    n = len(per)
    med = per.median()
    q90 = per.quantile(0.9)
    iface = t[f"network.net-dev[{bi}].iface"].dropna().astype(str).mode().iloc[0]
    print(f"## {chip}: {n} hash mã độc, card chính `{iface}`\n")
    print("| bộ đếm (tổng / lượt 120 s) | trung vị | p90 | hash có > 0 |\n|---|---|---|---|")
    for c in per.columns:
        if per[c].notna().any():
            print(f"| {c} | {med[c]:.1f} | {q90[c]:.1f} | {(per[c] > 0).mean() * 100:.0f} % |")
    rx_tx = (per.rxpck / per.txpck.replace(0, np.nan)).median()
    # pcap
    pp = os.path.join(DS, chip, "pcap.parquet")
    pc = pq.read_table(pp, columns=["MalwareFamily"] + PCAP).to_pandas()
    pc = pc[pc.MalwareFamily.astype(str) != "Benign"]
    fr = {c: (pd.to_numeric(pc[c], errors="coerce") > 0).mean() for c in PCAP if c not in ("Time_To_Live", "IAT")}
    ttl = pd.to_numeric(pc["Time_To_Live"], errors="coerce").dropna()
    print(f"\npcap {len(pc)} cửa sổ: " + ", ".join(f"{k.replace('_flag_number', '')} {v * 100:.1f} %" for k, v in fr.items()))
    print(f"TTL (TB cửa sổ) phân vị 5/25/50/75/95: {np.percentile(ttl, [5, 25, 50, 75, 95]).round(1).tolist()}; "
          f"cửa sổ TTL < 64: {(ttl < 63.5).mean() * 100:.1f} %\n")
    g = lambda k: med.get(k, np.nan)
    conf.append((chip, iface, rx_tx, g("txpck"), g("idstunr"), g("itmex"), g("idgm"), g("odgm"), g("iseg"), g("orsts"),
                 fr.get("rst_flag_number"), fr.get("ack_flag_number"), fr.get("ICMP")))
    del t, pc

print("## Tóm tắt cho responder.conf\n")
print("| chip | card | rx/tx | tx / lượt | ICMP unreach / lượt | ICMP time-ex / lượt | UDP nhận / gửi | TCP iseg | "
      "pcap RST / ACK / ICMP % |\n|---|---|---|---|---|---|---|---|---|")
for c, iface, rt, tx, un, te, ui, uo, isg, ors, rst, ack, icmp in conf:
    f = lambda x, d=1: "–" if x is None or (isinstance(x, float) and np.isnan(x)) else f"{x:.{d}f}"
    print(f"| {c} | {iface} | {f(rt, 2)} | {f(tx, 0)} | {f(un)} | {f(te)} | {f(ui)} / {f(uo)} | {f(isg)} | "
          f"{f(rst * 100 if rst is not None else None)} / {f(ack * 100 if ack is not None else None)} / "
          f"{f(icmp * 100 if icmp is not None else None)} |")
