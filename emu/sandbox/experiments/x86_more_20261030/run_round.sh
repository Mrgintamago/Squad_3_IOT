#!/usr/bin/env bash
# Thêm hash x86 cho lượt 1 (DNS6): 20 hash chưa đủ chắc (giảm sar 2,90, CI95 −0,12 … 5,91), cần ≈ 44.
# 11 hash mới: chạy mốc (1 máy, không DNS6, như bộ 160) rồi DNS6; 13 hash bộ 160 chỉ thiếu DNS6. Convert 1 lần cuối.
#   tmux new -d -s sbxrun 'bash run_round.sh'
set -u
E=$(cd "$(dirname "$0")" && pwd)
cd "$E/../responder_20261027"
TAM_CONF="SLOTS_X86=1" CONVERT=0 HASHES=$E/malware_new11.txt CHIPS=x86 bash run_resp.sh
DNS6=1 TAM_CONF="SLOTS_X86=1" CONVERT=0 HASHES=$E/malware24.txt CHIPS=x86 bash run_resp.sh
L=~/sandbox_var/tmp/convert_x86_more_$(date +%Y%m%d_%H%M).log
nice -n 19 sandbox convert $(awk '!/^#/{print $2}' "$E"/malware24.txt) > "$L" 2>&1
echo "=== $(date '+%F %T') XONG đợt" >> "$L"
