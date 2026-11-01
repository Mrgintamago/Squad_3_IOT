"""Chạy trên Ubuntu: in index.jsonl các lượt MẪU THẬT đã convert (có features/), để kéo về laptop so với dataset.
python3 export_runs.py <SBX_VAR> [loại lượt ..., mặc định sample; vd sample benign] > index.jsonl"""
import glob
import json
import os
import sys

var = sys.argv[1]
kinds = sys.argv[2:] or ["sample"]
for f in sorted(glob.glob(os.path.join(var, "runs", "*", "*", "run.json"))):
    run = os.path.dirname(f)
    try:
        r = json.load(open(f))
    except (OSError, ValueError):
        continue
    if r.get("kind") not in kinds:
        continue
    c = r.get("convert") or {}
    print(json.dumps({"chip": r.get("chip") or os.path.basename(os.path.dirname(run)), "run": os.path.basename(run), "kind": r.get("kind"),
                      "sha": r.get("sha256"), "started": r.get("started"), "status": r.get("status"),
                      "subset": c.get("subset"), "skipped": c.get("skipped"), "label": c.get("label"),
                      "has_features": os.path.isfile(os.path.join(run, "features", "strace.parquet")),
                      "vcpu": (r.get("provenance") or {}).get("vcpu"), "realtime": r.get("realtime"),
                      "qemu": " ".join((r.get("provenance") or {}).get("qemu") or [])[22:27],
                      "silent": bool((r.get("fake_net") or {}).get("silent")) if isinstance(r.get("fake_net"), dict) else False}))
