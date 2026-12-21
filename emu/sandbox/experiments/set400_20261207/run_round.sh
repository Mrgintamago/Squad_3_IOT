#!/usr/bin/env bash
# Bộ 400 (100 mã độc / chip, set400_20261207/hashes400.txt, không trùng bộ 300) + 40 lành tính (dns_aaaa_20261029/benign40.txt, cùng 10 chương
# trình / chip như đợt 29/10) theo cấu hình D18 / D20: DNS6 mọi chip; hàng xóm chỉ MIPS / MIPSEL; ARM không hàng xóm;
# x86 1 máy + tắt sysntpd. Ubuntu bật mới trước lượt (D21). Mỗi chip: lành tính rồi mã độc liền nhau, convert 1 lần cuối.
#   tmux new -d -s sbxrun 'bash run_round.sh'
set -u
E=$(cd "$(dirname "$0")" && pwd)
B=$E/../dns_aaaa_20261029/benign40.txt
M=$E/../set400_20261207/hashes400.txt
cd "$E/../responder_20261027"
DNS6=1 BENIGN=1 CONVERT=0 HASHES=$B CHIPS=arm bash run_resp.sh
DNS6=1 CONVERT=0 HASHES=$M CHIPS=arm bash run_resp.sh
for chip in mips mipsel; do
  DNS6=1 NB=1 BENIGN=1 CONVERT=0 HASHES=$B CHIPS=$chip bash run_resp.sh
  DNS6=1 NB=1 CONVERT=0 HASHES=$M CHIPS=$chip bash run_resp.sh
done
NTPOFF=x86 DNS6=1 TAM_CONF="SLOTS_X86=1" BENIGN=1 CONVERT=0 HASHES=$B CHIPS=x86 bash run_resp.sh
NTPOFF=x86 DNS6=1 TAM_CONF="SLOTS_X86=1" CONVERT=0 HASHES=$M CHIPS=x86 bash run_resp.sh
L=~/sandbox_var/tmp/convert_set400_d18_$(date +%Y%m%d_%H%M).log
nice -n 19 sandbox convert $(cat "$B" "$M" | awk '!/^#/{print $2}') > "$L" 2>&1
echo "=== $(date '+%F %T') XONG đợt" >> "$L"
