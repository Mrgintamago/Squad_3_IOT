#!/usr/bin/env bash
# Lượt 1 (điều tra dataset_audit_20261029 mục D): đổi 1 thứ — DNS AAAA trả NOERROR rỗng (DNS6=1, dnsmasq --local=/#/).
# Còn lại như cấu hình chốt D17: ARM / MIPS / MIPSEL im lặng + responder + hàng xóm; x86 1 máy không hàng xóm.
# Mỗi chip: 10 lành tính rồi mã độc liền nhau. Convert 1 lần cuối.      tmux new -d -s sbxrun 'bash run_round.sh'
set -u
E=$(cd "$(dirname "$0")" && pwd)
cd "$E/../responder_20261027"
for chip in arm mips mipsel; do
  DNS6=1 NB=1 BENIGN=1 CONVERT=0 HASHES=$E/benign40.txt CHIPS=$chip bash run_resp.sh
  DNS6=1 NB=1 CONVERT=0 HASHES=$E/malware.txt CHIPS=$chip bash run_resp.sh
done
DNS6=1 TAM_CONF="SLOTS_X86=1" BENIGN=1 CONVERT=0 HASHES=$E/benign40.txt CHIPS=x86 bash run_resp.sh
DNS6=1 TAM_CONF="SLOTS_X86=1" CONVERT=0 HASHES=$E/malware.txt CHIPS=x86 bash run_resp.sh
L=~/sandbox_var/tmp/convert_dns_aaaa_$(date +%Y%m%d_%H%M).log
nice -n 19 sandbox convert $(cat "$E"/benign40.txt "$E"/malware.txt | awk '!/^#/{print $2}') > "$L" 2>&1
echo "=== $(date '+%F %T') XONG đợt" >> "$L"
