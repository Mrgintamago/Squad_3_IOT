#!/usr/bin/env bash
# Responder (k): lặp R1 + R3 trên 20 hash, mạng im lặng + responder ($SBX_VAR/responder.conf), QEMU 6.2 + tshark 3.6.
# QEMU 6.2 bật bằng /opt/jammy-qemu/switch.sh on (lệnh bọc trong /usr/local/bin, không sửa repo). Không realtime.
#   tmux new -d -s sbxrun 'bash run_resp.sh'          (MIPS1=1 bash run_resp.sh: thêm MIPS 1 máy)
set -u
# HASHES=<file --only>: mặc định 10 ARM + 10 MIPS; MIPSEL / x86: experiments/set300_20261027/hashes10_mipsel_x86.txt
H=${HASHES:-~/Squad_3_IOC/emu/sandbox/experiments/net_silent_20261026/hashes10.txt}
L=~/sandbox_var/tmp/resp_$(date +%Y%m%d_%H%M).log
step() { echo "=== $(date '+%F %T') $*" | tee -a "$L"; }
qemu-system-arm --version | head -1 | grep -q ' 6\.2\.' || { step "LỖI: chưa bật QEMU 6.2 (switch.sh on)"; exit 1; }
tshark --version | head -1 | grep -q ' 3\.6\.' || { step "LỖI: chưa bật tshark 3.6 (switch.sh on)"; exit 1; }
grep -qx 'RESP_ON=1' ~/sandbox_var/responder.conf 2>/dev/null || { step "LỖI: responder chưa bật"; exit 1; }
# TAM_CONF="SLOTS_X86=1 ...": đặt tạm sandbox.conf cho riêng lượt này (vd số máy 1 chip), thoát kể cả lỗi / Ctrl+C là trả lại
if [ -n "${TAM_CONF:-}" ]; then
  old=$(sandbox conf get $(for kv in $TAM_CONF; do printf '%s ' "${kv%%=*}"; done) | tr '\n' ' ')
  undo="sandbox conf set $old >/dev/null; step 'trả lại sandbox.conf: $old'; "
  sandbox conf set $TAM_CONF | tee -a "$L"
fi
# NB=1: bật máy hàng xóm (net/neighbors.py) cho riêng lượt này: thêm NB_ON=1 + NB_<CHIP> của repo net/responder.conf
# vào $SBX_VAR/responder.conf, thoát kể cả lỗi / Ctrl+C là trả lại bản cũ
# DNS6=1: AAAA trả NOERROR rỗng (DNS_AAAA=nodata) cho riêng lượt này, trả lại như NB
# NTPOFF="x86": tắt sysntpd trong máy các chip này trước khi đo (NTP_OFF), trả lại như NB
# NTPLATE="x86": hoãn sysntpd tới khi resolv.conf về 127.0.0.1 (NTP_LATE), trả lại như NB
# BCAST=1 (cùng NB=1): hàng xóm chép thêm khung quảng bá / multicast (NB_BCAST=1, neighbors.py --bcast)
R=~/sandbox_var/responder.conf
if [ "${NB:-0}" = 1 ] || [ "${DNS6:-0}" = 1 ] || [ -n "${NTPOFF:-}" ] || [ -n "${NTPLATE:-}" ]; then
  cp -p "$R" "$R.before_run"
  undo="${undo:-}mv -f '$R.before_run' '$R'; step 'trả lại responder.conf'; "
fi
[ "${NB:-0}" = 1 ] && { echo "NB_ON=1"; grep '^NB_[A-Z0-9]*=' ~/Squad_3_IOC/emu/sandbox/net/responder.conf | grep -v '^NB_ON='; } >> "$R"
[ "${DNS6:-0}" = 1 ] && echo "DNS_AAAA=nodata" >> "$R"
[ -n "${NTPOFF:-}" ] && echo "NTP_OFF=\"$NTPOFF\"" >> "$R"
[ -n "${NTPLATE:-}" ] && echo "NTP_LATE=\"$NTPLATE\"" >> "$R"
[ "${NB:-0}" = 1 ] && [ "${BCAST:-0}" = 1 ] && echo "NB_BCAST=1" >> "$R"
trap 'eval "${undo:-}"' EXIT
# Ghi đủ để lặp lại: cấu hình responder, bản QEMU / tshark, bản code (commit + file sửa dở + sha256 file chính), sandbox.conf
step "cấu hình"
{ grep -E '^(RESP_|NB_|DNS_|NTP_)' "$R"; qemu-system-mips --version | head -1; tshark --version | head -1
  git -C ~/Squad_3_IOC log -1 --format='code: %h %s' 2>/dev/null; git -C ~/Squad_3_IOC status --short -- emu/sandbox 2>/dev/null | head -20
  sha256sum ~/Squad_3_IOC/emu/sandbox/cli/sandbox.py ~/Squad_3_IOC/emu/sandbox/net/sandbox_net.sh ~/Squad_3_IOC/emu/sandbox/net/neighbors.py
  grep -E '^(SLOTS|RUN_GAP|MAX_PARALLEL|ANALYSIS_DURATION)' ~/sandbox_var/sandbox.conf; } >> "$L" 2>&1
step "K1 (như R1) + responder"
# MAXP=2: tối đa 2 máy / chip (chạy lần lượt từng chip): ARM vẫn 2, MIPS 3 → 2
# CHIPS="mips": chỉ chạy chip đổi cấu hình (mặc định arm mips)
# UNTIL=04:35: sau giờ này không bắt đầu mẫu mới (máy phải tắt trước giờ cố định); convert vẫn chạy
# BENIGN=1: HASHES là danh sách lành tính tự build (sandbox run --benign); CONVERT=0: bỏ convert (gộp 1 lần cuối đợt)
# RT=ram: đọc realtime từ RAM máy IoT mỗi mẫu (run --realtime ram, tập +rt riêng); gửi sống thì kèm TAM_CONF="RT_EDGE=..."
sandbox run ${CHIPS:-arm mips} --only "$H" --silent $([ "${BENIGN:-0}" = 1 ] && echo --benign) ${MAXP:+--max-parallel "$MAXP"} ${UNTIL:+--until "$UNTIL"} ${RT:+--realtime "$RT"} 2>&1 | tee -a "$L"
if [ "${MIPS1:-0}" = 1 ]; then          # MIPS 1 máy (30 phút): chỉ lượt xác nhận cuối, hiệu chỉnh thì bỏ
  step "K3 (như R3) + responder"
  sandbox run mips --only "$H" --silent --max-parallel 1 2>&1 | tee -a "$L"
fi
[ "${CONVERT:-1}" = 1 ] && step "convert $(grep -vc '^#' "$H") hash" &&
nice -n 19 sandbox convert $(awk '!/^#/{print $2}' "$H") >>"$L" 2>&1   # 1 lần gộp bảng cho cả bộ
step "XONG"
