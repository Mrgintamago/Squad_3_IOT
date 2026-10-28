"""Tỉ lệ lọt gói hàng xóm (NB_<CHIP> trong net/responder.conf) đo từ dataset.
Mẫu im (tx card WAN < 1 gói / s) nhận gần như toàn gói lạ (SYN Telnet TTL ~63 của máy bên cạnh, xem README mục 4) →
lọt / giây ≈ rx của mẫu im. Máy bên cạnh là mẫu bất kỳ cùng chip → gửi trung bình = tx trung bình mọi hash mã độc.
p = rx_mẫu_im / ((số máy cùng lúc − 1) × tx_trung_bình): xác suất mỗi gói đi ra của 1 máy được chép sang 1 máy khác.
Số máy cùng lúc của CIC theo D14 (ARM 2, còn lại 3). Bỏ hash test (D16). Chỉ đọc dataset.
python -I -X utf8 neighbor_calib.py <dataset> <split_offline.json>
"""
import json
import sys

import pandas as pd
import pyarrow.parquet as pq

sys.stdout.reconfigure(newline="\n")

DS, SPLIT = sys.argv[1:3]
CIC_SLOTS = {"arm": 2, "mips": 3, "mipsel": 3, "x86": 3}     # D14
test = set(json.load(open(SPLIT, encoding="utf-8"))["test"])
for chip, n in CIC_SLOTS.items():
    f = f"{DS}/{chip}/sar.parquet"
    names = pq.read_schema(f).names
    devs = sorted({c.split("].")[0] + "]" for c in names if c.startswith("network.net-dev[")})
    d = pd.read_parquet(f, columns=["Hash", "MalwareFamily"] + [f"{x}.{k}" for x in devs for k in ("rxpck", "txpck")])
    d = d[~d.Hash.isin(test) & (d.MalwareFamily != "Benign")].drop(columns="MalwareFamily")
    g = d.apply(pd.to_numeric, errors="coerce").assign(Hash=d.Hash).groupby("Hash").mean()
    wan = max(devs, key=lambda x: g[f"{x}.txpck"].mean())          # card ra Internet = card gửi nhiều nhất
    rx, tx = g[f"{wan}.rxpck"], g[f"{wan}.txpck"]
    im = rx[tx < 1]
    p = im.mean() / ((n - 1) * tx.mean())
    print(f"{chip}: card {wan} | {len(g)} hash, tx TB {tx.mean():.1f}/s | {len(im)} mẫu im: rx TB {im.mean():.1f}/s "
          f"(trung vị {im.median():.1f}) | {n} máy → NB_{chip.upper()}={p:.3f}")
