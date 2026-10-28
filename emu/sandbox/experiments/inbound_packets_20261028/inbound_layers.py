"""Gói nhận của máy IoT thiếu ở đâu? sar dataset vs sandbox, CÙNG hash, trung bình mỗi giây qua mọi giây của mọi hash,
tách theo từng lớp đếm của kernel: card mạng (rxpck, rxmcst) → IP (irec: mọi gói IP tới; idel: giao lên TCP / UDP / ICMP;
iadrerr: sai địa chỉ) → TCP iseg / UDP idgm (+ noport) / ICMP imsg (+ idstunr, itmex). Phần rxpck không thành irec là
gói không phải IP (ARP...) hoặc không dành cho máy. Chỉ đọc bảng sar, không dùng mô hình.
python -I -X utf8 inbound_layers.py <thư mục kéo về (index.jsonl + runs/), đã bỏ hash test> <dataset> > inbound_layers.md
"""
import json
import os
import sys

import pandas as pd

sys.stdout.reconfigure(newline="\n")   # Windows: print ra file mặc định CRLF → luôn LF (gửi sang Ubuntu / git)

SRC, DS = sys.argv[1:3]
N = "network."
COLS = [("card: rxpck", "net-dev[{i}].rxpck"), ("card: rxmcst (multicast)", "net-dev[{i}].rxmcst"),
        ("card: txpck", "net-dev[{i}].txpck"),
        ("IP irec (mọi gói IP tới)", "net-ip.irec"), ("IP idel (giao lên tầng trên)", "net-ip.idel"),
        ("IP fwddgm (chuyển tiếp)", "net-ip.fwddgm"), ("IP orq (gói IP tự gửi)", "net-ip.orq"),
        ("IP iadrerr (sai địa chỉ)", "net-eip.iadrerr"), ("IP idisc", "net-eip.idisc"),
        ("IP iukwnpr (giao thức lạ)", "net-eip.iukwnpr"), ("IP onort (không có đường)", "net-eip.onort"),
        ("TCP iseg", "net-tcp.iseg"), ("TCP isegerr", "net-etcp.isegerr"), ("TCP orsts (RST gửi)", "net-etcp.orsts"),
        ("UDP idgm", "net-udp.idgm"), ("UDP noport", "net-udp.noport"),
        ("ICMP imsg", "net-icmp.imsg"), ("ICMP idstunr", "net-eicmp.idstunr"), ("ICMP itmex", "net-eicmp.itmex"),
        ("ICMP iech (ping tới)", "net-icmp.iech")]
idx = [json.loads(l) for l in open(os.path.join(SRC, "index.jsonl"), encoding="utf8")]
print("# Gói nhận của máy IoT: dataset vs sandbox (cùng hash, gói / giây)\n")
print(f"Nguồn sandbox: `{os.path.basename(os.path.normpath(SRC))}` ({len(idx)} lượt, đã bỏ hash test). Card: dòng ghi "
      "tên card có nhiều gói nhận nhất của chip đó.\n")
for chip in ("arm", "mips", "mipsel", "x86"):
    runs = {r["sha"]: r for r in idx if r["chip"] == chip}
    if not runs:
        continue
    sb = []
    for h, r in runs.items():
        p = os.path.join(SRC, "runs", chip, r["run"], "features", "sar.parquet")
        if os.path.isfile(p):
            sb.append(pd.read_parquet(p))
    sb = pd.concat(sb, ignore_index=True)
    ds = pd.read_parquet(os.path.join(DS, chip, "sar.parquet"))
    ds = ds[ds["Hash"].isin(sb["Hash"].unique())]
    # card có nhiều gói nhận nhất trong dataset (lo bỏ qua)
    best = max((i for i in range(4) if f"{N}net-dev[{i}].rxpck" in ds and
                (ds.get(f"{N}net-dev[{i}].iface").astype(str) != "lo").any()),
               key=lambda i: pd.to_numeric(ds[f"{N}net-dev[{i}].rxpck"], errors="coerce").mean())
    names = {k: sorted(set(map(str, d[f"{N}net-dev[{best}].iface"].dropna())))[:3] for k, d in (("ds", ds), ("sb", sb))}
    print(f"## {chip}: {sb['Hash'].nunique()} hash, dataset {len(ds)} giây / sandbox {len(sb)} giây; card "
          f"net-dev[{best}] = dataset {names['ds']}, sandbox {names['sb']}\n")
    print("| bộ đếm | dataset | sandbox | sandbox / dataset |\n|---|---|---|---|")
    for lab, c in COLS:
        col = N + c.format(i=best)
        if col not in ds or col not in sb:
            print(f"| {lab} | — | — | (không có cột) |")
            continue
        a, b = pd.to_numeric(ds[col], errors="coerce").mean(), pd.to_numeric(sb[col], errors="coerce").mean()
        print(f"| {lab} | {a:.2f} | {b:.2f} | {b / a:.2f} |" if a else f"| {lab} | {a:.2f} | {b:.2f} | — |")
    print()
