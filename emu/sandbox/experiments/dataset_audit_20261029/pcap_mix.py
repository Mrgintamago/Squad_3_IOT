"""C4: thành phần pcap trong 50 cửa sổ đầu (phần E9 nhìn) — dataset vs sandbox.
Mỗi hash: trung bình các cột tỉ lệ (Telnet, TCP, UDP, DHCP, DNS, ICMP, HTTP, ARP, cờ) + số cửa sổ (≤ 50) + IAT trung vị;
rồi trung vị theo hash. Mã độc cùng hash; lành tính so Benign dataset (train + val, mẫu 150 / chip).
python -I -X utf8 pcap_mix.py <nhóm>=<thư mục>[:benign] ... > pcap_mix.md
"""
import json
import os
import random
import sys

import duckdb
import pandas as pd

sys.stdout.reconfigure(newline="\n")
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", "..", ".."))
split = json.load(open(os.path.join(ROOT, "outputs/results/offline/split_offline.json"), encoding="utf-8"))
seen, test = set(split["train"]) | set(split["val"]), set(split["test"])
COLS = ["Telnet", "TCP", "UDP", "DHCP", "DNS", "ICMP", "HTTP", "ARP", "syn_flag_number", "ack_flag_number",
        "rst_flag_number", "Time_To_Live", "Header_Length"]
N = 50


def mix(path, hashes=None):
    con = duckdb.connect()
    w = ""
    if hashes is not None:
        con.register("w", pd.DataFrame({"Hash": list(hashes)}))
        w = "WHERE Hash IN (SELECT Hash FROM w)"
    q = ", ".join(f'"{c}"' for c in COLS)
    df = con.sql(f"""SELECT Hash, {q}, IAT FROM (SELECT *, row_number() OVER (PARTITION BY Hash ORDER BY file_row_number) k
                     FROM read_parquet('{path}', file_row_number=true) {w}) WHERE k <= {N}""").df()
    con.close()
    df = df[~df.Hash.isin(test)]
    g = df.groupby("Hash")
    out = g[COLS].mean()
    out["windows"] = g.size()
    out["IAT"] = g.IAT.median()
    return out


rows = {}
for a in sys.argv[1:]:
    name, root = a.split("=", 1)
    benign = root.endswith(":benign")
    root = root[:-len(":benign")] if benign else root
    for chip in sorted(c for c in os.listdir(root) if os.path.isfile(os.path.join(root, c, "pcap.parquet"))):
        ds_path = os.path.join(ROOT, "dataset", chip, "pcap.parquet")
        sb = mix(os.path.join(root, chip, "pcap.parquet"))
        if benign:
            key = ("ds Benign", chip)
            if key not in rows:
                lab = duckdb.sql(f"SELECT DISTINCT Hash FROM read_parquet('{ds_path}') WHERE MalwareFamily = 'Benign'").df().Hash
                rows[key] = mix(ds_path, random.Random(0).sample(sorted(set(lab) & seen), 150)).median()
        else:
            rows[(f"ds ({name})", chip)] = mix(ds_path, set(sb.index)).median()
        rows[(name, chip)] = sb.median()
t = pd.DataFrame(rows).T
print(f"# Thành phần pcap, {N} cửa sổ đầu (trung vị theo hash)\n")
print("| nhóm | chip | " + " | ".join(t.columns) + " |\n|---|---|" + "---|" * len(t.columns))
for (g, chip), r in sorted(t.iterrows(), key=lambda x: (x[0][1], x[0][0])):
    print(f"| {g} | {chip} | " + " | ".join(f"{v:.3g}" for v in r) + " |")
