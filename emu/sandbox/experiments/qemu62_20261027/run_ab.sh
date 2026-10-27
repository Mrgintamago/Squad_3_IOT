#!/usr/bin/env bash
# A/B QEMU 6.2 (Ubuntu 22.04 như worker CIC) vs 8.2 (R1 / R3 ngày 27/10): lặp đúng R1 + R3 trên 20 hash, chỉ đổi QEMU.
# QEMU 6.2 bật bằng /opt/jammy-qemu/switch.sh on (lệnh bọc trong /usr/local/bin, không sửa repo). Không realtime.
#   tmux new -d -s sbxrun 'bash run_ab.sh'
set -u
H=~/Squad_3_IOC/emu/sandbox/experiments/net_silent_20261026/hashes10.txt
L=~/sandbox_var/tmp/ab62_$(date +%Y%m%d_%H%M).log
step() { echo "=== $(date '+%F %T') $*" | tee -a "$L"; }
qemu-system-arm --version | head -1 | grep -q ' 6\.2\.' || { step "LỖI: chưa bật QEMU 6.2 (switch.sh on)"; exit 1; }
step "A1 (như R1): arm mips --silent, QEMU 6.2"
sandbox run arm mips --only "$H" --silent 2>&1 | tee -a "$L"
step "A3 (như R3): mips --silent --max-parallel 1, QEMU 6.2"
sandbox run mips --only "$H" --silent --max-parallel 1 2>&1 | tee -a "$L"
step "convert 20 hash"
for h in $(awk '!/^#/{print $2}' "$H"); do nice -n 19 sandbox convert "$h" >>"$L" 2>&1; done
step "XONG"
