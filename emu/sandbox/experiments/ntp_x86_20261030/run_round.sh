#!/usr/bin/env bash
# Lượt NTP x86: đổi 1 thứ so với x86_dns6_44 (1 máy, DNS6) — tắt sysntpd trong máy trước khi đo (NTPOFF=x86).
# 10 lành tính x86 rồi 44 mã độc, convert 1 lần cuối.      tmux new -d -s sbxrun 'bash run_round.sh'
set -u
E=$(cd "$(dirname "$0")" && pwd)
cd "$E/../responder_20261027"
DNS6=1 NTPOFF=x86 TAM_CONF="SLOTS_X86=1" BENIGN=1 CONVERT=0 HASHES=$E/../dns_aaaa_20261029/benign40.txt CHIPS=x86 bash run_resp.sh
DNS6=1 NTPOFF=x86 TAM_CONF="SLOTS_X86=1" CONVERT=0 HASHES=$E/malware44.txt CHIPS=x86 bash run_resp.sh
L=~/sandbox_var/tmp/convert_ntp_x86_$(date +%Y%m%d_%H%M).log
nice -n 19 sandbox convert $(awk '$1=="x86"{print $2}' "$E"/../dns_aaaa_20261029/benign40.txt "$E"/malware44.txt) > "$L" 2>&1
echo "=== $(date '+%F %T') XONG đợt" >> "$L"
