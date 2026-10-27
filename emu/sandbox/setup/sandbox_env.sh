#!/usr/bin/env bash
# shellcheck disable=SC2015,SC2016,SC2088,SC2119  # SC2119: sbx_slots không tham số = mọi chip, cố ý
# Dựng và kiểm môi trường sandbox trong VMware Ubuntu: 4 máy IoT QEMU (image CIC) + máy biên.
# Thiết kế: emu/sandbox/README.md; lý do: docs/research_notes/Phát hiện mã độc IoT bằng C/cic_sandbox_doi_chieu.md.
#
#   bash emu/sandbox/setup/sandbox_env.sh                cài (= install). Chạy lại nhiều lần không sao.
#   SBX_VAR=/đường/dẫn bash emu/sandbox/setup/sandbox_env.sh   cài, đặt thư mục dữ liệu khác ~/sandbox_var (ghi vào
#                                                        /etc/iot-sandbox.conf; file cũ không tự chuyển sang)
#   bash emu/sandbox/setup/sandbox_env.sh check          kiểm lại mọi thứ, mục nào hỏng thì hỏi y/N có sửa không
#   bash emu/sandbox/setup/sandbox_env.sh check --boot-test [--all] [--idle 120]
#                                                        như check, thêm bật thử máy IoT: kiểm cô lập từ trong máy IoT,
#                                                        đo RAM thật, đề nghị ghi số đo vào ram_profile.conf
#   bash emu/sandbox/setup/sandbox_env.sh ram            chỉ in cảnh báo RAM / CPU
#   bash emu/sandbox/setup/sandbox_env.sh net-up | net-down | probe [máy...]   (máy: arm, arm-2, ... xem SLOTS_PER_CHIP)
#
# Cờ chung: -y  tự trả lời "có" mọi câu hỏi sửa (dùng khi chạy không có người).
#           -q  chỉ in mục hỏng / lưu ý (lab dùng khi chạy lại để sửa; mục ĐẠT vẫn vào nhật ký).
# Chạy bằng user thường; script tự gọi sudo khi cần và in đúng lệnh trước khi chạy. Nhật ký: ~/sandbox_var/logs/.
set -euo pipefail
# shellcheck source=emu/sandbox/setup/lib.sh
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/lib.sh"

# Không --no-install-recommends: thiếu gói khuyến nghị (seabios, ipxe-qemu) thì QEMU báo "failed to find romfile".
# openssh-server: laptop điều khiển qua SSH. e2fsprogs (debugfs): lấy busybox trong image cho selftest
# cho `sandbox selftest`. Không cần sysstat (sadf chạy trong máy IoT) và uml-utilities (tap0 tạo bằng ip tuntap).
# p7zip-full: giải nén zip mẫu có mật khẩu kiểu AES (MalwareBazaar); `unzip` chỉ giải được kiểu ZipCrypto cũ.
# inetsim + dnsmasq-base: mạng giả `sandbox run --inetsim` (net/sandbox_net.sh sim-up). Gói inetsim tự bật
# inetsim.service trên Ubuntu → chk_inetsim_off tắt đi; dnsmasq-base không kèm service.
# build-essential + git: build `sadf` ghim bản (setup/build_sadf.sh) để giải mã sar.out đọc từ RAM máy IoT.
APT_PKGS=(qemu-system-arm qemu-system-mips qemu-system-x86 qemu-utils tshark iproute2 iptables file unzip p7zip-full
          tmux python3-venv e2fsprogs iputils-ping curl util-linux procps openssh-server ca-certificates
          inetsim dnsmasq-base build-essential git zstd)
PY_EXTRA=("rich==13.9.4" "numpy==2.1.3" "pyarrow==26.0.0" "dpkt==1.9.8")  # rich: bảng; numpy: quét RAM realtime (cli/sar_ram.py); pyarrow: sandbox convert (parquet); dpkt: cửa sổ pcap của convert + luồng NDJSON realtime (như src/requirements.txt)
UNIT_NET=iot-sandbox-net.service
UNIT_WORKER=iot-sandbox-worker@.service
NETPLAN_FILE=/etc/netplan/60-iot-sandbox-hostonly.yaml
NM_FILE=/etc/NetworkManager/conf.d/90-iot-sandbox.conf
SUDOERS_FILE=/etc/sudoers.d/iot-sandbox-realtime
CMD_FILE=/usr/local/bin/sandbox
LAB_FILE=/usr/local/bin/lab
PROFILE_MARK_BEGIN="# >>> iot-sandbox >>>"
PROFILE_MARK_END="# <<< iot-sandbox <<<"

MODE="install"          # install | check | ram | net-up | net-down | probe
FIX_MODE="ask"          # install: tự sửa (vẫn in lệnh); check: hỏi y/N từng mục
BOOT_TEST=0; BOOT_ALL=0; BOOT_IDLE=120
FAILS=0; WARNS=0
RAM_ALLOWED=4
HAS_SYSTEMD=0; [ -d /run/systemd/system ] && HAS_SYSTEMD=1
ARGS_CHIPS=()
SBX_ARGS="$*"

# ---------------------------------------------------------------- khung "kiểm → hỏi → sửa"
# fix "việc sẽ làm" 'lệnh 1' 'lệnh 2' ...: in đúng các lệnh, hỏi (check) hoặc làm luôn (install), chạy từng lệnh.
fix() {
  local desc="$1"; shift
  printf '    %sCách sửa:%s %s\n' "$C_B" "$C_0" "$desc"
  local c
  for c in "$@"; do printf '      %s$ %s%s\n' "$C_DIM" "$c" "$C_0"; done
  if [ "$FIX_MODE" = "ask" ]; then
    ask_yn "    Chạy các lệnh trên?" "n" || { info "    bỏ qua, chưa sửa"; return 1; }
  fi
  for c in "$@"; do
    _sbx_log "\$ $c"
    if [ -n "$SBX_LOG" ]; then
      # Lệnh có thể hỏi mật khẩu sudo: để stdin/stderr ở màn hình, chỉ stdout vào nhật ký
      eval "$c" >> "$SBX_LOG" || { bad "lệnh lỗi: $c (xem $SBX_LOG)"; return 1; }
    else
      eval "$c" || { bad "lệnh lỗi: $c"; return 1; }
    fi
  done
  return 0
}
# item "tên mục" hàm_kiểm hàm_sửa|"" : hàm_kiểm đặt REASON khi hỏng; hàm_sửa gọi fix ...; sửa xong kiểm lại.
REASON=""
item() {
  local name="$1" chk="$2" fx="${3:-}"
  REASON=""
  if "$chk"; then ok "$name${REASON:+: $REASON}"; return 0; fi
  bad "$name: $REASON"
  if [ -n "$fx" ] && "$fx"; then
    REASON=""
    if "$chk"; then SBX_QUIET=0 ok "$name: đã sửa"; return 0; fi
    bad "$name: vẫn hỏng sau khi sửa: $REASON"
  fi
  FAILS=$((FAILS + 1))
  return 1
}
note() { warn "$*"; WARNS=$((WARNS + 1)); }

