#!/usr/bin/env bash
# shellcheck disable=SC2015,SC2029
# lab.sh — LỆNH DUY NHẤT của sandbox trên Linux (bản Windows: lab.ps1, cùng bộ lệnh).
# Chạy ở đâu cũng được:
#   - trên laptop Linux: điều khiển máy ảo Ubuntu qua SSH (mạng Host-only)
#   - trong chính Ubuntu sandbox (sau `lab.sh install`): làm tại chỗ, không SSH
# Tự nhận biết (có /etc/iot-sandbox.conf trỏ đúng repo này = đang ở trong Ubuntu); ép bằng --here / --laptop.
# `lab.sh help` in đủ lệnh. Các file trong setup/, net/, cli/ là phần bên trong, không cần gọi trực tiếp.
# Thiết kế: emu/sandbox/README.md. Cấu hình laptop: lab.conf cạnh file này (chép từ lab.conf.example). -y: tự trả lời "có".
set -euo pipefail

HOST_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CONF="$HOST_DIR/lab.conf"
PROFILE="$HOST_DIR/setup/ram_profile.conf"
LOG="$HOST_DIR/lab.log"
CHIPS=(arm mips mipsel x86)
YES=0
FAILS=0

if [ -t 1 ]; then C_OK=$'\e[32m' C_BAD=$'\e[31m' C_WARN=$'\e[33m' C_DIM=$'\e[2m' C_B=$'\e[1m' C_0=$'\e[0m'
else C_OK="" C_BAD="" C_WARN="" C_DIM="" C_B="" C_0=""; fi
_log() { printf '%s %s\n' "$(date '+%F %T')" "$*" >> "$LOG" 2>/dev/null || true; }
say()  { printf '%s\n' "$*"; _log "$*"; }
step() { printf '\n%s==== %s ====%s\n' "$C_B" "$*" "$C_0"; _log "==== $*"; }
ok()   { printf '  %s[ĐẠT]%s %s\n' "$C_OK" "$C_0" "$*"; _log "[ĐẠT] $*"; }
bad()  { printf '  %s[HỎNG]%s %s\n' "$C_BAD" "$C_0" "$*"; _log "[HỎNG] $*"; FAILS=$((FAILS + 1)); }
warn() { printf '  %s[LƯU Ý]%s %s\n' "$C_WARN" "$C_0" "$*"; _log "[LƯU Ý] $*"; }
info() { printf '  %s%s%s\n' "$C_DIM" "$*" "$C_0"; _log "$*"; }
die()  { printf '\n%s[LỖI]%s %s\n' "$C_BAD" "$C_0" "$*" >&2; _log "[LỖI] $*"; exit 1; }
ask_yn() {
  local q="$1" def="${2:-n}" hint ans
  [ "$def" = y ] && hint="[Y/n]" || hint="[y/N]"
  if [ $YES = 1 ]; then echo "$q $hint y (-y)"; return 0; fi
  [ -t 0 ] || { echo "$q $hint $def (không có bàn phím)"; [ "$def" = y ]; return; }
  while true; do
    read -r -p "$q $hint " ans || return 1
    case "${ans:-$def}" in y|Y|yes|c|có) _log "HỎI $q → y"; return 0 ;; n|N|no|k|không) _log "HỎI $q → n"; return 1 ;; esac
  done
}
# fix "mô tả" 'lệnh' ...: in lệnh, hỏi, chạy
fix() {
  local d="$1" c; shift
  printf '    %sCách sửa:%s %s\n' "$C_B" "$C_0" "$d"
  for c in "$@"; do printf '      %s$ %s%s\n' "$C_DIM" "$c" "$C_0"; done
  ask_yn "    Chạy các lệnh trên?" n || { info "    bỏ qua"; return 1; }
  for c in "$@"; do _log "\$ $c"; eval "$c" || { bad "lệnh lỗi: $c"; return 1; }; done
}

# ---------------------------------------------------------------- cấu hình
conf_get() { sed -n "s/^$1=//p" "$CONF" 2>/dev/null | tail -1 | tr -d '\r'; }
conf_set() {
  [ -f "$CONF" ] || cp "$HOST_DIR/lab.conf.example" "$CONF"
  if grep -q "^$1=" "$CONF"; then sed -i "s|^$1=.*|$1=$2|" "$CONF"; else echo "$1=$2" >> "$CONF"; fi
}
load_conf() {
  # lab.conf của bản cũ nằm ở host/: chuyển sang chỗ mới
  [ -f "$CONF" ] || [ ! -f "$HOST_DIR/host/lab.conf" ] || { mv "$HOST_DIR/host/lab.conf" "$CONF"; warn "Đã chuyển host/lab.conf → $CONF"; }
  [ -f "$CONF" ] || { cp "$HOST_DIR/lab.conf.example" "$CONF"; warn "Chưa có lab.conf, đã tạo từ lab.conf.example: $CONF (sửa VM_IP, VM_USER, VMX_PATH)"; }
  VM_IP="$(conf_get VM_IP)"; VM_USER="$(conf_get VM_USER)"; SSH_KEY="$(conf_get SSH_KEY)"
  VIRT="$(conf_get VIRT)"; VMX_PATH="$(conf_get VMX_PATH)"; VBOX_NAME="$(conf_get VBOX_NAME)"
  MAX_PARALLEL="$(conf_get MAX_PARALLEL)"; PULL_DIR="$(conf_get PULL_DIR)"; SAMPLES_DIR="$(conf_get SAMPLES_DIR)"
  SAMPLES_DIR="${SAMPLES_DIR:-$HOME/sandbox_samples}"; case "$SAMPLES_DIR" in "~"*) SAMPLES_DIR="$HOME${SAMPLES_DIR#\~}" ;; esac
  SSH_KEY="${SSH_KEY:-$HOME/.ssh/id_ed25519}"; VIRT="${VIRT:-auto}"; MAX_PARALLEL="${MAX_PARALLEL:-4}"
  PULL_DIR="${PULL_DIR:-sandbox_pull}"; case "$PULL_DIR" in /*) ;; *) PULL_DIR="$HOST_DIR/$PULL_DIR" ;; esac
  SIEM_VMX="$(conf_get SIEM_VMX_PATH)"; SIEM_VBOX="$(conf_get SIEM_VBOX_NAME)"; SIEM_IP="$(conf_get SIEM_IP)"
}
prof() { sed -n "s/^$1=\([^#]*\).*/\1/p" "$PROFILE" | tr -d ' \r'; }

