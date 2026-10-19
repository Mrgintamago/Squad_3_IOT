"""
Chạy script này TRƯỚC KHI chạy pipeline chính, ngay sau khi tải xong dữ liệu.
In ra tên cột thật + vài dòng mẫu để đối chiếu với config.py.

Cách chạy:
    python inspect_columns.py /duong/dan/toi/sar.parquet
    python inspect_columns.py /duong/dan/toi/strace.parquet --strace
"""

import sys
import pyarrow.parquet as pq
import pandas as pd


def inspect_file(path: str, is_strace: bool = False, n_preview_rows: int = 5):
    print(f"\n{'='*70}")
    print(f"FILE: {path}")
    print(f"{'='*70}")

    parquet_file = pq.ParquetFile(path)
    schema = parquet_file.schema_arrow
    print(f"\nTổng số cột: {len(schema.names)}")
    print(f"Tổng số dòng (metadata): {parquet_file.metadata.num_rows:,}")

    print(f"\n--- DANH SÁCH TÊN CỘT ---")
    for i, name in enumerate(schema.names):
        print(f"  [{i:3d}] {name}  ({schema.field(name).type})")

    # Đọc thử batch đầu tiên để xem dữ liệu mẫu (an toàn với RAM, không load hết file)
    print(f"\n--- {n_preview_rows} DÒNG MẪU ĐẦU TIÊN ---")
    first_batch = next(parquet_file.iter_batches(batch_size=n_preview_rows))
    preview_df = first_batch.to_pandas()
    print(preview_df.to_string())

    # Nếu là STRACE, liệt kê các cột Call_* tìm được (đã xác nhận cấu trúc
    # thật: mỗi dòng là 1 cửa sổ 20-syscall đã đếm sẵn, cột đặc trưng bắt đầu
    # bằng "Call_", VD Call_read, Call_write, Call_connect...)
    if is_strace:
        call_cols = [c for c in preview_df.columns if c.startswith("Call_")]
        print(f"\n--- SỐ CỘT Call_* TÌM THẤY: {len(call_cols)} ---")
        print(call_cols[:20], "..." if len(call_cols) > 20 else "")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print("Cách dùng: python inspect_columns.py <đường_dẫn_file.parquet> [--strace]")
        sys.exit(1)

    file_path = sys.argv[1]
    is_strace_flag = "--strace" in sys.argv
    inspect_file(file_path, is_strace=is_strace_flag)
