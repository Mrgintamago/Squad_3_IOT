"""Ghép features từng lượt (runs/<chip>/<lượt>/features/, kéo về bằng analyze.sh hoặc tar) thành bố cục dataset
<ra>/<nhóm>/<chip>/{strace,sar,pcap}.parquet để e9_contrib.py đọc như một thư mục xuất. Mỗi hash giữ lượt mới nhất.
python -I -X utf8 materialize.py <thư mục kéo về (index.jsonl + runs/)> <ra> "<nhóm>=<subset>[@từ@đến]" ...
  subset: tên tập convert trong index (vd silent+resp-443482+nb-9eb7bc+q62+hw8x3); từ / đến: lọc started[:16] (tuỳ chọn)
"""
import json
import os
import sys

import pyarrow as pa
import pyarrow.parquet as pq

SRC, OUT = sys.argv[1:3]
idx = sorted((json.loads(l) for l in open(os.path.join(SRC, "index.jsonl"), encoding="utf8")), key=lambda r: r["started"])
for arg in sys.argv[3:]:
    name, spec = arg.split("=", 1)
    subset, a, b = (spec.split("@") + ["", ""])[:3]
    sel = {}
    for r in idx:
        if r["subset"] == subset and r.get("has_features") and (not a or a <= r["started"][:16] < b):
            sel[(r["chip"], r["sha"])] = r
    for chip in sorted({c for c, _ in sel}):
        d = os.path.join(OUT, name, chip)
        os.makedirs(d, exist_ok=True)
        for tab in ("strace", "sar", "pcap"):
            fs = [p for p in (os.path.join(SRC, "runs", chip, r["run"], "features", tab + ".parquet")
                              for (c, _), r in sel.items() if c == chip) if os.path.isfile(p)]
            if fs:
                pq.write_table(pa.concat_tables([pq.read_table(p) for p in fs], promote_options="default"),
                               os.path.join(d, tab + ".parquet"))
        print(name, chip, sum(c == chip for c, _ in sel), "lượt")