# ---------------------------------------------------------------- máy: OS, CPU, RAM, ổ, tun, sudo
check_os() {
  step "Hệ điều hành"
  [ -r /etc/os-release ] || die "Không có /etc/os-release."
  # shellcheck disable=SC1091
  . /etc/os-release
  command -v apt-get >/dev/null || die "Cần Ubuntu (apt-get). Máy này: ${PRETTY_NAME:-không rõ}."
  say "  ${PRETTY_NAME:-?}, kernel $(uname -r), $(uname -m)"
  case "${ID:-}:${VERSION_ID:-}" in
    ubuntu:22.04|ubuntu:24.04) ok "Ubuntu ${VERSION_ID} (đã thử: 24.04; CIC dùng 22.04)" ;;
    ubuntu:*) note "Ubuntu ${VERSION_ID} chưa thử. Script vẫn chạy; nếu tên gói khác thì sửa APT_PKGS." ;;
    *) note "Không phải Ubuntu (${ID:-?}). Script vẫn chạy nhưng chưa thử." ;;
  esac
  [ "$(uname -m)" = "x86_64" ] || note "Máy không phải x86_64 ($(uname -m)); số đo hiệu năng sẽ lệch dataset nhiều."
  local v; v="$(systemd-detect-virt 2>/dev/null || true)"
  case "$v" in
    vmware) ok "Đang chạy trong VMware" ;;
    oracle) note "Đang chạy trong VirtualBox (dự phòng; ưu tiên VMware Workstation Pro)" ;;
    wsl) die "Đây là WSL. Thiết kế đã chốt không dùng WSL: dùng máy ảo VMware Ubuntu (emu/sandbox/README.md)." ;;
    none|"") note "Không thấy phần mềm ảo hoá (máy thật?). Được, nhưng khác cấu hình đã chốt (VMware Ubuntu)." ;;
    *) note "Phần mềm ảo hoá: $v (chưa thử)" ;;
  esac
  [ "$(id -u)" -ne 0 ] || [ -n "${SUDO_USER:-}" ] || [ -n "${SBX_OWNER:-}" ] \
    || die "Đừng chạy bằng root trực tiếp. Chạy bằng user thường (script tự gọi sudo), hoặc: sudo -u <user> bash $0"
}

check_sudo() {
  if [ "$(id -u)" -eq 0 ]; then ok "quyền root (user thật: $SBX_USER)"; return; fi
  command -v sudo >/dev/null || die "Không có sudo. Cần quyền root để cài gói và dựng mạng."
  if sudo -n true 2>/dev/null; then ok "sudo không cần mật khẩu"
  elif id -nG | grep -qwE 'sudo|admin|wheel'; then
    say "  Cần sudo để: cài gói apt, dựng netns + iptables, cài systemd unit, đặt IP Host-only. Có thể phải nhập mật khẩu."
    sudo -v || die "Không lấy được quyền sudo."
    ok "sudo"
  else
    die "User $SBX_USER không thuộc nhóm sudo. Nhờ admin: usermod -aG sudo $SBX_USER, đăng nhập lại."
  fi
}

mem_total_mb() { awk '/^MemTotal:/{print int($2/1024)}' /proc/meminfo; }
mem_avail_mb() { awk '/^MemAvailable:/{print int($2/1024)}' /proc/meminfo; }
src_label() { [ "$1" = "measured" ] && echo "đo thật${2:+ $2}" || echo "ƯỚC LƯỢNG, chưa đo"; }

check_cpu_ram() {
  step "CPU, RAM, ổ đĩa"
  sbx_ram_load
  local cpus mem c r1 c1 br bc n line=""
  cpus="$(nproc)"; mem="$(mem_total_mb)"
  if [ "$cpus" -ge "$VCPU_MIN" ]; then ok "$cpus vCPU (cần ≥ $VCPU_MIN)"
  else note "Chỉ có $cpus vCPU, cần ≥ $VCPU_MIN: mỗi QEMU chiếm gần trọn 1 nhân, máy chạy chậm làm số đo lệch dataset. Tăng số vCPU (từ laptop: lab vm)."; fi
  say "  Mỗi máy IoT lúc chạy mẫu (QEMU + bộ đọc realtime + tshark/worker + INetSim) [CPU $(src_label "$CPU_PCT_SRC" "$CPU_PCT_AT"); RAM bộ đọc $(src_label "$RT_READER_RSS_SRC" "$RT_READER_RSS_AT"); QEMU $(src_label "$QEMU_RSS_SRC" "$QEMU_RSS_AT"); Ubuntu nền $UBUNTU_BASE MB $(src_label "$UBUNTU_BASE_SRC" "$UBUNTU_BASE_AT")]:"
  RAM_ALLOWED=999
  for c in ARM MIPS MIPSEL X86; do
    local vq="CPU_QEMU_PCT_$c" vr="CPU_READER_PCT_$c" vs="QEMU_RSS_$c" vt="RT_READER_RSS_$c"
    c1=$(( ${!vq} + ${!vr} + CPU_EXTRA_PCT )); r1=$(( ${!vs} + PER_CHIP_EXTRA + ${!vt} + INETSIM_RSS ))
    bc=$(( (cpus - ${CPU_RESERVE:-1}) * 100 / c1 )); [ "$bc" -ge 1 ] || bc=1
    br=$(( (mem - UBUNTU_BASE) / r1 )); [ "$br" -ge 1 ] || br=1
    n=$(( bc < br ? bc : br )); [ "$n" -lt "$RAM_ALLOWED" ] && RAM_ALLOWED=$n
    say "    ${c,,}: ~$c1 % 1 vCPU, ~$r1 MB → CPU đủ $bc máy, RAM đủ $br máy"
    line="$line ${c,,} $n"
  done
  ok "Máy này ($cpus vCPU, chừa ${CPU_RESERVE:-1} cho Ubuntu; MemTotal $mem MB): tối đa $RAM_ALLOWED máy IoT cùng lúc (theo chip:$line)"
  local swap; swap="$(awk '/^SwapTotal:/{print int($2/1024)}' /proc/meminfo)"
  [ "$swap" -gt 0 ] && info "  có $swap MB swap: chạy quá số máy đề nghị sẽ dùng swap, máy IoT chậm, số đo lệch"

  local avail
  avail="$(df -Pm "$SBX_HOME" | awk 'NR==2{print $4}')"
  if [ "$avail" -ge 8000 ]; then ok "ổ trống $avail MB ở $SBX_HOME"
  elif [ "$avail" -ge 3000 ]; then note "ổ trống $avail MB ở $SBX_HOME: đủ cài, nhưng mỗi mẫu giải nén 1 image (~100–300 MB) và giữ log; nên ≥ 8 GB."
  else bad "ổ trống chỉ $avail MB ở $SBX_HOME (cần ≥ 3 GB). Mở rộng ổ của máy ảo hoặc xoá bớt ~/sandbox_var/runs."; FAILS=$((FAILS + 1)); fi
}

chk_max_parallel() {
  [ -f "$SBX_CONF" ] || { REASON="chưa có $SBX_CONF"; return 1; }
  sbx_conf_load
  if [ "$MAX_PARALLEL" -le "$RAM_ALLOWED" ] 2>/dev/null; then REASON="MAX_PARALLEL=$MAX_PARALLEL (RAM + CPU cho phép $RAM_ALLOWED)"; return 0; fi
  REASON="MAX_PARALLEL=$MAX_PARALLEL nhưng RAM + CPU chỉ đủ $RAM_ALLOWED máy cùng lúc"; return 1
}
fix_max_parallel() {
  [ -f "$SBX_CONF" ] || return 1
  fix "ghi MAX_PARALLEL=$RAM_ALLOWED vào sandbox.conf (lệnh run sẽ tôn trọng)" \
    "sed -i 's|^MAX_PARALLEL=.*|MAX_PARALLEL=\"$RAM_ALLOWED\"|' '$SBX_CONF'"
}

chk_tun() {
  [ -c /dev/net/tun ] || { REASON="không có /dev/net/tun (module tun)"; return 1; }
  local m; m="$(stat -c %a /dev/net/tun)"
  [ "$m" = 666 ] || { REASON="/dev/net/tun quyền $m, QEMU chạy bằng user thường cần 666"; return 1; }
  REASON="/dev/net/tun"; return 0
}
fix_tun() {
  if [ -c /dev/net/tun ]; then fix "mở quyền /dev/net/tun như mặc định của Ubuntu" "sudo chmod 0666 /dev/net/tun"
  else fix "nạp module tun" "sudo modprobe tun" "sudo chmod 0666 /dev/net/tun"; fi
}

