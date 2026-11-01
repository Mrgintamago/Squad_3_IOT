#!/usr/bin/env bash
# Chạy lại x86 đúng cấu hình chốt (D17): 1 máy, không hàng xóm. 10 lành tính (x86 của benign40.txt) rồi 10 mã độc
# (malware_x86_10.txt, con của malware_x86_20.txt) liền nhau, convert 1 lần cuối.   tmux new -d -s sbxrun 'bash run_x86.sh'
set -u
E=$(cd "$(dirname "$0")" && pwd)
cd "$E/../responder_20261027"
TAM_CONF="SLOTS_X86=1" BENIGN=1 CONVERT=0 HASHES=$E/benign40.txt CHIPS=x86 bash run_resp.sh
TAM_CONF="SLOTS_X86=1" CONVERT=0 HASHES=$E/malware_x86_10.txt CHIPS=x86 bash run_resp.sh
L=~/sandbox_var/tmp/convert_benign_x86_$(date +%Y%m%d_%H%M).log
nice -n 19 sandbox convert $(cat "$E"/benign40.txt "$E"/malware_x86_10.txt | awk '/^x86 /{print $2}') > "$L" 2>&1
echo "=== $(date '+%F %T') XONG đợt" >> "$L"
