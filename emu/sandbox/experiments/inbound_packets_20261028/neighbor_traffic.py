"""Gói "lạ" (sar irec − idel: tới máy IoT nhưng không giao lên) trong dataset có phải trả lời cho chính mẫu không?
Chia hash mã độc (bỏ hash test, D16) theo lượng gói chính mẫu gửi (txpck): mẫu gần như im mà vẫn nhận nhiều gói lạ →
lưu lượng của máy khác chạy cùng lúc. Lành tính (đợt riêng) để đối chiếu. Chỉ đọc dataset.
python -I -X utf8 neighbor_traffic.py <dataset> <split_offline.json> > neighbor_traffic.md
"""
import json
import sys

import pandas as pd

sys.stdout.reconfigure(newline="\n")   # Windows: print ra file mặc định CRLF → luôn LF (gửi sang Ubuntu / git)

DS, SPLIT = sys.argv[1:3]
test = set(json.load(open(SPLIT, encoding="utf-8"))["test"])
N = "network."
RX, TX, IREC, IDEL = (N + c for c in ("net-dev[1].rxpck", "net-dev[1].txpck", "net-ip.irec", "net-ip.idel"))
BINS = (("tx < 1 (gần như im)", 0, 1), ("tx 1–5", 1, 5), ("tx 5–20", 5, 20), ("tx ≥ 20", 20, float("inf")))
print("# Gói lạ (irec − idel, gói / giây) theo lượng gửi của chính mẫu — dataset, bỏ hash test\n")
for chip in ("mips", "mipsel", "x86"):                  # ARM: sar dataset không có bộ đếm IP
    d = pd.read_parquet(f"{DS}/{chip}/sar.parquet", columns=[RX, TX, IREC, IDEL, "Hash", "MalwareFamily"])
    d = d[~d.Hash.isin(test)]
    for c in (RX, TX, IREC, IDEL):
        d[c] = pd.to_numeric(d[c], errors="coerce")
    d["la"] = d[IREC] - d[IDEL]
    g = d.groupby("Hash").agg(fam=("MalwareFamily", "first"), tx=(TX, "mean"), la=("la", "mean"))
    m, b = g[g.fam != "Benign"], g[g.fam == "Benign"]
    print(f"## {chip}: {len(m)} hash mã độc, tương quan (lạ, tx) = {m.la.corr(m.tx):.2f}; lành tính {len(b)} hash: "
          f"lạ trung vị {b.la.median():.1f}\n")
    print("| nhóm | hash | lạ: trung vị | p25 | p75 | p90 |\n|---|---|---|---|---|---|")
    for lab, lo, hi in BINS:
        s = m[(m.tx >= lo) & (m.tx < hi)]
        if len(s):
            print(f"| {lab} | {len(s)} | {s.la.median():.1f} | {s.la.quantile(.25):.1f} | {s.la.quantile(.75):.1f} | "
                  f"{s.la.quantile(.9):.1f} |")
    print()