# ---------------------------------------------------------------- gói
apt_missing() {
  local p out=()
  for p in "${APT_PKGS[@]}"; do
    dpkg-query -W -f='${Status}' "$p" 2>/dev/null | grep -q "install ok installed" || out+=("$p")
  done
  echo "${out[*]}"
}
chk_apt() {
  local m; m="$(apt_missing)"
  [ -z "$m" ] && { REASON="${#APT_PKGS[@]} gói"; return 0; }
  REASON="thiếu: $m"; return 1
}
fix_apt() {
  local m; m="$(apt_missing)"
  # tshark: cho user thường bắt gói (dumpcap có capability, nhóm wireshark) – hỏi trước bằng debconf để không hiện bảng hỏi
  fix "cài gói apt (cần Internet: lúc cài dùng card NAT tạm, cài xong gỡ)" \
    "echo 'wireshark-common wireshark-common/install-setuid boolean true' | sudo debconf-set-selections" \
    "sudo apt-get update" \
    "sudo DEBIAN_FRONTEND=noninteractive apt-get install -y $m" || {
      info "    apt lỗi? Kiểm Ubuntu có ra Internet không: ping -c1 archive.ubuntu.com. VMware: thêm card NAT tạm (VM Settings → Add → Network Adapter → NAT)."
      return 1; }
}

# INetSim chỉ được chạy trong netns gateway sbxg-<máy> lúc chạy mẫu với --inetsim. Bản gói Debian tự chạy dịch vụ
# inetsim.service ngay trên Ubuntu (nghe 127.0.0.1, cấu hình /etc/inetsim): phải tắt và không bật lúc khởi động.
inetsim_root_pids() {   # tiến trình inetsim nằm ở netns gốc của Ubuntu (không phải trong sbxg-*)
  local p
  for p in $(pgrep -x inetsim 2>/dev/null; pgrep -f '^/usr/bin/perl /usr/bin/inetsim|^inetsim_' 2>/dev/null); do
    [ -z "$($SUDO ip netns identify "$p" 2>/dev/null)" ] && echo "$p"
  done | sort -u
}
chk_inetsim_off() {
  command -v inetsim >/dev/null || { REASON="chưa cài inetsim (mục gói apt)"; return 1; }
  if [ $HAS_SYSTEMD = 1 ]; then
    systemctl is-enabled -q inetsim 2>/dev/null && { REASON="inetsim.service đang bật lúc khởi động (gói Debian tự bật)"; return 1; }
    systemctl is-active -q inetsim 2>/dev/null && { REASON="inetsim.service đang chạy trên Ubuntu"; return 1; }
  fi
  [ -z "$(inetsim_root_pids)" ] || { REASON="có tiến trình inetsim chạy thẳng trên Ubuntu (ngoài netns sbxg-*)"; return 1; }
  REASON="inetsim.service tắt; INetSim chỉ chạy trong sbxg-<máy> khi sandbox run --inetsim"; return 0
}
fix_inetsim_off() {
  if [ $HAS_SYSTEMD = 1 ]; then
    # inetsim là script SysV (/etc/init.d, unit sinh tự động): `disable --now` chỉ gỡ tự bật, KHÔNG dừng tiến trình
    # đang chạy (thử 2026-10-24: vẫn active) → stop riêng
    fix "tắt dịch vụ inetsim của gói Debian (mạng giả chỉ bật trong netns gateway lúc chạy mẫu)" \
      "sudo systemctl stop inetsim" "sudo systemctl disable inetsim"
  else
    fix "dừng tiến trình inetsim chạy thẳng trên Ubuntu" "sudo kill $(inetsim_root_pids | tr '\n' ' ')"
  fi
}

chk_qemu_rom() {
  local bad_list="" c
  # Bật QEMU với đúng loại máy + card mạng của CIC, dừng ngay (-S). Thiếu ROM thì QEMU thoát lỗi ngay.
  for c in "qemu-system-arm -M virt-2.9 -device virtio-net-pci" "qemu-system-mips -M malta -device pcnet" \
           "qemu-system-mipsel -M malta -device pcnet" "qemu-system-i386 -device pcnet"; do
    local rc=0
    # shellcheck disable=SC2086
    timeout 3 $c -S -display none -nodefaults -monitor none -serial none >/dev/null 2>&1 || rc=$?
    [ $rc -eq 124 ] || bad_list="$bad_list ${c%% *}"
  done
  [ -z "$bad_list" ] && { REASON="$(qemu-system-arm --version | head -1 | sed 's/^QEMU emulator //'), đủ ROM card mạng"; return 0; }
  REASON="QEMU không khởi động được với card mạng của CIC:$bad_list (thiếu ROM? cài lại KHÔNG dùng --no-install-recommends)"
  return 1
}
fix_qemu_rom() { fix "cài lại QEMU kèm gói khuyến nghị (ROM)" "sudo apt-get install -y --reinstall qemu-system-data ipxe-qemu seabios"; }

chk_tshark() {
  getcap /usr/bin/dumpcap 2>/dev/null | grep -q cap_net_raw || { REASON="dumpcap chưa có quyền bắt gói cho user thường"; return 1; }
  id -nG "$SBX_USER" | grep -qw wireshark || { REASON="user $SBX_USER chưa thuộc nhóm wireshark"; return 1; }
  REASON="$(tshark --version 2>/dev/null | head -1), user $SBX_USER bắt gói được"; return 0
}
fix_tshark() {
  fix "cho user thường bắt gói bằng tshark (nhóm wireshark)" \
    "echo 'wireshark-common wireshark-common/install-setuid boolean true' | sudo debconf-set-selections" \
    "sudo DEBIAN_FRONTEND=noninteractive dpkg-reconfigure wireshark-common" \
    "sudo usermod -aG wireshark $SBX_USER"
}

# QEMU / tshark như worker CIC (container ubuntu:22.04): bản 6.2 / 3.6 dựng riêng ở /opt/jammy (setup/jammy_qemu.sh, ghim
# đúng gói 27/10), switch.sh đặt liên kết /usr/local/bin (đứng trước /usr/bin trong PATH worker). Máy chủ 24.04 không đổi.
chk_qemu_cic() {
  local q t; q="$(qemu-system-arm --version 2>/dev/null | head -1)"; t="$(tshark --version 2>/dev/null | head -1)"
  [[ "$q" == *" 6.2."* && "$t" == *" 3.6."* ]] && { REASON="QEMU 6.2, tshark 3.6 (Ubuntu 22.04 như CIC)"; return 0; }
  REASON="đang dùng ${q#QEMU emulator }, ${t%% (*}; CIC dùng QEMU 6.2 + tshark 3.6 (Ubuntu 22.04)"; return 1
}
fix_qemu_cic() {
  if [ -x /opt/jammy-qemu/switch.sh ]; then
    fix "bật QEMU 6.2 / tshark 3.6 đã dựng" "sudo /opt/jammy-qemu/switch.sh on"
  else
    fix "dựng QEMU 6.2 / tshark 3.6 của Ubuntu 22.04 vào /opt/jammy (cần Internet, ~1,8 GB) rồi bật" \
      "sudo bash $SBX_SETUP_DIR/jammy_qemu.sh" "sudo /opt/jammy-qemu/switch.sh on"
  fi
}

