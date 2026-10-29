#!/usr/bin/env bash
# Lượt 3 (thay lượt ARM bỏ unicast, vì lượt 2 cho thấy quảng bá làm xấu → ARM không hàng xóm đã có số ở bộ 160):
# x86 3 máy + hàng xóm + DNS6, KHÔNG quảng bá — ô còn thiếu để chốt x86 (so dns6_x86 1 máy, bc_x86, x86_3vm_nb_day).
# Cùng 20 hash mã độc + 10 lành tính x86 của lượt 1 / 2. SLOTS_X86 mặc định 3.   tmux new -d -s sbxrun 'bash run_round.sh'
set -u
E=$(cd "$(dirname "$0")" && pwd)
H=$E/../dns_aaaa_20261029
cd "$E/../responder_20261027"
DNS6=1 NB=1 BENIGN=1 CONVERT=0 HASHES=$H/benign40.txt CHIPS=x86 bash run_resp.sh
DNS6=1 NB=1 CONVERT=0 HASHES=$H/malware.txt CHIPS=x86 bash run_resp.sh
L=~/sandbox_var/tmp/convert_x86_nb_$(date +%Y%m%d_%H%M).log
nice -n 19 sandbox convert $(cat "$H"/benign40.txt "$H"/malware.txt | awk '!/^#/ && $1=="x86" {print $2}') > "$L" 2>&1
echo "=== $(date '+%F %T') XONG đợt" >> "$L"
