#!/usr/bin/env bash
# Lượt 3 (dataset_audit_20261029 mục D): ARM tắt chép unicast của hàng xóm (NB_ARM=0), giữ quảng bá + DNS6 như lượt 2
# (BCAST=0 nếu lượt 2 cho thấy quảng bá không lợi). Chỉ ARM, cùng hash lượt 1 / 2.   tmux new -d -s sbxrun 'bash run_round.sh'
set -u
E=$(cd "$(dirname "$0")" && pwd)
H=$E/../dns_aaaa_20261029
cd "$E/../responder_20261027"
B=${BCAST:-1}
DNS6=1 NB=1 BCAST=$B NB_SET="NB_ARM=0" BENIGN=1 CONVERT=0 HASHES=$H/benign40.txt CHIPS=arm bash run_resp.sh
DNS6=1 NB=1 BCAST=$B NB_SET="NB_ARM=0" CONVERT=0 HASHES=$H/malware.txt CHIPS=arm bash run_resp.sh
L=~/sandbox_var/tmp/convert_arm_unicast_$(date +%Y%m%d_%H%M).log
nice -n 19 sandbox convert $(cat "$H"/benign40.txt "$H"/malware.txt | awk '!/^#/ && $1=="arm" {print $2}') > "$L" 2>&1
echo "=== $(date '+%F %T') XONG đợt" >> "$L"