SSH_OPTS=()
ssh_opts() {
  # accept-new: lần đầu tự nhận host key của Ubuntu (mạng Host-only riêng), về sau đổi key thì vẫn báo lỗi như thường.
  # Không có dòng này thì lệnh không tương tác (BatchMode) bị chặn ở câu hỏi "yes/no" và lab start chờ mãi.
  SSH_OPTS=(-o ConnectTimeout=5 -o ServerAliveInterval=15 -o StrictHostKeyChecking=accept-new)
  if [ -f "$SSH_KEY" ]; then SSH_OPTS+=(-i "$SSH_KEY"); fi
}
target() { echo "$VM_USER@$VM_IP"; }
ssh_ok() { ssh "${SSH_OPTS[@]}" -o BatchMode=yes "$(target)" true 2>/dev/null; }
rsh() { ssh "${SSH_OPTS[@]}" -t "$(target)" "$@"; }        # lệnh tương tác (có thể hỏi mật khẩu sudo)

# ---------------------------------------------------------------- phần mềm ảo hoá
VMRUN=""; VBOXM=""; MODE=""
detect_virt() {
  VMRUN="$(command -v vmrun || true)"; VBOXM="$(command -v VBoxManage || command -v vboxmanage || true)"
  case "$VIRT" in
    vmware) MODE=vmware ;; virtualbox) MODE=virtualbox ;; ssh) MODE=ssh ;;
    *)
      if [ -n "$VMRUN" ]; then MODE=vmware
      elif command -v vmplayer >/dev/null; then MODE=ssh
      elif [ -n "$VBOXM" ]; then MODE=virtualbox
      else MODE=none; fi ;;
  esac
}
vm_running() {
  case "$MODE" in
    vmware) "$VMRUN" list 2>/dev/null | grep -qF "$VMX_PATH" ;;
    virtualbox) "$VBOXM" list runningvms 2>/dev/null | grep -qF "\"$VBOX_NAME\"" ;;
    *) ssh_ok ;;
  esac
}
vmx_get() { sed -n "s/^$1 *= *\"\(.*\)\"/\1/p" "$VMX_PATH" 2>/dev/null | tail -1; }