venv_stamp() { cat "$SBX_DIR/worker/requirements.txt" <(printf '%s\n' "${PY_EXTRA[@]}") | sha256sum | cut -c1-16; }
chk_venv() {
  [ -x "$SBX_VENV/bin/python" ] || { REASON="chưa có $SBX_VENV"; return 1; }
  # Dấu khác (vd thêm gói vào PY_EXTRA) chưa chắc là thiếu gói: hỏi pip không cần mạng (--no-index --dry-run, mã 0 = đã
  # đủ đúng bản). Trước chỉ so dấu → check báo HỎNG mỗi lần đổi danh sách gói dù gói đủ, mà sửa thì cần Internet (27/10)
  if [ "$(cat "$SBX_VENV/.iot-sandbox-stamp" 2>/dev/null)" != "$(venv_stamp)" ] \
     && ! "$SBX_VENV/bin/pip" install --no-index --dry-run -q -r "$SBX_DIR/worker/requirements.txt" "${PY_EXTRA[@]}" >/dev/null 2>&1; then
    REASON="gói Python chưa khớp worker/requirements.txt"; return 1
  fi
  "$SBX_VENV/bin/python" -c "import pexpect, fastapi, uvicorn, pydantic_settings, multipart, rich" 2>/dev/null \
    || { REASON="import pexpect/fastapi/uvicorn/rich lỗi"; return 1; }
  REASON="$("$SBX_VENV/bin/python" --version), $SBX_VENV"; return 0
}
fix_venv() {
  local py=/usr/bin/python3 asu=""
  [ "$(id -u)" -eq 0 ] && asu="sudo -u $SBX_USER "
  fix "tạo venv và cài gói Python của worker CIC (+ rich)" \
    "${asu}$py -m venv '$SBX_VENV'" \
    "${asu}'$SBX_VENV/bin/pip' install -q -r '$SBX_DIR/worker/requirements.txt' ${PY_EXTRA[*]}" \
    "${asu}sh -c 'echo $(venv_stamp) > \"$SBX_VENV/.iot-sandbox-stamp\"'"
}

chk_images() {
  local a bad_list=""
  for a in ARM MIPS MIPSEL x86; do
    [ "$(sha256sum "$SBX_IMG_DIR/$a/image.zip" 2>/dev/null | cut -d' ' -f1)" = "${SBX_IMG_SHA[$a]}" ] || bad_list="$bad_list $a"
  done
  [ -z "$bad_list" ] && { REASON="4 image.zip trùng SHA-256 file CIC"; return 0; }
  REASON="sai hoặc thiếu:$bad_list. Lấy lại từ git: git -C '$SBX_REPO' checkout -- emu/cic_images (hoặc clone lại repo)"
  return 1
}

# sadf 12.7.9 ghim bản: bản CIC dùng ra dataset (setup/build_sadf.sh), giải mã sar.out cho convert/ và realtime.
SADF_DIR="$SBX_VAR/tools"
SADF_VER="12.7.9"
chk_sadf() {
  local d="$SADF_DIR/sadf-$SADF_VER"
  if [ -x "$d/sadf" ] && [ -f "$d/sysstat.ioconf" ] && "$d/sadf" -V 2>&1 | grep -q "$SADF_VER"; then
    REASON="sadf $SADF_VER ($SADF_DIR)"; return 0
  fi
  REASON="chưa build sadf $SADF_VER (convert/ và realtime sar không chạy được)"; return 1
}
fix_sadf() {
  local asu=""; [ "$(id -u)" -eq 0 ] && asu="sudo -u $SBX_USER "
  fix "build sadf ghim bản (sysstat 12.7.9 như dataset, cần Internet: dùng card NAT tạm như lúc cài gói)" \
    "${asu}bash '$SBX_SETUP_DIR/build_sadf.sh' '$SADF_DIR'"
}

# realtime.py đọc /proc/<pid QEMU>/mem (cần root) để lấy strace/sar từ RAM máy IoT. Luật sudoers HẸP: chỉ cho user
# sandbox chạy đúng lệnh forwarder đó bằng root, không mật khẩu. Không có luật này: forwarder vẫn chạy nhưng đọc từ đĩa
# (trễ 10–40 s thay vì < 1 s). Không nới ptrace_scope toàn hệ thống.
rtsudo_line() { printf '%s ALL=(root) NOPASSWD: %s %s/cli/realtime.py follow *\n' "$SBX_USER" "$SBX_VENV/bin/python" "$SBX_DIR"; }
chk_rtsudo() {
  # hỏi sudo có cho chạy đúng lệnh đó không mật khẩu (-n -l); không cat file: luật 440 root, user thường không đọc được
  # nên bản cũ luôn báo "chưa có" dù đã cài (2026-10-24)
  sudo -n -l "$SBX_VENV/bin/python" "$SBX_DIR/cli/realtime.py" follow x >/dev/null 2>&1 \
    && { REASON="forwarder đọc RAM máy IoT bằng sudo không mật khẩu"; return 0; }
  REASON="chưa có luật sudoers cho forwarder đọc RAM (realtime sẽ đọc đĩa, chậm hơn)"; return 1
}
fix_rtsudo() {
  local t; t="$(mktemp)"; rtsudo_line > "$t"
  # visudo -cf kiểm cú pháp trước khi đặt vào /etc/sudoers.d (sai cú pháp ở đó có thể hỏng sudo toàn máy)
  fix "cài luật sudoers hẹp: cho $SBX_USER chạy forwarder realtime bằng root không mật khẩu (chỉ đúng lệnh đó)" \
    "visudo -cf '$t'" "sudo install -m 440 '$t' '$SUDOERS_FILE'"
}

# ---------------------------------------------------------------- thư mục, cấu hình, lệnh sandbox
VAR_DIRS=(samples/inbox samples/rejected data runs features logs tmp worker run tools live)
chk_var() {
  local d c
  for d in "${VAR_DIRS[@]}"; do [ -d "$SBX_VAR/$d" ] || { REASON="thiếu $SBX_VAR/$d"; return 1; }; done
  for c in "${SBX_CHIPS[@]}"; do
    [ -d "$SBX_VAR/samples/queue/$c" ] && [ -d "$SBX_VAR/runs/$c" ] || { REASON="thiếu queue/runs của $c"; return 1; }
  done
  [ -f "$SBX_CONF" ] || { REASON="thiếu $SBX_CONF"; return 1; }
  [ "$(stat -c %U "$SBX_VAR")" = "$SBX_USER" ] || { REASON="$SBX_VAR không thuộc $SBX_USER"; return 1; }
  REASON="$SBX_VAR (ngoài repo)"; return 0
}
fix_var() {
  local dirs=() d c
  for d in "${VAR_DIRS[@]}"; do dirs+=("$SBX_VAR/$d"); done
  for c in "${SBX_CHIPS[@]}"; do dirs+=("$SBX_VAR/samples/queue/$c" "$SBX_VAR/runs/$c"); done
  local cmds=("mkdir -p ${dirs[*]}")
  [ -f "$SBX_CONF" ] || cmds+=("cp '$SBX_SETUP_DIR/sandbox.conf.example' '$SBX_CONF'" \
                               "sed -i 's|^MAX_PARALLEL=.*|MAX_PARALLEL=\"$RAM_ALLOWED\"|' '$SBX_CONF'")
  [ "$(id -u)" -eq 0 ] && cmds+=("chown -R $SBX_USER: '$SBX_VAR'")
  fix "tạo ~/sandbox_var (README mục 3) và sandbox.conf" "${cmds[@]}"
}

etc_conf_content() { printf 'SBX_OWNER="%s"\nSBX_REPO="%s"\nSBX_VAR="%s"\n' "$SBX_USER" "$SBX_REPO" "$SBX_VAR"; }
chk_etc_conf() {
  [ "$(cat "$SBX_ETC_CONF" 2>/dev/null)" = "$(etc_conf_content)" ] && { REASON="$SBX_ETC_CONF"; return 0; }
  REASON="$SBX_ETC_CONF chưa có hoặc trỏ repo/user khác"; return 1
}
fix_etc_conf() { fix "ghi user, đường dẫn repo và thư mục dữ liệu cho dịch vụ chạy bằng root và lệnh sandbox" "printf '%s\n' 'SBX_OWNER=\"$SBX_USER\"' 'SBX_REPO=\"$SBX_REPO\"' 'SBX_VAR=\"$SBX_VAR\"' | sudo tee '$SBX_ETC_CONF' >/dev/null"; }

