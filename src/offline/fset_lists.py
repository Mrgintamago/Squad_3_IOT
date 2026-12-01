"""Danh sách cột của 2 bộ đặc trưng ứng viên D22 (Thuyên, feature/analysis) và cách chia lượt sandbox thành 2 nửa.

  C: final_features.json (62 cột: 40 strace_sem_* + 22 pcap_*), F: final_features_F.json (276 cột strace_sem_*, 92 lời gọi).
  Nửa theo Hash (tất định, không cần lưu bảng chia): 0 -> "select" (dùng chọn bộ, D23), 1 -> "holdout" (giữ lại báo cáo).
"""
import hashlib
import json
import os

import config as cfg

DIR = os.path.join(cfg.RESULTS_DIR, "offline", "final_features")
FILES = {"C": "final_features.json", "F": "final_features_F.json"}
PREFIX = {"strace": "strace_sem_", "pcap": "pcap_"}


def load(name: str) -> dict:
    """{'features': [...], 'by_source': {nguồn: [...]}, 'syscalls': [...] (chỉ F), 'list_sha1': ...}"""
    with open(os.path.join(DIR, FILES[name]), encoding="utf-8") as f:
        d = json.load(f)
    feats = list(d["features"])
    by = {m: [c for c in feats if c.startswith(p)] for m, p in PREFIX.items()}
    other = set(feats) - {c for v in by.values() for c in v}
    if other:
        raise ValueError(f"bộ {name} có cột không thuộc strace / pcap: {sorted(other)[:5]}")
    return {"features": feats, "by_source": {m: v for m, v in by.items() if v}, "syscalls": d.get("syscalls", []),
            "list_sha1": hashlib.sha1("\n".join(sorted(feats)).encode()).hexdigest()[:12]}


def half(h: str) -> str:
    return "select" if int(hashlib.sha256(str(h).encode()).hexdigest()[:8], 16) % 2 == 0 else "holdout"