# ---------------------------------------------------------------- doctor
doctor() {
  load_conf; ssh_opts; detect_virt
  say "${C_B}lab doctor${C_0} (lab.conf: $CONF, nhật ký: $LOG)"

  step "CPU, RAM, ổ đĩa của laptop"
  local cores threads mem vcpus=0 vmmem=0 allowed=4
  threads="$(nproc)"
  cores="$(lscpu -p=core,socket 2>/dev/null | grep -v '^#' | sort -u | wc -l)"; [ "$cores" -gt 0 ] || cores=$threads
  mem="$(awk '/^MemTotal:/{print int($2/1024)}' /proc/meminfo)"
  if [ "$cores" -ge "$(prof VCPU_MIN)" ]; then ok "CPU $cores nhân / $threads luồng"
  else warn "CPU chỉ $cores nhân (cần ≥ $(prof VCPU_MIN)): mỗi máy IoT QEMU chiếm gần trọn 1 nhân. Đề nghị chạy ít máy IoT cùng lúc."; allowed=2; fi
  if [ "$mem" -ge "$(prof LAPTOP_RAM_MIN)" ]; then ok "RAM laptop $mem MB"
  else warn "RAM laptop $mem MB (< 16 GB): hệ điều hành laptop tự chiếm khoảng $(prof WINDOWS_RESERVE) MB, cấp 8 GB cho máy ảo sẽ làm laptop chậm hoặc dùng swap."; fi
  if [ -n "$VMX_PATH" ] && [ -f "$VMX_PATH" ]; then
    vmmem="$(vmx_get memsize)"; vcpus="$(vmx_get numvcpus)"; vcpus="${vcpus:-1}"
    say "  Máy ảo Ubuntu ($VMX_PATH): ${vmmem:-?} MB RAM, ${vcpus} vCPU"
  fi
  local vmtotal=""
  ssh_ok && vmtotal="$(ssh "${SSH_OPTS[@]}" -o BatchMode=yes "$(target)" "awk '/^MemTotal:/{print int(\$2/1024)}' /proc/meminfo; nproc" 2>/dev/null | tr '\n' ' ')"
  local v_mem v_cpu
  read -r v_mem v_cpu <<< "${vmtotal:-}"
  [ -n "${v_cpu:-}" ] && vcpus="$v_cpu"
  if [ -n "${v_mem:-}" ]; then
    say "  Ubuntu báo: MemTotal $v_mem MB, $v_cpu vCPU (đo qua SSH)"
    if [ "$v_mem" -ge "$(prof RAM_OK_ALL)" ]; then :; elif [ "$v_mem" -ge "$(prof RAM_OK_TWO)" ]; then allowed=$((allowed < 2 ? allowed : 2)); else allowed=1; fi
  elif [ "${vmmem:-0}" -gt 0 ]; then
    if [ "$vmmem" -ge 8192 ]; then :; elif [ "$vmmem" -ge 6144 ]; then allowed=$((allowed < 2 ? allowed : 2)); else allowed=1; fi
  fi
  local need4 need2 need1 lbl
  need4=$(( $(prof UBUNTU_BASE) + 4 * $(prof PER_CHIP_EXTRA) + $(prof QEMU_RSS_ARM) + $(prof QEMU_RSS_MIPS) + $(prof QEMU_RSS_MIPSEL) + $(prof QEMU_RSS_X86) ))
  need1=$(( $(prof UBUNTU_BASE) + $(prof PER_CHIP_EXTRA) + $(prof QEMU_RSS_MIPSEL) ))
  need2=$(( need1 + $(prof PER_CHIP_EXTRA) + $(prof QEMU_RSS_MIPS) ))
  lbl="QEMU: $( [ "$(prof QEMU_RSS_SRC)" = measured ] && echo "đo thật $(prof QEMU_RSS_AT)" || echo "ƯỚC LƯỢNG")"
  lbl="$lbl; Ubuntu + worker: $( [ "$(prof UBUNTU_BASE_SRC)" = measured ] && echo "đo thật" || echo "ƯỚC LƯỢNG")"
  say "  RAM Ubuntu cần khoảng: 1 máy IoT $need1 MB, 2 máy $need2 MB, 4 máy $need4 MB ($lbl; lúc chạy mẫu có thể cao hơn)."
  say "  Ngưỡng: Ubuntu ≥ 8 GB → 4 máy; 6–8 GB → tối đa 2; < 6 GB → 1."
  if [ "$allowed" -lt 4 ]; then warn "Đề nghị chạy tối đa $allowed máy IoT cùng lúc."
  else ok "đủ RAM cho 4 máy IoT cùng lúc"; fi
  [ "${vcpus:-0}" -gt 0 ] && [ "$vcpus" -lt "$(prof VCPU_MIN)" ] && warn "Máy ảo chỉ có $vcpus vCPU (cần ≥ $(prof VCPU_MIN)): máy IoT chạy chậm, số đo lệch dataset. Tăng ở VM Settings → Processors."
  if [ "${vmmem:-0}" -gt 0 ] && [ $((vmmem + $(prof WINDOWS_RESERVE))) -gt "$mem" ]; then
    warn "Máy ảo $vmmem MB + laptop cần ~$(prof WINDOWS_RESERVE) MB > RAM laptop $mem MB: sẽ dùng swap."
  fi
  if [ "$MAX_PARALLEL" -gt "$allowed" ]; then
    bad "lab.conf MAX_PARALLEL=$MAX_PARALLEL lớn hơn mức đề nghị $allowed"
    fix "ghi MAX_PARALLEL=$allowed vào lab.conf (lab run sẽ tôn trọng)" "conf_set MAX_PARALLEL $allowed" && FAILS=$((FAILS - 1))
  fi
  local dir free; dir="${VMX_PATH:+$(dirname "$VMX_PATH")}"; dir="${dir:-$HOME}"
  free="$(df -Pm "$dir" | awk 'NR==2{print $4}')"
  if [ "$free" -ge 20000 ]; then ok "ổ trống $free MB ở $dir"; else warn "ổ trống $free MB ở $dir (máy ảo Ubuntu nên có ≥ 20 GB)"; fi

  step "Thư mục mẫu trên laptop"
  mkdir -p "$SAMPLES_DIR" 2>/dev/null || true
  if in_repo "$SAMPLES_DIR"; then bad "SAMPLES_DIR=$SAMPLES_DIR nằm trong repo: mẫu dễ bị git add nhầm. Đổi SAMPLES_DIR trong lab.conf ra ngoài repo."
  elif [ -d "$SAMPLES_DIR" ]; then ok "SAMPLES_DIR=$SAMPLES_DIR (bỏ .zip mẫu vào đây rồi: lab.sh push)"
  else bad "Không tạo được SAMPLES_DIR=$SAMPLES_DIR"; fi

  step "Ảo hoá phần cứng"
  if grep -qE '\b(vmx|svm)\b' /proc/cpuinfo; then ok "VT-x/AMD-V đang bật"
  else bad "Không thấy VT-x/AMD-V. Không tự sửa được: vào BIOS/UEFI (thường phím F2/Del/F10 khi khởi động) → bật 'Intel Virtualization Technology' / 'SVM Mode', lưu, khởi động lại."; fi

  step "Phần mềm ảo hoá"
  case "$MODE" in
    vmware) ok "VMware có vmrun ($VMRUN): chế độ đầy đủ, lab start/stop tự bật/tắt máy" ;;
    ssh) if [ "$VIRT" = ssh ]; then warn "VIRT=ssh trong lab.conf: chế độ chỉ SSH, tự bật máy Ubuntu bằng tay rồi dùng lab"
         else warn "Chỉ có VMware Player (không vmrun): chế độ chỉ SSH, tự bật máy Ubuntu bằng tay rồi dùng lab"; fi ;;
    virtualbox) ok "VirtualBox ($VBOXM): lab start/stop dùng VBoxManage" ;;
    none) bad "Không có VMware/VirtualBox. Tải VMware Workstation Pro (miễn phí cho cá nhân từ 11/2024, cần tài khoản Broadcom): https://www.vmware.com/products/desktop-hypervisor/workstation-and-fusion" ;;
  esac
  if [ "$MODE" = vmware ]; then
    if [ -z "$VMX_PATH" ] || [ ! -f "$VMX_PATH" ]; then
      bad "lab.conf chưa có VMX_PATH đúng (file .vmx của máy Ubuntu)"
      local found; found="$(find "$HOME/vmware" "$HOME" -maxdepth 3 -name '*.vmx' 2>/dev/null | head -5 || true)"
      [ -n "$found" ] && say "    Tìm thấy: $(echo "$found" | tr '\n' ' ')"
    else ok "VMX_PATH: $VMX_PATH"; fi
  fi
  if [ "$MODE" = virtualbox ]; then
    if [ -n "$VBOX_NAME" ] && "$VBOXM" list vms | grep -qF "\"$VBOX_NAME\""; then ok "VirtualBox VM: $VBOX_NAME"
    else bad "lab.conf VBOX_NAME chưa đúng. Có: $("$VBOXM" list vms | cut -d'"' -f2 | tr '\n' ' ')"; fi
  fi

  step "Mạng Host-only"
  case "$MODE" in
    vmware|ssh)
      if ip link show vmnet1 >/dev/null 2>&1; then ok "card Host-only vmnet1: $(ip -o -4 addr show dev vmnet1 | awk '{print $4}')"
      else
        bad "Không có card Host-only vmnet1"
        if command -v vmware-networks >/dev/null; then
          fix "bật lại mạng ảo của VMware" "sudo vmware-networks --start" && ip link show vmnet1 >/dev/null 2>&1 && { ok "đã có vmnet1"; FAILS=$((FAILS - 1)); }
        fi
        ip link show vmnet1 >/dev/null 2>&1 || info "    Làm tay: sudo vmware-netcfg → Add Network → vmnet1 → Host-only, bỏ 'Connect a host virtual adapter' KHÔNG chọn; Subnet ví dụ 192.168.56.0/24. Rồi VM Settings → Network Adapter → Custom: vmnet1."
      fi ;;
    virtualbox)
      if "$VBOXM" list hostonlyifs 2>/dev/null | grep -q '^Name:'; then ok "VirtualBox Host-only: $("$VBOXM" list hostonlyifs | sed -n 's/^Name: *//p' | tr '\n' ' ')"
      else
        bad "VirtualBox chưa có card Host-only"
        fix "tạo card Host-only 192.168.56.1/24" "'$VBOXM' hostonlyif create" "'$VBOXM' hostonlyif ipconfig vboxnet0 --ip 192.168.56.1 --netmask 255.255.255.0" && FAILS=$((FAILS - 1))
      fi ;;
  esac
  if [ -n "$VM_IP" ]; then
    local pre="${VM_IP%.*}."
    ip -o -4 addr | awk '{print $4}' | grep -q "^${pre//./\\.}" && ok "laptop có IP cùng mạng với Ubuntu ($VM_IP)" \
      || warn "laptop không có IP nào cùng mạng ${pre}0/24 với VM_IP=$VM_IP: kiểm lại card Host-only và VM_IP trong lab.conf"
  else bad "lab.conf chưa có VM_IP (IP cố định của Ubuntu, sandbox_env.sh in ra ở cuối)"; fi

  step "SSH"
  command -v ssh >/dev/null && command -v scp >/dev/null && ok "có ssh/scp" || bad "thiếu ssh/scp: sudo apt install openssh-client"
  if ssh_ok; then ok "SSH vào $(target) được (khoá $SSH_KEY)"
  else
    if [ "$MODE" != ssh ] && ! vm_running; then
      bad "Máy Ubuntu chưa bật / chưa tới được"
      [ "$MODE" = vmware ] || [ "$MODE" = virtualbox ] && ask_yn "    Thử lab start?" y && { cmd_start || true; }
    fi
    if ! ssh_ok; then
      local hk; hk="$(ssh "${SSH_OPTS[@]}" -o BatchMode=yes "$(target)" true 2>&1 || true)"
      if [[ "$hk" == *"HOST IDENTIFICATION HAS CHANGED"* ]]; then
        bad "Host key của Ubuntu ở $VM_IP đã đổi so với lần trước laptop lưu (thường do vừa cài lại Ubuntu / SSH server)"
        info "    Chỉ đồng ý nếu bạn vừa cài lại máy ảo Ubuntu này; nếu không thì dừng lại hỏi nhóm (có thể là máy khác trùng IP)."
        fix "xoá host key cũ của $VM_IP trong known_hosts của laptop" "ssh-keygen -R '$VM_IP'" && FAILS=$((FAILS - 1))
      fi
      if ssh_ok; then ok "SSH được"
      elif timeout 5 bash -c "exec 3<>/dev/tcp/$VM_IP/22" 2>/dev/null; then
        bad "Ubuntu mở cổng 22 nhưng SSH bằng khoá không được"
        local cmds=()
        [ -f "$SSH_KEY" ] || cmds+=("mkdir -p '$(dirname "$SSH_KEY")'" "chmod 700 '$(dirname "$SSH_KEY")'" "ssh-keygen -t ed25519 -N '' -f '$SSH_KEY'")
        cmds+=("ssh-copy-id -o StrictHostKeyChecking=accept-new -i '$SSH_KEY.pub' $(target)")
        fix "tạo khoá (nếu chưa có) và chép lên Ubuntu (hỏi mật khẩu Ubuntu 1 lần)" "${cmds[@]}" && ssh_opts && ssh_ok && { ok "SSH được"; FAILS=$((FAILS - 1)); }
      else
        bad "Không tới được $VM_IP:22. Kiểm: Ubuntu đã bật? card mạng của máy ảo là Host-only? sandbox_env.sh đã đặt IP $VM_IP? (cửa sổ VMware: ip -br a)"
      fi
    fi
  fi
  if ssh_ok; then
    step "Kiểm trong Ubuntu (sandbox check)"
    rsh "sandbox check" || FAILS=$((FAILS + 1))
  fi

  step "Kết quả"
  if [ $FAILS -le 0 ]; then say "  ${C_OK}lab doctor: đạt${C_0}"; else say "  ${C_BAD}lab doctor: $FAILS mục còn hỏng${C_0} (nhật ký $LOG)"; fi
  [ $FAILS -le 0 ]
}

