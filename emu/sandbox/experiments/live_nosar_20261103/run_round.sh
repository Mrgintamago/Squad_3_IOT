#!/usr/bin/env bash
# Chạy sống luật không sar (D19, nhờ của Tâm 3/11): bộ 29/10 (40 lành tính + 10 mã độc / chip, đúng hash Tâm đã phát lại)
# theo cấu hình D18 / D20, đọc RAM máy IoT (RT=ram, tập +rt), gửi NDJSON tới RT_EDGE=127.0.0.1:9900 (đường hầm ssh -R về
# laptop, laptop chạy live.py --task mirai --model-dir outputs/models/shortcut/bo100_nosar). Ubuntu bật mới trước lượt (D21).
# Mỗi chip: lành tính rồi mã độc liền nhau, convert 1 lần cuối.      tmux new -d -s sbxrun 'bash run_round.sh'
set -u
E=$(cd "$(dirname "$0")" && pwd)
P=$E/../benign_part1_20261029
B=$P/benign40.txt
cd "$E/../responder_20261027"
export RT=ram
DNS6=1 BENIGN=1 CONVERT=0 HASHES=$B CHIPS=arm TAM_CONF="RT_EDGE=127.0.0.1:9900" bash run_resp.sh
DNS6=1 CONVERT=0 HASHES=$P/malware30.txt CHIPS=arm TAM_CONF="RT_EDGE=127.0.0.1:9900" bash run_resp.sh
for chip in mips mipsel; do
  DNS6=1 NB=1 BENIGN=1 CONVERT=0 HASHES=$B CHIPS=$chip TAM_CONF="RT_EDGE=127.0.0.1:9900" bash run_resp.sh
  DNS6=1 NB=1 CONVERT=0 HASHES=$P/malware30.txt CHIPS=$chip TAM_CONF="RT_EDGE=127.0.0.1:9900" bash run_resp.sh
done
NTPOFF=x86 DNS6=1 TAM_CONF="SLOTS_X86=1 RT_EDGE=127.0.0.1:9900" BENIGN=1 CONVERT=0 HASHES=$B CHIPS=x86 bash run_resp.sh
NTPOFF=x86 DNS6=1 TAM_CONF="SLOTS_X86=1 RT_EDGE=127.0.0.1:9900" CONVERT=0 HASHES=$P/malware_x86_10.txt CHIPS=x86 bash run_resp.sh
L=~/sandbox_var/tmp/convert_live_nosar_$(date +%Y%m%d_%H%M).log
nice -n 19 sandbox convert $(cat "$B" "$P"/malware30.txt "$P"/malware_x86_10.txt | awk '!/^#/{print $2}') > "$L" 2>&1
echo "=== $(date '+%F %T') XONG đợt" >> "$L"
