"""sar.out → bảng 1 dòng/giây, giống dataset/<chip>/sar.parquet.

Giải mã bằng `sadf -j sar.out -- -A` của đúng bản sysstat đã ghi file (11.6.0 cho ARM, 12.7.5 cho 3 chip kia),
build ghim bởi setup/build_sadf.sh vào ~/sandbox_var/tools/sadf-<bản>/ (giá trị trùng khít sadf chạy trong máy IoT:
handoff realtime mục 13). Bản sysstat đọc từ header file (cli/sarfile.py), không đoán theo chip.

Làm phẳng như tên cột dataset: object lồng nhau nối bằng '.', mảng thêm [i]
(`cpu-load[0].usr`, `network.net-dev[1].rxpck`, `power-management.cpu-frequency[0].number`). Riêng `timestamp` của
sadf (`{date, time, utc, interval}`) thành 2 cột như dataset: `timestamp` = "date time", `interval`.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "cli"))
import sar_ram  # noqa: E402  (gọi sadf ghim bản: dùng chung với đọc realtime)
import sarfile  # noqa: E402  (đọc bản sysstat từ header)


def sysstat_version(path):
    with open(path, "rb") as f:
        head = f.read(8192)
    return sarfile.Layout(head).version


def flatten(rec):
    out = {}
    ts = rec.get("timestamp", {})
    out["timestamp"] = f"{ts.get('date', '')} {ts.get('time', '')}".strip()
    out["interval"] = ts.get("interval")

    def walk(prefix, v):
        if isinstance(v, dict):
            for k, x in v.items():
                walk(f"{prefix}.{k}" if prefix else k, x)
        elif isinstance(v, list):
            for i, x in enumerate(v):
                walk(f"{prefix}[{i}]", x)
        else:
            out[prefix] = v

    for k, v in rec.items():
        if k != "timestamp":
            walk(k, v)
    return out


def records(path, tools_dir):
    """Danh sách dict đã làm phẳng (1 dict / giây). tools_dir: thư mục chứa sadf-<bản>/sadf."""
    ver = sysstat_version(path)
    sadf = os.path.join(tools_dir, f"sadf-{ver}", "sadf")
    if not os.path.isfile(sadf):
        raise FileNotFoundError(f"chưa có sadf {ver} ({sadf}): chạy setup/build_sadf.sh hoặc sandbox check")
    stats = sar_ram.sadf_json(sadf, os.path.abspath(path))
    if stats is None:
        raise ValueError(f"sadf {ver} không đọc được {path}")
    return [flatten(r) for r in stats], ver
