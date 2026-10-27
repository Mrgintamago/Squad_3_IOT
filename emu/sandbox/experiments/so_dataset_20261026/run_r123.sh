#!/usr/bin/env bash
# Thử 10 mẫu / chip (27/10): R1 ARM + MIPS mạng im lặng, R2 ARM cô lập, R3 MIPS im lặng 1 máy.
# Số máy / nhịp theo chip lấy từ sandbox.conf (SLOTS_ARM=2, RUN_GAP_ARM=60, SLOTS_MIPS=3). Không realtime.
# Chạy trên Ubuntu trong tmux: tmux new -d -s sbxtest 'bash run_r123.sh'
set -u
H=~/Squad_3_IOC/emu/sandbox/experiments/net_silent_20261026/hashes10.txt
L=~/sandbox_var/tmp/r123_$(date +%Y%m%d_%H%M).log
step() { echo "=== $(date '+%F %T') $*" | tee -a "$L"; }
step "R1: arm mips --silent"
sandbox run arm mips --only "$H" --silent 2>&1 | tee -a "$L"
step "R2: arm cô lập"
sandbox run arm --only "$H" 2>&1 | tee -a "$L"
step "R3: mips --silent --max-parallel 1"
sandbox run mips --only "$H" --silent --max-parallel 1 2>&1 | tee -a "$L"
step "convert 20 hash"
for h in $(awk '!/^#/{print $2}' "$H"); do nice -n 19 sandbox convert "$h" >>"$L" 2>&1; done
step "XONG"