# ---------------------------------------------------------------- lệnh
cmd_start() {
  load_conf; ssh_opts; detect_virt
  { [ -n "$SIEM_VMX" ] || [ -n "$SIEM_VBOX" ]; } && siem_cmd start
  if ssh_ok; then say "Ubuntu đang chạy."
  else
    case "$MODE" in
      vmware) [ -f "$VMX_PATH" ] || die "lab.conf: VMX_PATH chưa đúng. Chạy: lab.sh doctor"
              say "\$ vmrun -T ws start $VMX_PATH nogui"; "$VMRUN" -T ws start "$VMX_PATH" nogui ;;
      virtualbox) say "\$ VBoxManage startvm $VBOX_NAME --type headless"; "$VBOXM" startvm "$VBOX_NAME" --type headless ;;
      ssh) say "Chế độ chỉ SSH: hãy bật máy Ubuntu trong VMware Player."; [ -t 0 ] && read -r -p "Bật xong thì Enter... " _ ;;
      none) die "Không có VMware/VirtualBox. Chạy: lab.sh doctor" ;;
    esac
    say "Chờ SSH $(target) (tối đa 3 phút)..."
    local end=$((SECONDS + 180))
    until ssh_ok; do [ $SECONDS -lt $end ] || die "Không SSH được sau 3 phút. Chạy: lab.sh doctor"; sleep 3; done
  fi
  rsh "sandbox start"
}
cmd_stop() {
  load_conf; ssh_opts; detect_virt
  if ssh_ok; then rsh "sandbox stop" || { warn "Còn mẫu đang chạy; chưa tắt máy. Thêm --force để huỷ: lab.sh stop --force"; [ "${1:-}" = --force ] || return 1; rsh "sandbox stop --force"; }; fi
  case "$MODE" in
    vmware) say "\$ vmrun -T ws stop $VMX_PATH soft"; "$VMRUN" -T ws stop "$VMX_PATH" soft ;;
    virtualbox) say "\$ VBoxManage controlvm $VBOX_NAME acpipowerbutton"; "$VBOXM" controlvm "$VBOX_NAME" acpipowerbutton ;;
    *) ask_yn "Tắt máy Ubuntu (sudo poweroff)?" n && rsh "sudo poweroff" || true ;;
  esac
}
need_ssh() { load_conf; ssh_opts; ssh_ok || die "Không SSH được vào $(target). Chạy: lab.sh start hoặc lab.sh doctor"; }
REPO_DIR="$(cd "$HOST_DIR/../.." && pwd)"
in_repo() { local d; d="$(cd "$1" 2>/dev/null && pwd -P)" || return 1; case "$d/" in "$(cd "$REPO_DIR" && pwd -P)/"*) return 0 ;; esac; return 1; }
remote_path() {   # đường dẫn trong Ubuntu (thư mục dữ liệu đổi được lúc cài): var | inbox
  local r; r="$(ssh "${SSH_OPTS[@]}" -o BatchMode=yes "$(target)" "sandbox path $1" 2>/dev/null | tr -d '\r' | tail -1)"
  [ -n "$r" ] || die "Không hỏi được đường dẫn '$1' trong Ubuntu (lệnh sandbox đã cài chưa? sandbox_env.sh)"
  echo "$r"
}
cmd_push() {
  need_ssh
  local src="${1:-}" files=() f move=0
  if [ -z "$src" ]; then
    src="$SAMPLES_DIR"; move=1
    mkdir -p "$src"
  fi
  if [ -d "$src" ]; then
    for f in "$src"/*; do [ -f "$f" ] && files+=("$f"); done
    [ ${#files[@]} -gt 0 ] || { say "Không có file nào trong $src. Bỏ mẫu (.zip có mật khẩu) vào đó rồi chạy lại."; return 0; }
  elif [ -f "$src" ]; then files=("$src")
  else die "Không có file/thư mục: $src"; fi
  in_repo "$(dirname "${files[0]}")" && warn "Mẫu đang nằm trong repo ($REPO_DIR): dễ bị git add nhầm. Nên chuyển ra ngoài (SAMPLES_DIR trong lab.conf)."
  local inbox; inbox="$(remote_path inbox)"
  for f in "${files[@]}"; do
    local name; name="$(basename "$f")"; name="${name//[^A-Za-z0-9._-]/_}"
    case "$name" in *.zip|*.7z) ;; *) warn "$name không phải .zip/.7z: nên nén mẫu kèm mật khẩu để laptop không giữ file chạy được." ;; esac
    # Chép vào tên tạm .<tên>.part rồi mới đổi tên: sandbox queue bỏ qua file ẩn nên không xếp hàng file đang chép dở
    say "\$ scp $f $(target):$inbox/.$name.part && ssh $(target) mv .$name.part $name"
    scp "${SSH_OPTS[@]}" -q "$f" "$(target):$inbox/.$name.part" \
      && ssh "${SSH_OPTS[@]}" "$(target)" "mv -f -- '$inbox/.$name.part' '$inbox/$name'" \
      || { bad "chép $f lỗi"; continue; }
    if [ $move = 1 ]; then mkdir -p "$SAMPLES_DIR/sent"; mv -f "$f" "$SAMPLES_DIR/sent/"; fi
  done
  say "Đã chép ${#files[@]} file vào $inbox$([ $move = 1 ] && echo ", bản trên laptop chuyển vào $SAMPLES_DIR/sent/"). Xếp hàng + chạy: lab.sh run"
}
cmd_pull() {
  need_ssh
  local dst ex=() var
  var="$(remote_path var)"
  dst="$PULL_DIR/$(date +%Y%m%d_%H%M%S)"; mkdir -p "$dst"
  # network.pcap chứa cả lượt máy IoT tải mẫu về qua HTTP (như CIC) → --no-pcap nếu không muốn có bản mẫu trong pcap
  [ "${1:-}" = --no-pcap ] && ex=("--exclude='*.pcap'")
  say "\$ ssh $(target) \"tar -C '$var' -cf - ${ex[*]} features runs logs\" | tar -xf - -C $dst"
  ssh "${SSH_OPTS[@]}" "$(target)" "tar -C '$var' -cf - ${ex[*]} features runs logs" | tar -xf - -C "$dst"
  say "Đã chép về $dst (không có samples/, data/). Muốn lên git: chép phần cần vào outputs/results/sandbox/ rồi commit."
}
# ---------------------------------------------------------------- VM Wazuh/Splunk (máy nhận realtime, headless)
siem_running() {
  case "$MODE" in
    vmware) [ -n "$SIEM_VMX" ] && "$VMRUN" list 2>/dev/null | grep -qF "$SIEM_VMX" ;;
    virtualbox) [ -n "$SIEM_VBOX" ] && "$VBOXM" list runningvms 2>/dev/null | grep -qF "\"$SIEM_VBOX\"" ;;
    *) return 1 ;;
  esac
}
siem_cmd() {
  load_conf; ssh_opts; detect_virt
  local what="${1:-status}"
  case "$what" in
    start)
      if siem_running; then say "VM SIEM đang chạy."
      else case "$MODE" in
        vmware) [ -f "$SIEM_VMX" ] || die "lab.conf: SIEM_VMX_PATH chưa đúng (file .vmx của VM Wazuh/Splunk)"
                say "\$ vmrun -T ws start $SIEM_VMX nogui"; "$VMRUN" -T ws start "$SIEM_VMX" nogui ;;
        virtualbox) [ -n "$SIEM_VBOX" ] || die "lab.conf: SIEM_VBOX_NAME chưa có"
                say "\$ VBoxManage startvm $SIEM_VBOX --type headless"; "$VBOXM" startvm "$SIEM_VBOX" --type headless ;;
        *) warn "Chế độ $MODE: tự bật VM SIEM bằng tay." ;;
      esac; fi ;;
    stop)
      case "$MODE" in
        vmware) say "\$ vmrun -T ws stop $SIEM_VMX soft"; "$VMRUN" -T ws stop "$SIEM_VMX" soft ;;
        virtualbox) say "\$ VBoxManage controlvm $SIEM_VBOX acpipowerbutton"; "$VBOXM" controlvm "$SIEM_VBOX" acpipowerbutton ;;
        *) warn "Chế độ $MODE: tự tắt VM SIEM bằng tay." ;;
      esac ;;
    status)
      if siem_running; then ok "VM SIEM đang chạy"; else info "VM SIEM: không thấy chạy (hoặc chưa khai báo SIEM_VMX_PATH / SIEM_VBOX_NAME)"; fi
      if [ -n "$SIEM_IP" ]; then
        local port
        for port in 514 1514 8088 443 5601 8000; do
          timeout 2 bash -c "exec 3<>/dev/tcp/$SIEM_IP/$port" 2>/dev/null && ok "$SIEM_IP:$port mở (từ laptop)"
        done
      fi
      if ssh_ok; then rsh "sandbox realtime --test" || true; fi ;;
    *) die "Cách dùng: lab.sh siem start|stop|status" ;;
  esac
}

# ---------------------------------------------------------------- chạy tại chỗ (trong Ubuntu) hay qua SSH (laptop)
ETC_CONF=/etc/iot-sandbox.conf
WHERE=""        # here | laptop
detect_where() {
  [ -n "$WHERE" ] && return 0
  if [ -r "$ETC_CONF" ] && [ "$(sed -n 's/^SBX_REPO=//p' "$ETC_CONF" | tr -d '"')" = "$REPO_DIR" ]; then WHERE=here
  else WHERE=laptop; fi
}
# sb <lệnh sandbox...>: trong Ubuntu thì chạy luôn, trên laptop thì qua SSH
sb() {
  detect_where
  if [ "$WHERE" = here ]; then
    if command -v sandbox >/dev/null; then sandbox "$@"; else python3 "$HOST_DIR/cli/sandbox.py" "$@"; fi
  else
    need_ssh
    rsh "sandbox $(printf '%q ' "$@")"
  fi
}
laptop_only() { detect_where; [ "$WHERE" = laptop ] || die "'$1' chỉ dùng trên laptop. Đang ở trong Ubuntu: $2"; }

# ---------------------------------------------------------------- giao diện
HELP=(
  "Máy ảo|doctor|kiểm laptop + máy ảo, mục nào hỏng thì hỏi y/N có sửa (trong Ubuntu: = check)"
  "Máy ảo|start / stop [--force]|bật / tắt Ubuntu (và VM SIEM nếu khai báo) + worker; trong Ubuntu: chỉ worker"
  "Máy ảo|siem start|stop|status|VM Wazuh/Splunk riêng (headless): bật, tắt, kiểm cổng + gửi sự kiện thử"
  "Mẫu|push [file|thư mục]|chép mẫu (.zip có mật khẩu) vào Ubuntu; không kèm gì: mọi file trong SAMPLES_DIR"
  "Mẫu|run [--inetsim] [--realtime] [chip...]|chạy hàng đợi theo đợt từng chip (cô lập; --inetsim: mạng giả)"
  "Mẫu|selftest [--inetsim] [--realtime] [máy...]|chạy 1 chương trình lành tính / chip, kiểm đủ 4 log"
  "Mẫu|queue|xếp mẫu trong inbox vào hàng đợi (run tự gọi)"
  "Mẫu|pull [--no-pcap]|chép kết quả + log về laptop (không chép mẫu)"
  "Theo dõi|status / watch|bảng trạng thái các máy IoT (1 lần / tự làm mới)"
  "Theo dõi|console <chip|máy>|xem console máy IoT (arm: máy đang chạy của chip; arm-2: đúng máy đó)"
  "Theo dõi|tmux|1 ô bảng trạng thái + 4 ô console"
  "Realtime|realtime [chip|máy] [--follow]|đọc strace/sar/pcap lúc mẫu đang chạy, gửi Wazuh/Splunk"
  "Realtime|realtime --test|gửi 1 sự kiện thử tới Wazuh/Splunk (RT_SYSLOG / RT_HEC_URL trong sandbox.conf)"
  "Cài & kiểm|install|cài môi trường (chạy TRONG Ubuntu; máy Linux thật làm sandbox: thêm --here)"
  "Cài & kiểm|check [--boot-test [--all]]|kiểm lại môi trường Ubuntu, hỏi sửa; --boot-test: bật thử máy IoT"
  "Cài & kiểm|net up|down|verify|probe|status [máy...]|mạng riêng mỗi máy IoT + luật cô lập"
)
# pad "chuỗi" độ_rộng: canh lề theo SỐ KÝ TỰ (printf %-Ns của bash đếm byte, chữ có dấu bị lệch)
pad() { local LC_ALL=C.UTF-8 s="$1"; local n=$(($2 - ${#s})); printf '%s%*s' "$s" $((n > 0 ? n : 0)) ""; }
banner() {
  detect_where
  local where
  if [ "$WHERE" = here ]; then where="trong Ubuntu sandbox ($(hostname)), làm tại chỗ"
  elif [ -f "$CONF" ]; then where="laptop → $(conf_get VM_USER)@$(conf_get VM_IP) qua SSH"
  else where="laptop, chưa có lab.conf (lab doctor tạo)"; fi
  printf '%s━━━ IoT sandbox ━━━%s  %s\n' "$C_B" "$C_0" "$where"
}
show_help() {
  banner
  local g="" e grp cmd desc
  for e in "${HELP[@]}"; do
    IFS='|' read -r grp cmd desc <<< "$e"
    # "siem start|stop|status" / "net up|down|..." có dấu | trong tên lệnh: phần mô tả là trường cuối
    desc="${e##*|}"; cmd="${e#*|}"; cmd="${cmd%|*}"
    [ "$grp" = "$g" ] || { printf '\n  %s%s%s\n' "$C_B" "$grp" "$C_0"; g="$grp"; }
    printf '    %s%s%s %s\n' "$C_OK" "$(pad "lab $cmd" 46)" "$C_0" "$desc"
  done
  printf '\n  %sMáy IoT:%s arm, mips, mipsel, x86 (máy 1) hoặc <chip>-k (arm-2...). Cờ chung: -y (tự trả lời có),\n' "$C_DIM" "$C_0"
  printf '  %s--here / --laptop (ép chạy tại chỗ / qua SSH). Windows: powershell -ExecutionPolicy Bypass -File lab.ps1 <lệnh>%s\n' "$C_DIM" "$C_0"
}
MENU=(
  "Máy ảo|doctor|Kiểm & sửa môi trường"
  "Máy ảo|start|Bật Ubuntu (+ VM SIEM) và worker"
  "Máy ảo|stop|Dừng worker, tắt Ubuntu"
  "Mẫu|push|Gửi mẫu (.zip) vào Ubuntu"
  "Mẫu|run|Chạy hàng đợi (cô lập)"
  "Mẫu|run --inetsim|Chạy hàng đợi, mạng giả INetSim"
  "Mẫu|run --realtime|Chạy hàng đợi + realtime → Wazuh/Splunk"
  "Mẫu|selftest|Selftest 4 chip (lành tính)"
  "Mẫu|pull|Lấy kết quả về laptop"
  "Theo dõi|watch|Bảng trạng thái (tự làm mới)"
  "Theo dõi|console|Console 1 máy IoT"
  "Realtime|realtime --follow|Theo dõi realtime mọi máy"
  "Realtime|siem status|VM SIEM: trạng thái + gửi thử"
  "Cài & kiểm|check|Kiểm môi trường Ubuntu"
)
menu() {
  while true; do
    echo; banner
    local items=() e g="" i=1 grp cmd desc x
    for e in "${MENU[@]}"; do
      IFS='|' read -r grp cmd desc <<< "$e"
      if [ "$WHERE" = here ]; then case "$cmd" in push|pull|siem*|doctor) continue ;; esac; fi
      [ "$grp" = "$g" ] || { printf '  %s%s%s\n' "$C_B" "$grp" "$C_0"; g="$grp"; }
      printf '    %s%2d%s  %s %s%s%s\n' "$C_OK" "$i" "$C_0" "$(pad "$desc" 42)" "$C_DIM" "lab $cmd" "$C_0"
      items+=("$cmd"); i=$((i + 1))
    done
    printf '     %s0%s  Thoát   %s(lab help: đủ lệnh)%s\n' "$C_OK" "$C_0" "$C_DIM" "$C_0"
    read -r -p "Chọn: " x || return 0
    [ -z "$x" ] || [ "$x" = 0 ] && return 0
    [[ "$x" =~ ^[0-9]+$ ]] && [ "$x" -le ${#items[@]} ] || continue
    if [ "${items[$((x - 1))]}" = console ]; then
      read -r -p "Máy (arm, mips, mipsel, x86, arm-2...): " x || continue
      main console "$x" || true
    else
      # shellcheck disable=SC2086
      main ${items[$((x - 1))]} || true
    fi
  done
}

main() {
  local c="${1:-menu}"; shift || true
  detect_where
  case "$c" in
    doctor) if [ "$WHERE" = here ]; then bash "$HOST_DIR/setup/sandbox_env.sh" check "$@"; else doctor; fi ;;
    start) if [ "$WHERE" = here ]; then sb start "$@"; else cmd_start; fi ;;
    stop) if [ "$WHERE" = here ]; then sb stop "$@"; else cmd_stop "$@"; fi ;;
    siem) laptop_only siem "VM SIEM do laptop bật/tắt; gửi thử: lab realtime --test"; siem_cmd "$@" ;;
    install)
      [ "$WHERE" = here ] || [ "${FORCE_HERE:-0}" = 1 ] || [ -n "${SSH_CONNECTION:-}" ] || ask_yn \
        "install cài sandbox lên CHÍNH máy này ($(hostname)). Đây là Ubuntu sandbox (không phải laptop)?" n \
        || die "Trên laptop: tạo máy ảo Ubuntu, clone repo trong đó rồi chạy 'bash emu/sandbox/lab.sh install' (README mục 10)."
      bash "$HOST_DIR/setup/sandbox_env.sh" install "$@" ;;
    check)
      if [ "$WHERE" = here ]; then bash "$HOST_DIR/setup/sandbox_env.sh" check "$@"; else sb check "$@"; fi ;;
    status|watch|queue|selftest|tmux|realtime|path|net) sb "$c" "$@" ;;
    run)
      if [ "$WHERE" = here ]; then sb run "$@"; else load_conf; sb run --max-parallel "$MAX_PARALLEL" "$@"; fi ;;
    console)
      local m="${1:-}" re
      re="^($(IFS='|'; echo "${CHIPS[*]}"))(-([1-9]|10))?$"
      [[ "$m" =~ $re ]] || die "Cách dùng: lab console <arm|mips|mipsel|x86>[-k]  (vd arm, arm-2)"
      sb console "$@" ;;
    push) laptop_only push "chép mẫu thẳng vào $(sb path inbox), rồi: lab run"; cmd_push "$@" ;;
    pull) laptop_only pull "kết quả nằm ở $(sb path var)/runs"; cmd_pull "$@" ;;
    menu) menu ;;
    -h|--help|help) show_help ;;
    *) die "Lệnh lạ: $c (lab help)" ;;
  esac
}

args=()
for a in "$@"; do
  case "$a" in
    -y) YES=1 ;;
    --here) WHERE=here; FORCE_HERE=1 ;;
    --laptop) WHERE=laptop ;;
    *) args+=("$a") ;;
  esac
done
main "${args[@]}"
