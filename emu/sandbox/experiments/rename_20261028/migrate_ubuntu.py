"""Đổi tên dữ liệu sandbox đã có trên Ubuntu theo tên tiếng Anh (28/10, cùng rename_en.py). Chỉ đổi tên, không xoá.
  runs/<chip>/<lượt>/features/*_gio.parquet, features/<tập>/<chip>/*_gio.parquet → *_time.parquet
  features/<tập>: +testkin → +sealed, +hx-<6 hex> → +nb-<6 hex> (cùng tên convert/runs.py subset sinh ra)
  run.json: fake_net.hang_xom → fake_net.neighbors (chỉ các lượt máy hàng xóm 28/10)
  run/hang_xom.log → run/neighbors.log
Chạy KHI KHÔNG có lượt nào đang chạy / convert:  python3 -I migrate_ubuntu.py [~/sandbox_var] [--apply]
"""
import glob
import json
import os
import sys

args = [a for a in sys.argv[1:] if a != "--apply"]
VAR = os.path.expanduser(args[0] if args else "~/sandbox_var")
APPLY = "--apply" in sys.argv


def mv(a, b):
    if os.path.exists(b):
        sys.exit(f"LỖI: {b} đã có, không ghi đè")
    if APPLY:
        os.rename(a, b)


n = {"gio": 0, "tap": 0, "json": 0, "log": 0}
for f in glob.glob(f"{VAR}/runs/*/*/features/*_gio.parquet") + glob.glob(f"{VAR}/features/*/*/*_gio.parquet"):
    mv(f, f[:-len("_gio.parquet")] + "_time.parquet")
    n["gio"] += 1
for d in sorted(glob.glob(f"{VAR}/features/*")):
    b = os.path.basename(d)
    nb = b.replace("+testkin", "+sealed").replace("+hx-", "+nb-")
    if nb != b:
        mv(d, os.path.join(VAR, "features", nb))
        n["tap"] += 1
for f in glob.glob(f"{VAR}/runs/*/*/run.json"):
    r = json.load(open(f, encoding="utf-8"))
    fn = r.get("fake_net") or {}
    if "hang_xom" in fn:
        fn["neighbors"] = fn.pop("hang_xom")
        if APPLY:
            tmp = f + ".tmp"
            json.dump(r, open(tmp, "w", encoding="utf-8"), ensure_ascii=False, indent=1)
            os.replace(tmp, f)
        n["json"] += 1
if os.path.exists(f"{VAR}/run/hang_xom.log"):
    mv(f"{VAR}/run/hang_xom.log", f"{VAR}/run/neighbors.log")
    n["log"] += 1
print(("ĐÃ ĐỔI" if APPLY else "SẼ ĐỔI (thêm --apply)"), n)
