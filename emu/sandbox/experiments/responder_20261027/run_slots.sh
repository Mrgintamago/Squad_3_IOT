#!/usr/bin/env bash
# Số máy, trên responder K′: S2 = MIPS 2 máy (giữa K1 3 máy và K3 1 máy), S4 = ARM 4 máy / 25 s (so K1 ARM 2 máy / 60 s).
# Cùng 20 hash hashes10.txt, mạng im lặng + responder, QEMU 6.2 + tshark 3.6, không realtime.
#   cp run_slots.sh ~/sandbox_var/tmp/ && tmux new -d -s sbxrun 'bash ~/sandbox_var/tmp/run_slots.sh'
# Đặt tạm SLOTS_ARM / RUN_GAP_ARM trong sandbox.conf (--max-parallel không vượt được SLOTS_ARM), luôn trả lại khi thoát.
set -u
H=~/Squad_3_IOC/emu/sandbox/experiments/net_silent_20261026/hashes10.txt
L=~/sandbox_var/tmp/slots_$(date +%Y%m%d_%H%M).log
step() { echo "=== $(date '+%F %T') $*" | tee -a "$L"; }
qemu-system-arm --version | head -1 | grep -q ' 6\.2\.' || { step "LỖI: chưa bật QEMU 6.2 (switch.sh on)"; exit 1; }
tshark --version | head -1 | grep -q ' 3\.6\.' || { step "LỖI: chưa bật tshark 3.6 (switch.sh on)"; exit 1; }
grep -qx 'RESP_ON=1' ~/sandbox_var/responder.conf 2>/dev/null || { step "LỖI: responder chưa bật"; exit 1; }
old=$(sandbox conf get SLOTS_ARM RUN_GAP_ARM | tr '\n' ' ')
trap 'sandbox conf set $old >/dev/null; step "trả lại: $old"' EXIT
step "S2: MIPS 2 máy + responder"
sandbox run mips --only "$H" --silent --max-parallel 2 2>&1 | tee -a "$L"
sandbox conf set SLOTS_ARM=4 RUN_GAP_ARM=25 | tee -a "$L"
step "S4: ARM 4 máy / 25 s + responder"
sandbox run arm --only "$H" --silent 2>&1 | tee -a "$L"
sandbox conf set $old | tee -a "$L"
step "convert 20 hash"
nice -n 19 sandbox convert $(awk '!/^#/{print $2}' "$H") >>"$L" 2>&1   # 1 lần gộp bảng cho cả bộ
step "XONG"
