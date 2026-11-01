#!/usr/bin/env bash
# Đợt lành tính + mã độc cùng khung giờ, cấu hình Phần I sau lượt hàng xóm 2 (im lặng + responder + hàng xóm, QEMU 6.2).
# Mỗi chip: lành tính rồi mã độc liền nhau (cùng khung giờ, Tâm mục 4). x86: 3 máy (mặc định SLOTS_X86=3, hàng xóm cần
# ≥ 2 máy) — trước tiên 3 máy không hàng xóm làm đối chứng (bộ 160 x86 chạy 1 máy), rồi lành tính + mã độc có hàng xóm.
# Convert 1 lần cuối đợt.      tmux new -d -s sbxrun 'bash run_batch.sh'
set -u
E=$(cd "$(dirname "$0")" && pwd)
cd "$E/../responder_20261027"
for chip in arm mips mipsel; do
  NB=1 BENIGN=1 CONVERT=0 HASHES=$E/benign40.txt CHIPS=$chip bash run_resp.sh
  NB=1 CONVERT=0 HASHES=$E/malware30.txt CHIPS=$chip bash run_resp.sh
done
CONVERT=0 HASHES=$E/malware_x86_20.txt CHIPS=x86 bash run_resp.sh
NB=1 BENIGN=1 CONVERT=0 HASHES=$E/benign40.txt CHIPS=x86 bash run_resp.sh
NB=1 CONVERT=0 HASHES=$E/malware_x86_20.txt CHIPS=x86 bash run_resp.sh
L=~/sandbox_var/tmp/convert_benign_part1_$(date +%Y%m%d_%H%M).log
nice -n 19 sandbox convert $(cat "$E"/benign40.txt "$E"/malware30.txt "$E"/malware_x86_20.txt | awk '!/^#/{print $2}') > "$L" 2>&1
echo "=== $(date '+%F %T') XONG đợt" >> "$L"
