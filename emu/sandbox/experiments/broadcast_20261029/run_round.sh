#!/usr/bin/env bash
# Lượt 2 (dataset_audit_20261029 mục D): hàng xóm chép thêm khung quảng bá / multicast (BCAST=1, NB_BCAST=1) trên nền
# lượt 1 (DNS6=1 giữ lại). ARM / MIPS / MIPSEL đổi 1 thứ; x86 1 máy → 3 máy + hàng xóm + quảng bá (gộp theo điều tra,
# SLOTS_X86 mặc định 3). Cùng hash lượt 1 (dns_aaaa_20261029). Convert 1 lần cuối.   tmux new -d -s sbxrun 'bash run_round.sh'
set -u
E=$(cd "$(dirname "$0")" && pwd)
H=$E/../dns_aaaa_20261029
cd "$E/../responder_20261027"
for chip in arm mips mipsel x86; do
  DNS6=1 NB=1 BCAST=1 BENIGN=1 CONVERT=0 HASHES=$H/benign40.txt CHIPS=$chip bash run_resp.sh
  DNS6=1 NB=1 BCAST=1 CONVERT=0 HASHES=$H/malware.txt CHIPS=$chip bash run_resp.sh
done
L=~/sandbox_var/tmp/convert_broadcast_$(date +%Y%m%d_%H%M).log
nice -n 19 sandbox convert $(cat "$H"/benign40.txt "$H"/malware.txt | awk '!/^#/{print $2}') > "$L" 2>&1
echo "=== $(date '+%F %T') XONG đợt" >> "$L"
