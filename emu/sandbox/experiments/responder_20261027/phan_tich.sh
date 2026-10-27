#!/usr/bin/env bash
# Chạy trên LAPTOP (Git Bash): kéo features các lượt của bộ hash về rồi so với dataset (compare + dist + huong).
#   bash phan_tich.sh <thư mục tạm> [từ ngày, mặc định hôm nay] [file hash trên Ubuntu]
#   INDEX=index_kp.jsonl bash phan_tich.sh <tmp>   phân tích lại đúng bộ lượt đã lưu (lặp lại được)
#   NHOM="10:51,11:04,15:2" bash phan_tich.sh …   chỉ tính KS-D cho các nhóm có tên chứa chuỗi đó (nhanh hơn)
# Chỉ đọc trên Ubuntu (export_runs.py qua ssh + tar features). Mọi file ghi ra đều LF: Python ở đây mở file với
# newline="\n", các script phân tích tự đặt stdout LF (Windows mặc định CRLF làm tar / bash bên Ubuntu hỏng).
set -euo pipefail
S=${1:?thư mục tạm}; SINCE=${2:-$(date +%F)}
H=${3:-Squad_3_IOC/emu/sandbox/experiments/net_silent_20261026/hashes10.txt}
VM=${SBX_VM:-wang@192.168.252.10}
here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../../../.." && pwd); so=$here/../so_dataset_20261026
DS=$root/dataset
mkdir -p "$S"
if [ -n "${INDEX:-}" ]; then                 # phân tích lại đúng bộ lượt đã lưu (index_*.jsonl), không chọn theo ngày
  cp "$INDEX" "$S/all.jsonl"; : > "$S/h.txt"
else
  ssh -o BatchMode=yes "$VM" 'python3 - ~/sandbox_var' < "$so/export_runs.py" > "$S/all.jsonl"
  ssh "$VM" "awk '!/^#/{print \$2}' ~/$H" > "$S/h.txt"
fi
python -I -X utf8 - "$S" "$SINCE" <<'EOF'
import collections, json, sys
S, since = sys.argv[1:3]
H = set(open(f"{S}/h.txt").read().split())
rows = list(map(json.loads, open(f"{S}/all.jsonl")))
sel = rows if not H else [r for r in rows if r["sha"] in H and r["has_features"] and (r["started"] or "") >= since]
with open(f"{S}/index.jsonl", "w", newline="\n") as f:
    f.writelines(json.dumps(r) + "\n" for r in sel)
with open(f"{S}/list.txt", "w", newline="\n") as f:
    f.writelines(f"sandbox_var/runs/{r['chip']}/{r['run']}/features\n" for r in sel)
print(f"{len(H)} hash, {len(sel)} lượt:", dict(collections.Counter((r["subset"], r["qemu"]) for r in sel)))
EOF
rm -rf "$S/runs"
ssh "$VM" 'cd ~ && tar cf - -T -' < "$S/list.txt" | tar xf - -C "$S"
mv "$S/sandbox_var/runs" "$S/runs" && rmdir "$S/sandbox_var"
cd "$so"
python -I -X utf8 -W ignore compare.py "$S" "$DS" > "$S/report.md"
python -I -X utf8 -W ignore dist.py "$S" "$DS" ${NHOM:+--groups "$NHOM"} > "$S/dist.md"
python -I -X utf8 -W ignore "$here/huong.py" "$S" "$DS" --qemu 6.2 > "$S/huong.md"
sed -n '/## Tóm tắt/,$p' "$S/dist.md"
cat "$S/huong.md"