cmd_content() {
  printf '#!/bin/sh\n# Sinh bởi emu/sandbox/setup/sandbox_env.sh, đừng sửa tay\nexec "%s/bin/python" "%s/cli/sandbox.py" "$@"\n' "$SBX_VENV" "$SBX_DIR"
}
# `lab` trong Ubuntu = emu/sandbox/lab.sh (cùng lệnh như trên laptop, chạy tại chỗ); `sandbox` là phần bên trong
lab_content() {
  printf '#!/bin/sh\n# Sinh bởi emu/sandbox/setup/sandbox_env.sh, đừng sửa tay\nexec bash "%s/lab.sh" "$@"\n' "$SBX_DIR"
}
chk_cmd() {
  [ "$(cat "$CMD_FILE" 2>/dev/null)" = "$(cmd_content)" ] && [ -x "$CMD_FILE" ] \
    && [ "$(cat "$LAB_FILE" 2>/dev/null)" = "$(lab_content)" ] && [ -x "$LAB_FILE" ] && { REASON="$LAB_FILE, $CMD_FILE"; return 0; }
  REASON="chưa có lệnh $LAB_FILE / $CMD_FILE (hoặc trỏ repo khác)"; return 1
}
fix_cmd() {
  local t u; t="$(mktemp)"; u="$(mktemp)"; cmd_content > "$t"; lab_content > "$u"; chmod 644 "$t" "$u"
  fix "cài lệnh lab và sandbox" "sudo install -m 755 '$t' '$CMD_FILE'" "sudo install -m 755 '$u' '$LAB_FILE'"
}

# ---------------------------------------------------------------- systemd: mạng riêng tự có lại sau khi khởi động lại
unit_net_content() {
  cat <<EOF
# Sinh bởi emu/sandbox/setup/sandbox_env.sh, đừng sửa tay
[Unit]
Description=IoT sandbox: netns mỗi máy IoT + gateway + luật cô lập (emu/sandbox/net/sandbox_net.sh)
After=network-online.target docker.service ufw.service firewalld.service NetworkManager.service systemd-networkd.service
Wants=network-online.target

[Service]
Type=oneshot
RemainAfterExit=yes
Environment=SBX_OWNER=$SBX_USER
ExecStart=/bin/bash $SBX_DIR/net/sandbox_net.sh up
ExecStop=/bin/bash $SBX_DIR/net/sandbox_net.sh down --force

[Install]
WantedBy=multi-user.target
EOF
}
unit_worker_content() {
  cat <<EOF
# Sinh bởi emu/sandbox/setup/sandbox_env.sh, đừng sửa tay
[Unit]
Description=IoT sandbox: worker CIC (server.py) cho máy %i
BindsTo=$UNIT_NET
After=$UNIT_NET

[Service]
Environment=SBX_OWNER=$SBX_USER
ExecStart=/bin/bash $SBX_DIR/cli/sandbox_worker.sh %i
Restart=on-failure
RestartSec=3
StandardOutput=append:$SBX_LOG_DIR/worker_%i.log
StandardError=inherit

[Install]
WantedBy=multi-user.target
EOF
}
chk_units() {
  if [ $HAS_SYSTEMD = 0 ]; then
    REASON="máy không chạy systemd: mạng riêng KHÔNG tự có lại sau khi khởi động lại (mỗi lần bật phải chạy: sandbox start)"
    return 1
  fi
  [ "$(cat "/etc/systemd/system/$UNIT_NET" 2>/dev/null)" = "$(unit_net_content)" ] || { REASON="chưa cài / khác bản mới: $UNIT_NET"; return 1; }
  [ "$(cat "/etc/systemd/system/$UNIT_WORKER" 2>/dev/null)" = "$(unit_worker_content)" ] || { REASON="chưa cài / khác bản mới: $UNIT_WORKER"; return 1; }
  systemctl is-enabled -q "$UNIT_NET" || { REASON="$UNIT_NET chưa bật lúc khởi động"; return 1; }
  systemctl is-active -q "$UNIT_NET" || { REASON="$UNIT_NET chưa chạy"; return 1; }
  # Chỉ máy 1 mỗi chip bật worker lúc khởi động; máy 2.. do `sandbox run` bật khi cần rồi tắt (đỡ RAM)
  local c
  for c in "${SBX_CHIPS[@]}"; do
    systemctl is-enabled -q "iot-sandbox-worker@$c" || { REASON="worker $c chưa bật lúc khởi động"; return 1; }
  done
  REASON="$UNIT_NET (bật lúc khởi động), iot-sandbox-worker@{arm,mips,mipsel,x86} (máy 1; máy khác sandbox run bật khi cần)"; return 0
}
fix_units() {
  [ $HAS_SYSTEMD = 1 ] || return 1
  local t1 t2; t1="$(mktemp)"; t2="$(mktemp)"
  unit_net_content > "$t1"; unit_worker_content > "$t2"; chmod 644 "$t1" "$t2"
  fix "cài systemd unit: dựng mạng riêng + luật cô lập mỗi lần khởi động, worker chạy sau đó" \
    "sudo install -m 644 '$t1' /etc/systemd/system/$UNIT_NET" \
    "sudo install -m 644 '$t2' /etc/systemd/system/$UNIT_WORKER" \
    "sudo systemctl daemon-reload" \
    "sudo systemctl enable $UNIT_NET" \
    "sudo systemctl restart $UNIT_NET" \
    "sudo systemctl enable iot-sandbox-worker@arm iot-sandbox-worker@mips iot-sandbox-worker@mipsel iot-sandbox-worker@x86"
}

chk_net() {
  sbx_conf_load
  if bash "$SBX_DIR/net/sandbox_net.sh" verify -q; then
    REASON="$(sbx_slots | wc -l) máy ($SLOTS_PER_CHIP máy/chip): netns sbx-<máy> (br0/tap0/eth0, SBX-VM, SBX-BR) + gateway sbxg-<máy> (SBX-GW, SBX-GWO)"
    return 0
  fi
  REASON="cấu hình chưa đúng: $(bash "$SBX_DIR/net/sandbox_net.sh" verify 2>/dev/null | grep -c HỎNG) mục hỏng (xem: sandbox_net.sh verify)"
  return 1
}
fix_net() {
  if [ $HAS_SYSTEMD = 1 ] && systemctl is-enabled -q "$UNIT_NET" 2>/dev/null; then
    fix "dựng lại mạng riêng" "sudo systemctl restart $UNIT_NET"
  else
    fix "dựng lại mạng riêng" "sudo bash '$SBX_DIR/net/sandbox_net.sh' up"
  fi
}

chk_probe() {
  local out
  if out="$(bash "$SBX_DIR/net/sandbox_net.sh" probe 2>&1)"; then
    REASON="máy dò ở vị trí máy IoT (mọi máy): chỉ tới được cổng worker; gateway, Ubuntu, máy IoT khác, Internet đều bị chặn"; return 0
  fi
  printf '%s\n' "$out" | grep -E 'HỎNG|LƯU Ý' | sed 's/^/  /'
  REASON="kiểm thật KHÔNG đạt → không cho chạy mẫu"; return 1
}

