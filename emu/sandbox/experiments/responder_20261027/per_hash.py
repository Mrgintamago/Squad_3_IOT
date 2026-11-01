"""So lại các đợt khi BỎ một số hash (vd hash hay phá máy IoT, cụt strace): tổng / hash của vài syscall chính, từng đợt.
python -I -X utf8 per_hash.py <thư mục kéo về (index.jsonl + runs/)> <chip> <tiền tố hash bỏ,...>
Đợt = tập convert + giờ bắt đầu sớm nhất (như dist.py); hash chạy nhiều lần trong đợt lấy lượt mới nhất. Kèm cờ lỗi lượt.
"""
import collections
import json
import os
import sys

import pandas as pd

sys.stdout.reconfigure(newline="\n")   # Windows: print ra file mặc định CRLF → luôn LF (gửi sang Ubuntu / git)

SRC, CHIP, DROP = sys.argv[1], sys.argv[2], tuple(sys.argv[3].split(","))
CALLS = ["Call_sendto", "Call_socket", "Call_recvfrom"]
idx = [json.loads(l) for l in open(os.path.join(SRC, "index.jsonl"), encoding="utf8")]
groups = collections.defaultdict(dict)
for r in sorted(idx, key=lambda r: r["started"]):
    if r["chip"] == CHIP:
        groups[r["subset"]][r["sha"]] = r
rows = {}
for sub, rs in groups.items():
    for keep, name in ((lambda h: True, "đủ"), (lambda h: not h.startswith(DROP), "bỏ")):
        hs = [h for h in rs if keep(h)]
        tot = collections.Counter()
        win = 0
        for h in hs:
            st = pd.read_parquet(os.path.join(SRC, "runs", CHIP, rs[h]["run"], "features", "strace.parquet"),
                                 columns=CALLS)
            tot.update(st.sum().to_dict())
            win += len(st)
        t0 = min(rs[h]["started"] for h in rs)[11:16]
        rows[f"{t0} {sub} ({name}, {len(hs)})"] = {"cửa sổ / hash": win / len(hs),
                                                  **{c: tot[c] / len(hs) for c in CALLS}}
print(pd.DataFrame(rows).T.sort_index().round(0).to_markdown())
