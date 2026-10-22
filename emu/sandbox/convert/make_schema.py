#!/usr/bin/env python3
"""Ghi hợp đồng cột của dataset (thứ tự cột + kiểu Arrow) cho từng chip, từng nguồn: convert/schema/<chip>_<nguồn>.json.

Đầu ra của convert/ phải giống hệt dataset/<chip>/{strace,sar,pcap}.parquet để src/ dùng lại không sửa. Chỉ đọc
schema (metadata) của parquet, không đọc dữ liệu. Chạy lại khi dataset đổi:
    python3 emu/sandbox/convert/make_schema.py
"""
import json
import os
import sys

import pyarrow.parquet as pq

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.normpath(os.path.join(HERE, "..", "..", "..", "src")))
import config as cfg  # noqa: E402  (đường dẫn dataset của src/)

CHIPS = ["arm", "mips", "mipsel", "x86"]
SOURCES = ["strace", "sar", "pcap"]


def main():
    out_dir = os.path.join(HERE, "schema")
    os.makedirs(out_dir, exist_ok=True)
    for chip in CHIPS:
        paths = cfg.get_arch_paths(chip)
        for src in SOURCES:
            f = pq.ParquetFile(paths[src])
            cols = [[fld.name, str(fld.type)] for fld in f.schema_arrow]
            doc = {"chip": chip, "source": src, "rows_in_dataset": f.metadata.num_rows,
                   "from": os.path.relpath(paths[src], cfg.PROJECT_ROOT), "columns": cols}
            p = os.path.join(out_dir, f"{chip}_{src}.json")
            with open(p, "w") as fh:
                json.dump(doc, fh, ensure_ascii=False, indent=0)
                fh.write("\n")
            print(f"{chip} {src}: {len(cols)} cột → {os.path.relpath(p, cfg.PROJECT_ROOT)}")


if __name__ == "__main__":
    main()