# ---------------------------------------------------------------- Host-only IP cố định
hostonly_candidates() {   # card thật, không phải card của sandbox/docker
  ip -o link show | awk -F': ' '{sub(/@.*/,"",$2); print $2}' \
    | grep -vE '^(lo|sbx|veth|docker|br-|virbr|tap|tun|vmnet|wg|ifb)' || true
}
default_iface() { ip route show default 2>/dev/null | awk '{print $5; exit}'; }
chk_hostonly() {
  sbx_conf_load
  [ -n "$HOSTONLY_IFACE" ] && [ -n "$HOSTONLY_IP" ] || { REASON="chưa chọn card Host-only và IP cố định (sandbox.conf)"; return 1; }
  ip link show "$HOSTONLY_IFACE" >/dev/null 2>&1 || { REASON="không có card $HOSTONLY_IFACE"; return 1; }
  ip -o -4 addr show dev "$HOSTONLY_IFACE" | grep -q "inet $HOSTONLY_IP " || { REASON="$HOSTONLY_IFACE chưa có $HOSTONLY_IP"; return 1; }
  if command -v netplan >/dev/null; then
    [ -f "$NETPLAN_FILE" ] || { REASON="IP có nhưng chưa ghi cố định ($NETPLAN_FILE), khởi động lại sẽ mất"; return 1; }
  fi
  [ "$(default_iface)" = "$HOSTONLY_IFACE" ] && note "Route ra Internet đang đi qua card Host-only $HOSTONLY_IFACE? Card Host-only thường không có gateway; kiểm lại VMware."
  REASON="$HOSTONLY_IFACE = $HOSTONLY_IP (laptop SSH vào địa chỉ này)"; return 0
}
fix_hostonly() {
  local cands def iface="" ip_now ip_new
  mapfile -t cands < <(hostonly_candidates)
  def="$(default_iface)"
  say "    Card mạng trong Ubuntu:"
  local c
  for c in "${cands[@]}"; do
    say "      $c  $(ip -o -4 addr show dev "$c" | awk '{print $4}' | tr '\n' ' ')$([ "$c" = "$def" ] && echo ' ← có route ra Internet (card NAT tạm?)')"
  done
  if [ -n "$HOSTONLY_IFACE" ]; then iface="$HOSTONLY_IFACE"
  else
    local others=()
    for c in "${cands[@]}"; do [ "$c" != "$def" ] && others+=("$c"); done
    # Không bao giờ tự chọn card đang có route ra Internet (card NAT tạm): chỉ chọn khi còn đúng 1 card khác.
    [ ${#others[@]} -eq 1 ] && iface="${others[0]}"
  fi
  if [ -t 0 ] && [ "${SBX_YES:-0}" != 1 ]; then
    read -r -p "    Card Host-only [${iface:-gõ tên}]: " c; iface="${c:-$iface}"
  fi
  [ -n "$iface" ] && ip link show "$iface" >/dev/null 2>&1 || { info "    không xác định được card Host-only (cần 1 card không có route ra Internet). Thêm card Host-only trong VMware (VM Settings → Add → Network Adapter → Host-only) rồi chạy: sandbox check"; return 1; }
  if [ "$iface" = "$def" ] && ! ask_yn "    $iface đang có route ra Internet, không giống card Host-only. Vẫn dùng?" "n"; then return 1; fi
  ip_now="$(ip -o -4 addr show dev "$iface" | awk '{print $4; exit}')"
  if [ -n "$ip_now" ]; then ip_new="${ip_now%.*/*}.10/${ip_now#*/}"; else
    ip_new="${HOSTONLY_IP:-192.168.56.10/24}"
    say "    ${C_WARN}$iface chưa có IP (DHCP Host-only của VMware chưa cấp?). Đề xuất $ip_new chỉ là đoán: IP phải CÙNG MẠNG"
    say "    với card VMnet1 trên laptop (Windows: ipconfig, dòng 'VMware Network Adapter VMnet1'; Linux: ip -br a show vmnet1),"
    say "    ví dụ laptop 192.168.150.1 thì nhập 192.168.150.10/24.${C_0}"
  fi
  [ -n "$HOSTONLY_IP" ] && ip_new="$HOSTONLY_IP"
  if [ -t 0 ] && [ "${SBX_YES:-0}" != 1 ]; then
    say "    VMware Host-only cấp DHCP từ .128; .10 nằm ngoài dải DHCP. VirtualBox: 192.168.56.10/24."
    read -r -p "    IP cố định cho Ubuntu [${ip_new}]: " c; ip_new="${c:-$ip_new}"
  fi
  [[ "$ip_new" =~ ^[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+/[0-9]+$ ]] || { info "    IP '$ip_new' sai dạng (vd 192.168.56.10/24)"; return 1; }
  local cmds=("sed -i 's|^HOSTONLY_IFACE=.*|HOSTONLY_IFACE=\"$iface\"|; s|^HOSTONLY_IP=.*|HOSTONLY_IP=\"$ip_new\"|' '$SBX_CONF'")
  if command -v netplan >/dev/null; then
    local t; t="$(mktemp)"
    printf '# Sinh bởi emu/sandbox/setup/sandbox_env.sh: IP cố định trên card Host-only (không cần VMware Tools)\nnetwork:\n  version: 2\n  ethernets:\n    %s:\n      dhcp4: false\n      dhcp6: false\n      addresses: [%s]\n' "$iface" "$ip_new" > "$t"
    cmds+=("sudo install -m 600 '$t' $NETPLAN_FILE" "sudo netplan apply")
    [ -n "${SSH_CONNECTION:-}" ] && say "    ${C_WARN}Đang SSH vào Ubuntu: nếu SSH đi qua $iface, kết nối có thể rớt; SSH lại vào ${ip_new%/*}.${C_0}"
  else
    cmds+=("sudo ip addr replace $ip_new dev $iface" "sudo ip link set $iface up")
    say "    Không có netplan: chỉ đặt IP tạm. Ghi cố định theo cách mạng của bản Linux này."
  fi
  fix "đặt IP cố định ${ip_new} cho card Host-only $iface" "${cmds[@]}"
}

ssh_unit() { systemctl list-unit-files ssh.service >/dev/null 2>&1 && echo ssh || echo sshd; }
chk_sshd() {
  # Ubuntu 24.04 bật ssh qua ssh.socket; 22.04 qua ssh.service. Đang nghe cổng 22 là đủ.
  ss -ltn 2>/dev/null | grep -qE '[:.]22\s' || { REASON="không có tiến trình nghe cổng 22 (laptop không SSH vào được)"; return 1; }
  if [ $HAS_SYSTEMD = 1 ] && ! systemctl is-enabled -q "$(ssh_unit).service" 2>/dev/null && ! systemctl is-enabled -q ssh.socket 2>/dev/null; then
    REASON="ssh đang chạy nhưng chưa bật lúc khởi động"; return 1
  fi
  REASON="đang nghe cổng 22. Khoá của laptop: lab doctor tự tạo và chép vào ~/.ssh/authorized_keys"; return 0
}
fix_sshd() {
  if [ $HAS_SYSTEMD = 1 ]; then fix "bật SSH server (và bật lúc khởi động)" "sudo systemctl enable --now $(ssh_unit).service"
  else fix "chạy SSH server (máy không có systemd: phải chạy lại sau mỗi lần khởi động)" "sudo mkdir -p /run/sshd" "sudo /usr/sbin/sshd"; fi
}

# guestinfo của VMware: laptop đọc user / IP / repo bằng `vmrun readVariable` mà không cần mật khẩu (lab tự điền
# lab.conf). Chỉ khi chạy trong VMware; setup/guestinfo.sh ghi lại mỗi lần khởi động (guestinfo mất khi tắt máy).
GUESTINFO_UNIT=/etc/systemd/system/iot-sandbox-guestinfo.service
chk_guestinfo() {
  [ "$(systemd-detect-virt 2>/dev/null)" = vmware ] || { REASON="không chạy trong VMware: bỏ qua"; return 0; }
  [ $HAS_SYSTEMD = 1 ] || { REASON="không có systemd: bỏ qua (lab trên laptop hỏi user khi chép khoá SSH)"; return 0; }
  command -v vmware-rpctool >/dev/null || { REASON="chưa có open-vm-tools (vmware-rpctool)"; return 1; }
  systemctl is-enabled -q iot-sandbox-guestinfo 2>/dev/null || { REASON="chưa có dịch vụ ghi guestinfo lúc khởi động"; return 1; }
  [ "$(vmware-rpctool 'info-get guestinfo.sbx.user' 2>/dev/null)" = "$SBX_USER" ] \
    || { REASON="guestinfo.sbx.user chưa đặt (dịch vụ chưa chạy?)"; return 1; }
  REASON="laptop đọc được user / IP qua vmrun, không cần mật khẩu"; return 0
}
fix_guestinfo() {
  fix "cài open-vm-tools và dịch vụ ghi guestinfo (user, IP Host-only, repo) mỗi lần khởi động" \
    "sudo apt-get install -y open-vm-tools" \
    "printf '%s\n' '[Unit]' 'Description=iot-sandbox: ghi user/IP vao guestinfo cho lab tren laptop' 'After=vmtoolsd.service network-online.target' 'Wants=vmtoolsd.service' '' '[Service]' 'Type=oneshot' 'ExecStart=/bin/bash $SBX_SETUP_DIR/guestinfo.sh' '' '[Install]' 'WantedBy=multi-user.target' | sudo tee $GUESTINFO_UNIT >/dev/null" \
    "sudo systemctl daemon-reload" \
    "sudo systemctl enable --now iot-sandbox-guestinfo.service" \
    "sudo systemctl restart iot-sandbox-guestinfo.service"
}

check_internet_note() {
  local d; d="$(default_iface)"
  if [ -n "$d" ] && timeout 3 bash -c 'exec 3<>/dev/tcp/1.1.1.1/443' 2>/dev/null; then
    # LAB_NAT=1: lab trên laptop tự cắm card NAT cho lúc cài / kéo Drive và tự rút trước khi chạy mẫu → không cần nhắc
    if [ "${LAB_NAT:-0}" = 1 ]; then ok "Ubuntu đang ra Internet qua $d (card NAT tạm, lab tự rút trước khi chạy mẫu)"; return; fi
    note "Ubuntu đang ra được Internet qua $d. Chạy lab từ laptop thì lab tự rút card NAT trước khi chạy mẫu; tự làm tay: VMware VM Settings → Network Adapter NAT → bỏ 'Connected'. Máy IoT vẫn bị chặn nhờ luật cô lập, nhưng yêu cầu lab là cả máy không ra Internet."
  else
    ok "Ubuntu không ra Internet"
  fi
}

chk_nm() {
  systemctl is-active -q NetworkManager 2>/dev/null || { REASON="không dùng NetworkManager"; return 0; }
  grep -q 'interface-name:sbx-\*' "$NM_FILE" 2>/dev/null && { REASON="NetworkManager bỏ qua card sbx-*"; return 0; }
  REASON="NetworkManager có thể tự cấu hình card sbx-* (DHCP)"; return 1
}
fix_nm() {
  fix "bảo NetworkManager không đụng vào card sbx-*" \
    "printf '[keyfile]\nunmanaged-devices=interface-name:sbx-*;interface-name:sbxp-*\n' | sudo tee $NM_FILE >/dev/null" \
    "sudo systemctl reload NetworkManager"
}

chk_login() {
  grep -qF "$PROFILE_MARK_BEGIN" "$SBX_HOME/.profile" 2>/dev/null && { REASON="đăng nhập ở cửa sổ VMware (tty1) tự mở tmux: sandbox tmux"; return 0; }
  REASON="chưa tự mở tmux khi đăng nhập ở cửa sổ VMware"; return 1
}
fix_login() {
  local t; t="$(mktemp)"; chmod 644 "$t"
  printf '%s\n' "$PROFILE_MARK_BEGIN" \
    '# Đăng nhập ở cửa sổ VMware (tty1): mở bảng trạng thái + 4 console máy IoT. Thoát tmux thì về shell.' \
    'if [ -z "$TMUX" ] && [ "$(tty)" = /dev/tty1 ] && command -v sandbox >/dev/null; then sandbox tmux; fi' \
    "$PROFILE_MARK_END" > "$t"
  local asu=""; [ "$(id -u)" -eq 0 ] && asu="sudo -u $SBX_USER "
  fix "thêm vào ~/.profile: đăng nhập ở tty1 (cửa sổ VMware) thì tự mở tmux" "${asu}sh -c 'cat \"$t\" >> \"$SBX_HOME/.profile\"'"
}
offer_autologin() {
  [ $HAS_SYSTEMD = 1 ] || return 0
  local f=/etc/systemd/system/getty@tty1.service.d/iot-sandbox-autologin.conf
  [ -f "$f" ] && { ok "tty1 tự đăng nhập user $SBX_USER"; return 0; }
  systemctl is-active -q display-manager 2>/dev/null && { info "  Có giao diện đồ hoạ: mở Terminal rồi gõ 'sandbox tmux' để xem bảng trạng thái."; return 0; }
  say "  Tuỳ chọn: tự đăng nhập user $SBX_USER ở cửa sổ VMware (tty1) để thấy ngay bảng trạng thái."
  say "  Ai mở được cửa sổ VMware là có shell của $SBX_USER (có sudo). Chỉ nên bật trên máy ảo lab."
  ask_yn "  Bật tự đăng nhập tty1?" "n" || return 0
  local t; t="$(mktemp)"
  printf '[Service]\nExecStart=\nExecStart=-/sbin/agetty --autologin %s --noclear %%I $TERM\n' "$SBX_USER" > "$t"
  srun install -D -m 644 "$t" "$f"
  srun systemctl daemon-reload
}

chk_workers() {   # máy 1 mỗi chip; máy khác chỉ chạy khi sandbox run cần
  local s st=() n=0 extra=0
  sbx_conf_load
  for s in $(sbx_slots); do
    if [ "$(sbx_slot_idx "$s")" = 1 ]; then
      if curl_worker "$s"; then st+=("$s chạy"); n=$((n + 1)); else st+=("$s dừng"); fi
    elif curl_worker "$s"; then extra=$((extra + 1))
    fi
  done
  REASON="${st[*]}; máy khác đang chạy worker: $extra"
  [ $n -eq 4 ]
}
curl_worker() { sudo -n ip netns exec "$(sbx_ns "$1")" curl -s -m 2 -o /dev/null "http://$(sbx_wip "$1"):$SBX_WORKER_PORT/healthcheck" 2>/dev/null; }

# ---------------------------------------------------------------- bật thử máy IoT: cô lập từ trong máy IoT + đo RAM
boot_test() {
  step "Bật thử máy IoT (cô lập từ trong máy IoT + đo RAM thật)"
  local chips=() c n
  n=4; [ $BOOT_ALL = 1 ] || n=$RAM_ALLOWED
  # boottest.py chỉ thử máy 1 mỗi chip (subnet 60–63); máy khác dùng chung luật, kiểm bằng probe
  for c in "${ARGS_CHIPS[@]}"; do sbx_is_chip "$c" || die "--boot-test chỉ nhận tên chip (${SBX_CHIPS[*]}), không nhận $c"; done
  if [ ${#ARGS_CHIPS[@]} -gt 0 ]; then chips=("${ARGS_CHIPS[@]}"); else
    # chip tốn RAM nhất trước
    mapfile -t chips < <(for c in "${SBX_CHIPS[@]}"; do v="QEMU_RSS_${c^^}"; echo "${!v} $c"; done | sort -rn | awk '{print $2}' | head -n "$n")
  fi
  [ ${#chips[@]} -lt 4 ] && note "Bật ${#chips[@]} máy cùng lúc (RAM cho phép $RAM_ALLOWED). Muốn đo đủ 4 máy cùng lúc: thêm --all (có thể dùng swap)."
  say "  Bật cùng lúc: ${chips[*]}; mỗi máy: boot, đặt mạng như analysis.py, thử kết nối từ trong máy IoT, đứng yên ${BOOT_IDLE} s."
  say "  Mất khoảng $((BOOT_IDLE / 60 + 3)) phút."
  local srv_mb=0 pids
  pids="$(pgrep -f "$SBX_DIR/worker/server.py" | tr '\n' ',' || true)"
  [ -n "$pids" ] && srv_mb="$(ps -o rss= -p "${pids%,}" | awk '{s+=$1;n++} END{if(n) print int(s/n/1024); else print 0}')"
  local total base_used min_avail
  total="$(mem_total_mb)"; base_used=$((total - $(mem_avail_mb))); min_avail=$(mem_avail_mb)
  mkdir -p "$SBX_LOG_DIR/boottest"
  local bpids=()
  for c in "${chips[@]}"; do
    rm -f "$SBX_LOG_DIR/boottest/$c.json"
    sudo bash "$SBX_DIR/cli/sandbox_worker.sh" "$c" --run python "$SBX_SETUP_DIR/boottest.py" vm "$c" \
      --idle "$BOOT_IDLE" --hostonly-ip "${HOSTONLY_IP%/*}" 2>&1 | tee "$SBX_LOG_DIR/boottest/$c.log" | sed 's/^/  /' &
    bpids+=($!)
  done
  while :; do
    local alive=0 p
    for p in "${bpids[@]}"; do kill -0 "$p" 2>/dev/null && alive=1; done
    [ $alive = 1 ] || break
    local a; a=$(mem_avail_mb); [ "$a" -lt "$min_avail" ] && min_avail=$a
    sleep 2
  done
  wait || true
  local ok_all=1
  for c in "${chips[@]}"; do
    grep -q '"isolation_ok": true' "$SBX_LOG_DIR/boottest/$c.json" 2>/dev/null || ok_all=0
  done
  local rep=("$SBX_VENV/bin/python" "$SBX_SETUP_DIR/boottest.py" report --chips "$(IFS=,; echo "${chips[*]}")"
             --base-used "$base_used" --min-avail "$min_avail" --mem-total "$total" --server-mb "$srv_mb")
  systemd-detect-virt --container -q 2>/dev/null && rep+=(--skip-base)
  SBX_VAR="$SBX_VAR" "${rep[@]}" | tee -a "${SBX_LOG:-/dev/null}"
  if [ $ok_all = 1 ]; then ok "cô lập kiểm từ trong máy IoT: đạt (${chips[*]})"
  else bad "cô lập kiểm từ trong máy IoT: KHÔNG đạt hoặc máy IoT không boot (xem $SBX_LOG_DIR/boottest/)"; FAILS=$((FAILS + 1)); fi
  if ask_yn "  Ghi số đo RAM vào $SBX_SETUP_DIR/ram_profile.conf (trong repo, nhớ commit)?" "y"; then
    SBX_VAR="$SBX_VAR" "${rep[@]}" --write >/dev/null && ok "đã ghi số đo vào ram_profile.conf"
    sbx_ram_load
  fi
}

# ---------------------------------------------------------------- các bước
section_packages() {
  step "Gói và phần mềm"
  item "/dev/net/tun" chk_tun fix_tun || true
  item "gói apt" chk_apt fix_apt || true
  item "QEMU" chk_qemu_rom fix_qemu_rom || true
  item "INetSim không tự chạy trên Ubuntu" chk_inetsim_off fix_inetsim_off || true
  item "tshark" chk_tshark fix_tshark || true
  item "QEMU / tshark như CIC (6.2 / 3.6)" chk_qemu_cic fix_qemu_cic || true
  item "image CIC" chk_images "" || true
  item "sadf ghim bản (đọc realtime sar)" chk_sadf fix_sadf || true
}
section_files() {
  step "Thư mục, venv, lệnh sandbox"
  item "~/sandbox_var" chk_var fix_var || true
  item "số máy IoT chạy cùng lúc" chk_max_parallel fix_max_parallel || true
  item "venv Python" chk_venv fix_venv || true
  item "/etc/iot-sandbox.conf" chk_etc_conf fix_etc_conf || true
  item "lệnh lab / sandbox" chk_cmd fix_cmd || true
}
section_net() {
  step "Mạng riêng mỗi máy IoT và luật cô lập"
  item "NetworkManager" chk_nm fix_nm || true
  item "tự dựng lại sau khi khởi động lại" chk_units fix_units || true
  item "cấu hình mạng riêng" chk_net fix_net || true
  if ! item "KIỂM THẬT cô lập" chk_probe fix_net; then
    say "  ${C_BAD}Luật cô lập chưa đạt: lệnh 'sandbox run' sẽ từ chối chạy mẫu.${C_0}"
  fi
}
section_access() {
  step "Truy cập từ laptop và màn hình VMware"
  item "IP cố định Host-only" chk_hostonly fix_hostonly || true
  item "SSH server" chk_sshd fix_sshd || true
  item "guestinfo cho lab trên laptop (user / IP, không cần mật khẩu)" chk_guestinfo fix_guestinfo || true
  item "quyền đọc RAM máy IoT (realtime < 1 s)" chk_rtsudo fix_rtsudo || true
  check_internet_note
  item "tmux khi đăng nhập" chk_login fix_login || true
  [ "$MODE" = install ] && offer_autologin
  if chk_workers; then ok "worker: $REASON"
  else info "  worker: $REASON. Không phải lỗi; bật bằng 'sandbox start' (hoặc 'lab start' từ laptop)."; fi
}

summary() {
  step "Kết quả"
  sbx_conf_load
  if [ $FAILS -eq 0 ]; then
    say "  ${C_OK}Đạt hết${C_0} (${WARNS} lưu ý). Nhật ký: $SBX_LOG"
  else
    say "  ${C_BAD}$FAILS mục còn hỏng${C_0}, ${WARNS} lưu ý. Sửa rồi chạy lại: bash $SBX_SETUP_DIR/sandbox_env.sh check"
    say "  Nhật ký: $SBX_LOG"
  fi
  say "  Laptop: chạy lab (hoặc .\lab.ps1), mục 1 rồi mục 8; lab tự tìm máy này (IP ${HOSTONLY_IP%/*}, user $SBX_USER)"
  say "  Tiếp (ở đây hoặc từ laptop): lab status | lab start | lab selftest | lab help"
}

# ---------------------------------------------------------------- main
usage() { sed -n '2,17p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit "${1:-0}"; }
while [ $# -gt 0 ]; do
  case "$1" in
    install|check|ram|net-up|net-down|probe) MODE="$1" ;;
    -y|--yes) SBX_YES=1 ;;
    -q|--quiet) SBX_QUIET=1 ;;
    --boot-test) BOOT_TEST=1 ;;
    --all) BOOT_ALL=1 ;;
    --idle) shift; BOOT_IDLE="${1:?--idle cần số giây}" ;;
    -h|--help) usage ;;
    *) sbx_is_slot "$1" && ARGS_CHIPS+=("$1") || { echo "Tham số lạ: $1"; usage 2; } ;;
  esac
  shift
done
[ "$MODE" = install ] && FIX_MODE="auto"

case "$MODE" in
  net-up)   exec bash "$SBX_DIR/net/sandbox_net.sh" up "${ARGS_CHIPS[@]}" ;;
  net-down) exec bash "$SBX_DIR/net/sandbox_net.sh" down "${ARGS_CHIPS[@]}" ;;
  probe)    exec bash "$SBX_DIR/net/sandbox_net.sh" probe "${ARGS_CHIPS[@]}" ;;
esac

sbx_log_open "setup_$MODE"
say "${C_B}IoT sandbox: $MODE${C_0}  (repo $SBX_REPO, user $SBX_USER, dữ liệu $SBX_VAR)"
check_os
check_cpu_ram
[ "$MODE" = ram ] && exit 0
check_sudo
section_packages
section_files
section_net
section_access
[ $BOOT_TEST = 1 ] && boot_test
summary
[ $FAILS -eq 0 ]
