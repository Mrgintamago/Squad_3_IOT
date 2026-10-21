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
conf_get() { [ -f "$CONF" ] || return 0; sed -n "s/^$1=//p" "$CONF" | tail -1 | tr -d '\r'; }
conf_set() {
  [ -f "$CONF" ] || cp "$HOST_DIR/lab.conf.example" "$CONF"
  if grep -q "^$1=" "$CONF"; then sed -i "s|^$1=.*|$1=$2|" "$CONF"; else echo "$1=$2" >> "$CONF"; fi
}
load_conf() {
  # lab.conf của bản cũ nằm ở host/: chuyển sang chỗ mới
  [ -f "$CONF" ] || [ ! -f "$HOST_DIR/host/lab.conf" ] || { mv "$HOST_DIR/host/lab.conf" "$CONF"; warn "Đã chuyển host/lab.conf → $CONF"; }
  # trong Ubuntu sandbox không cần lab.conf (chỉ laptop dùng): không tạo, dùng giá trị mặc định
  [ -f "$CONF" ] || { detect_where; [ "$WHERE" = here ]; } || { cp "$HOST_DIR/lab.conf.example" "$CONF"; warn "Chưa có lab.conf, đã tạo từ lab.conf.example: $CONF (sửa VM_IP, VM_USER, VMX_PATH)"; }
  VM_IP="$(conf_get VM_IP)"; VM_USER="$(conf_get VM_USER)"; SSH_KEY="$(conf_get SSH_KEY)"
  VIRT="$(conf_get VIRT)"; VMX_PATH="$(conf_get VMX_PATH)"; VBOX_NAME="$(conf_get VBOX_NAME)"
  MAX_PARALLEL="$(conf_get MAX_PARALLEL)"; PULL_DIR="$(conf_get PULL_DIR)"; SAMPLES_DIR="$(conf_get SAMPLES_DIR)"
  SAMPLES_DIR="${SAMPLES_DIR:-$HOME/sandbox_samples}"; case "$SAMPLES_DIR" in "~"*) SAMPLES_DIR="$HOME${SAMPLES_DIR#\~}" ;; esac
  SSH_KEY="${SSH_KEY:-$HOME/.ssh/id_ed25519}"; VIRT="${VIRT:-auto}"; MAX_PARALLEL="${MAX_PARALLEL:-4}"
  PULL_DIR="${PULL_DIR:-sandbox_pull}"; case "$PULL_DIR" in /*) ;; *) PULL_DIR="$HOST_DIR/$PULL_DIR" ;; esac
  LOGVM_VMX="$(conf_get WAZUH_SPLUNK_VMX_PATH)"; LOGVM_VBOX="$(conf_get WAZUH_SPLUNK_VBOX_NAME)"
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
ssh_ok() { ssh -n "${SSH_OPTS[@]}" -o BatchMode=yes "$(target)" true 2>/dev/null; }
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
  if [ -n "$LOGVM_VMX" ] || [ -n "$LOGVM_VBOX" ]; then logvm_start; fi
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
  if logvm_running && ask_yn "Tắt luôn máy Wazuh/Splunk?" n; then logvm_stop; fi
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
# ---------------------------------------------------------------- máy ảo Wazuh / Splunk (headless, lab start tự bật)
logvm_running() {
  case "$MODE" in
    vmware) [ -n "$LOGVM_VMX" ] && "$VMRUN" list 2>/dev/null | grep -qF "$LOGVM_VMX" ;;
    virtualbox) [ -n "$LOGVM_VBOX" ] && "$VBOXM" list runningvms 2>/dev/null | grep -qF "\"$LOGVM_VBOX\"" ;;
    *) return 1 ;;
  esac
}
logvm_start() {
  if logvm_running; then say "Máy Wazuh/Splunk đang chạy."; return 0; fi
  case "$MODE" in
    vmware) [ -f "$LOGVM_VMX" ] || { warn "lab.conf: WAZUH_SPLUNK_VMX_PATH không đúng, bỏ qua máy Wazuh/Splunk"; return 0; }
            say "\$ vmrun -T ws start $LOGVM_VMX nogui"; "$VMRUN" -T ws start "$LOGVM_VMX" nogui ;;
    virtualbox) say "\$ VBoxManage startvm $LOGVM_VBOX --type headless"; "$VBOXM" startvm "$LOGVM_VBOX" --type headless ;;
    *) warn "Chế độ $MODE: tự bật máy Wazuh/Splunk bằng tay." ;;
  esac
}
logvm_stop() {
  logvm_running || return 0
  case "$MODE" in
    vmware) say "\$ vmrun -T ws stop $LOGVM_VMX soft"; "$VMRUN" -T ws stop "$LOGVM_VMX" soft ;;
    virtualbox) say "\$ VBoxManage controlvm $LOGVM_VBOX acpipowerbutton"; "$VBOXM" controlvm "$LOGVM_VBOX" acpipowerbutton ;;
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
sandbox_here() { if command -v sandbox >/dev/null; then sandbox "$@"; else python3 "$HOST_DIR/cli/sandbox.py" "$@"; fi; }
# sb <lệnh sandbox...>: trong Ubuntu thì chạy luôn, trên laptop thì qua SSH (có màn hình: bảng, console, sudo)
sb() {
  detect_where
  if [ "$WHERE" = here ]; then sandbox_here "$@"
  else need_ssh; rsh "sandbox $(printf '%q ' "$@")"; fi
}
# sbq: như sb nhưng không cần màn hình, để đọc kết quả (cài đặt trong Ubuntu)
sbq() {
  detect_where
  if [ "$WHERE" = here ]; then sandbox_here "$@"
  else need_ssh; ssh "${SSH_OPTS[@]}" -o BatchMode=yes "$(target)" "sandbox $(printf '%q ' "$@")" | tr -d '\r'; fi
}
laptop_only() { detect_where; [ "$WHERE" = laptop ] || die "'$1' chỉ dùng trên laptop. Đang ở trong Ubuntu: $2"; }

# ---------------------------------------------------------------- hỏi bằng số
# pad "chuỗi" độ_rộng: canh lề theo SỐ KÝ TỰ (printf %-Ns của bash đếm byte, chữ có dấu bị lệch)
pad() { local LC_ALL=C.UTF-8 s="$1"; local n=$(($2 - ${#s})); printf '%s%*s' "$s" $((n > 0 ? n : 0)) ""; }
title() { printf '\n%s━━━ %s ━━━%s\n' "$C_B" "$1" "$C_0"; }
# choose "câu hỏi" <số mặc định> "lựa chọn 1" "lựa chọn 2" ... → CHOICE (1, 2, ...). -y / không có bàn phím: mặc định
CHOICE=""
choose() {
  local q="$1" def="$2" i=1 o; shift 2
  printf '\n  %s%s%s\n' "$C_B" "$q" "$C_0"
  for o in "$@"; do printf '    %s%d%s  %s\n' "$C_OK" "$i" "$C_0" "$o"; i=$((i + 1)); done
  if [ "$YES" = 1 ] || [ ! -t 0 ]; then CHOICE="$def"; printf '  → %s (mặc định)\n' "$def"; return 0; fi
  while true; do
    read -r -p "  Chọn [$def]: " CHOICE || { CHOICE="$def"; return 0; }
    CHOICE="${CHOICE:-$def}"
    [[ "$CHOICE" =~ ^[0-9]+$ ]] && [ "$CHOICE" -ge 1 ] && [ "$CHOICE" -le $# ] && { _log "CHỌN $q → $CHOICE"; return 0; }
  done
}
# ask "câu hỏi" "mặc định" ["regex hợp lệ"] → ANSWER
ANSWER=""
ask() {
  local q="$1" def="${2:-}" re="${3:-}"
  if [ "$YES" = 1 ] || [ ! -t 0 ]; then ANSWER="$def"; return 0; fi
  while true; do
    read -r -p "  $q${def:+ [$def]}: " ANSWER || { ANSWER="$def"; return 0; }
    ANSWER="${ANSWER:-$def}"
    [ -z "$re" ] || [[ "$ANSWER" =~ $re ]] && return 0
    echo "  Không hợp lệ, gõ lại."
  done
}
RE_HOST='^[A-Za-z0-9.-]+$'
RE_PORT='^[0-9]{1,5}$'

# ---------------------------------------------------------------- cài đặt realtime (lưu trong sandbox.conf của Ubuntu)
rt_load() {
  RT_SYSLOG="" RT_HEC_URL="" RT_HEC_TOKEN="" RT_DIRTY_CENTISECS="" HOSTONLY_IP=""
  local line
  while IFS= read -r line; do
    case "$line" in
      RT_SYSLOG=*|RT_HEC_URL=*|RT_HEC_TOKEN=*|RT_DIRTY_CENTISECS=*|HOSTONLY_IP=*) printf -v "${line%%=*}" '%s' "${line#*=}" ;;
    esac
  done < <(sbq conf get RT_SYSLOG RT_HEC_URL RT_HEC_TOKEN RT_DIRTY_CENTISECS HOSTONLY_IP 2>/dev/null || true)
}
rt_to() {
  if [ -n "$RT_SYSLOG" ]; then echo "Wazuh ${RT_SYSLOG%/*}"
  elif [ -n "$RT_HEC_URL" ]; then local h="${RT_HEC_URL#*://}"; echo "Splunk ${h%%/*}"
  else echo "không gửi đi (chỉ ghi file trong Ubuntu)"; fi
}
rt_speed() { if [ -n "$RT_DIRTY_CENTISECS" ]; then echo "nhanh (trễ 1–6 s, sar lệch dataset)"; else echo "chuẩn (giống dataset, trễ 10–40 s)"; fi; }
ubuntu_ip() { detect_where; if [ "$WHERE" = here ]; then echo "${HOSTONLY_IP%/*}"; else echo "$VM_IP"; fi; }
# IP của laptop (máy chạy VMware) trên mạng Host-only
laptop_hostonly_ip() {
  detect_where
  if [ "$WHERE" = here ]; then [ -z "$HOSTONLY_IP" ] || echo "${HOSTONLY_IP%.*}.1"; return 0; fi
  local i ip
  for i in vmnet1 vboxnet0; do
    ip="$(ip -4 -o addr show dev "$i" 2>/dev/null | awk '{print $4}' | cut -d/ -f1 | head -1)"
    [ -n "$ip" ] && { echo "$ip"; return 0; }
  done
  [ -z "$VM_IP" ] || echo "${VM_IP%.*}.1"
}
# Wazuh/Splunk cài ngay trên laptop: tường lửa laptop phải cho Ubuntu tới cổng đó
laptop_firewall() {   # laptop_firewall <cổng> <tcp|udp>
  local port="$1" proto="$2" uip; uip="$(ubuntu_ip)"
  title "Tường lửa của laptop (Wazuh/Splunk chạy ngay trên laptop)"
  detect_where
  if [ "$WHERE" = here ]; then
    say "  Trên laptop, cho IP Ubuntu ${uip:-<IP Ubuntu>} tới cổng $port/$proto:"
    say "    Windows (PowerShell admin): New-NetFirewallRule -DisplayName 'IoT sandbox realtime' -Direction Inbound -Protocol ${proto^^} -LocalPort $port -RemoteAddress ${uip:-<IP Ubuntu>} -Action Allow"
    say "    Linux (ufw):               sudo ufw allow from ${uip:-<IP Ubuntu>} to any port $port proto $proto"
  elif command -v ufw >/dev/null && sudo -n ufw status 2>/dev/null | grep -q "Status: active"; then
    fix "mở cổng $port/$proto cho Ubuntu sandbox ($uip)" "sudo ufw allow from $uip to any port $port proto $proto" || true
  elif command -v firewall-cmd >/dev/null && firewall-cmd --state >/dev/null 2>&1; then
    fix "mở cổng $port/$proto cho Ubuntu sandbox ($uip)" \
      "sudo firewall-cmd --permanent --add-rich-rule='rule family=ipv4 source address=$uip port port=$port protocol=$proto accept'" \
      "sudo firewall-cmd --reload" || true
  else
    info "  Không thấy ufw / firewalld đang bật: không cần mở gì."
  fi
}
# rt_discover: Ubuntu dò mạng Host-only, cho chọn 1 máy → FOUND_KIND (wazuh|splunk|""), FOUND_IP, FOUND_PORT, FOUND_PROTO
FOUND_KIND="" FOUND_IP="" FOUND_PORT="" FOUND_PROTO=""
rt_discover() {
  say "  Ubuntu đang dò mạng Host-only tìm Wazuh / Splunk (khoảng 5 giây)..."
  local lines=() l opts=() _f ip kind port proto desc
  mapfile -t lines < <(sbq realtime --discover 2>/dev/null | grep '^FOUND|' || true)
  if [ ${#lines[@]} -eq 0 ]; then
    warn "Không thấy máy nào. Máy Wazuh/Splunk đã bật chưa? Card mạng của nó phải là Host-only (VMware: VMnet1) như Ubuntu"
    info "  (Wazuh OVA và Splunk Enterprise import vào VMware thường để NAT: VM Settings → Network Adapter → Custom: VMnet1)."
    return 1
  fi
  for l in "${lines[@]}"; do IFS='|' read -r _f ip kind port proto desc <<< "$l"; opts+=("$ip  $desc"); done
  choose "Thấy ${#lines[@]} máy. Chọn máy nhận:" 1 "${opts[@]}" "Không phải máy nào ở trên (tự gõ)"
  [ "$CHOICE" -le ${#lines[@]} ] || return 1
  IFS='|' read -r _f FOUND_IP FOUND_KIND FOUND_PORT FOUND_PROTO desc <<< "${lines[$((CHOICE - 1))]}"
}

# splunk_auto <host> <cổng HEC> <http|https>: tạo index iot_sandbox + bật HEC + token qua API 8089 (chạy trong Ubuntu).
# Ghim vân tay chứng chỉ 8089 do người dùng xác nhận; mật khẩu admin gõ ẩn, đi qua stdin, không lưu.
splunk_auto() {
  local host="$1" port="$2" scheme="$3" fp pw out extra=()
  fp="$(sbq splunk-setup --host "$host" --fingerprint | sed -n 's/^FINGERPRINT|//p')"
  [ -n "$fp" ] || { warn "Không kết nối được $host:8089 (cổng quản trị Splunk)."; return 1; }
  say "  Vân tay chứng chỉ cổng 8089 của Splunk: $fp"
  say "  So trên máy Splunk: sudo /opt/splunk/bin/splunk cmd openssl x509 -in /opt/splunk/etc/auth/server.pem -noout -fingerprint -sha256"
  ask_yn "  Vân tay khớp?" n || { warn "Chưa xác nhận vân tay: không gửi mật khẩu, chuyển sang làm tay."; return 1; }
  if [ "$YES" = 1 ] || [ ! -t 0 ]; then warn "Cần gõ mật khẩu: chạy lại có bàn phím."; return 1; fi
  read -r -s -p "  Mật khẩu admin Splunk (không hiện, không lưu): " pw; echo
  [ "$scheme" = https ] && extra+=(--https)
  out="$(printf '%s\n' "$pw" | sbq splunk-setup --host "$host" --pin "$fp" --hec-port "$port" "${extra[@]}" || true)"
  pw=""
  printf '%s\n' "$out" | grep -v '^INDEX|' | sed 's/^/  /'
  printf '%s\n' "$out" | grep -q '^INDEX|' || { warn "Tự động chưa xong, chuyển sang làm tay."; return 1; }
}

wiz_realtime() {
  load_conf; ssh_opts; detect_where
  title "Cài đặt realtime"
  rt_load
  say "  Hiện tại: gửi tới $(rt_to) · tốc độ $(rt_speed)"
  local cur=1 old_speed="$RT_DIRTY_CENTISECS" pairs=() kind="" host port proto scheme token ca h lip
  [ -n "$RT_SYSLOG" ] && cur=2; [ -n "$RT_HEC_URL" ] && cur=3
  FOUND_KIND="" FOUND_IP="" FOUND_PORT="" FOUND_PROTO=""
  choose "Bước 1/3 · Gửi sự kiện realtime tới đâu?" "$cur" \
    "Tự tìm máy Wazuh / Splunk đã cài sẵn (Ubuntu dò mạng Host-only)" \
    "Wazuh (tự gõ IP)" "Splunk (tự gõ IP)" "Không gửi (chỉ ghi file live/events.jsonl trong Ubuntu)"
  case "$CHOICE" in
    1) if rt_discover; then kind="$FOUND_KIND"
       else choose "Gửi tới" 1 "Wazuh (tự gõ IP)" "Splunk (tự gõ IP)" "Không gửi"
            case "$CHOICE" in 1) kind=wazuh ;; 2) kind=splunk ;; *) kind="" ;; esac; fi ;;
    2) kind=wazuh ;; 3) kind=splunk ;; *) kind="" ;;
  esac
  case "$kind" in
    "") pairs=(RT_SYSLOG= RT_HEC_URL= RT_HEC_TOKEN=) ;;
    wazuh)
      h="${FOUND_IP:-${RT_SYSLOG%%:*}}"; port="${RT_SYSLOG#*:}"; port="${port%/*}"
      ask "IP máy Wazuh" "$h" "$RE_HOST"; host="$ANSWER"
      ask "Cổng syslog của Wazuh" "${port:-514}" "$RE_PORT"; port="$ANSWER"
      choose "Giao thức" 1 "TCP (khuyên dùng: không mất sự kiện)" "UDP"
      proto=tcp; [ "$CHOICE" = 2 ] && proto=udp
      pairs=("RT_SYSLOG=$host:$port/$proto" RT_HEC_URL= RT_HEC_TOKEN=) ;;
    splunk)
      h="${RT_HEC_URL#*://}"; h="${h%%/*}"; port="${h#*:}"; [ "$port" = "$h" ] && port=""; h="${h%%:*}"
      ask "IP máy Splunk" "${FOUND_IP:-$h}" "$RE_HOST"; host="$ANSWER"
      ask "Cổng HTTP Event Collector" "${port:-${FOUND_PORT:-8088}}" "$RE_PORT"; port="$ANSWER"
      cur=1; { [ "$FOUND_PROTO" = https ] || [ "${RT_HEC_URL%%:*}" = https ]; } && cur=2
      choose "Kết nối" "$cur" "http (đơn giản, mạng Host-only riêng của lab)" "https (cần file chứng chỉ CA của Splunk trong Ubuntu)"
      scheme=http; ca=""
      if [ "$CHOICE" = 2 ]; then
        scheme=https
        ask "Đường dẫn file CA của Splunk TRONG Ubuntu (vd /home/sandbox/splunk_ca.pem)" "" '^/[A-Za-z0-9._/-]+$'; ca="$ANSWER"
      fi
      choose "Cài phía Splunk (index, HEC, token)" 1 \
        "Tự động: script tạo index iot_sandbox, bật HEC, tạo token (cần mật khẩu admin Splunk, không lưu)" \
        "Tự làm trên web Splunk rồi dán token"
      if [ "$CHOICE" = 1 ] && splunk_auto "$host" "$port" "$scheme"; then
        pairs=("RT_HEC_CA=$ca")          # RT_HEC_URL, RT_HEC_TOKEN đã được ghi trong Ubuntu
      else
        if [ -z "$RT_HEC_TOKEN" ]; then
          say "  Trên Splunk Enterprise (web http://$host:8000, đăng nhập admin):"
          say "    1. Settings → Indexes → New Index → Index Name: iot_sandbox → Save"
          say "    2. Settings → Data inputs → HTTP Event Collector → Global Settings: All Tokens = Enabled,"
          say "       cổng $port$([ "$scheme" = http ] && echo ', BỎ chọn Enable SSL (đang chọn http)') → Save"
          say "    3. New Token → Name: iot-sandbox → Next → Index: iot_sandbox → Review → Submit → chép Token Value"
        fi
        ask "Token HEC${RT_HEC_TOKEN:+ (Enter giữ token cũ ${RT_HEC_TOKEN:0:4}…)}" "$RT_HEC_TOKEN" '^[A-Za-z0-9-]+$'; token="$ANSWER"
        pairs=(RT_SYSLOG= "RT_HEC_URL=$scheme://$host:$port/services/collector/event" "RT_HEC_TOKEN=$token" "RT_HEC_CA=$ca")
      fi ;;
  esac
  cur=1; [ -n "$RT_DIRTY_CENTISECS" ] && cur=2
  choose "Bước 2/3 · Tốc độ realtime" "$cur" \
    "Chuẩn: máy IoT giữ nguyên như dataset, trễ khoảng 10–40 giây (dùng khi thu dữ liệu)" \
    "Nhanh: trễ 1–6 giây, nhưng số đo sar (đĩa, bộ nhớ) lệch dataset; log này không dùng để so với dataset"
  local speed=""; [ "$CHOICE" = 2 ] && speed=100
  pairs+=("RT_DIRTY_CENTISECS=$speed")
  sbq conf set "${pairs[@]}" >/dev/null || die "Không lưu được cài đặt trong Ubuntu (giá trị không hợp lệ?)"
  rt_load
  ok "Đã lưu: gửi tới $(rt_to) · tốc độ $(rt_speed)"
  if [ "$old_speed" != "$speed" ]; then
    say "  Tốc độ đổi: worker phải khởi động lại mới áp dụng (máy đang chạy mẫu thì chờ xong)."
    ask_yn "  Khởi động lại worker ngay?" y && { sb stop || true; sb start; }
  fi
  [ -n "$kind" ] || return 0

  title "Bước 3/3 · Nối với $( [ "$kind" = wazuh ] && echo Wazuh || echo Splunk ) (làm 1 lần)"
  lip="$(laptop_hostonly_ip)"
  if [ "$WHERE" = laptop ] && [ "$host" != "$lip" ]; then
    detect_virt
    case "$MODE" in
      vmware) ask "Máy này là máy ảo trên laptop? Gõ file .vmx để lab start tự bật nó (Enter: không)" "$LOGVM_VMX"
              [ -z "$ANSWER" ] || [ -f "$ANSWER" ] || warn "Không thấy file $ANSWER (vẫn lưu)"
              conf_set WAZUH_SPLUNK_VMX_PATH "$ANSWER" ;;
      virtualbox) ask "Máy này là máy ảo VirtualBox? Gõ tên để lab start tự bật nó (Enter: không)" "$LOGVM_VBOX"
                  conf_set WAZUH_SPLUNK_VBOX_NAME "$ANSWER" ;;
    esac
  elif [ "$WHERE" = laptop ]; then
    conf_set WAZUH_SPLUNK_VMX_PATH ""; conf_set WAZUH_SPLUNK_VBOX_NAME ""
  fi
  local uip; uip="$(ubuntu_ip)"
  if [ "$kind" = wazuh ]; then
    say "  Trên máy Wazuh (Wazuh OVA: đăng nhập wazuh-user / wazuh, rồi sudo -i):"
    say "  thêm vào /var/ossec/etc/ossec.conf (trong <ossec_config>), rồi: systemctl restart wazuh-manager"
    say "    <remote>"
    say "      <connection>syslog</connection>"
    say "      <port>$port</port>"
    say "      <protocol>$proto</protocol>"
    say "      <allowed-ips>${uip:-<IP Ubuntu sandbox>}</allowed-ips>"
    say "    </remote>"
    say "  và chép emu/sandbox/realtime/wazuh_local_rules.xml vào cuối /var/ossec/etc/rules/local_rules.xml"
    say "  (để sự kiện thành cảnh báo trên dashboard https://$host, mục Threat Hunting, lọc rule.groups: iot-sandbox)."
  else
    say "  HEC đã bật, token gắn index iot_sandbox. Xem trên Splunk: Search → index=iot_sandbox | stats count by sourcetype"
  fi
  [ "$host" = "$lip" ] && laptop_firewall "$port" "${proto:-tcp}"
  if ask_yn "  Gửi thử 1 sự kiện tới $(rt_to)?" y; then
    sb realtime --test || warn "Chưa gửi được. Kiểm: $(rt_to) có nghe cổng $port không; tường lửa của máy đó; Wazuh: allowed-ips."
  fi
}

# ---------------------------------------------------------------- chạy: hỏi lần lượt
wiz_run() {   # wiz_run [run|selftest]: không ghi thì hỏi
  local what="${1:-}" args=() chips_txt net_txt rt_txt names=(ARM MIPS MIPSEL x86)
  load_conf; ssh_opts; detect_where
  title "Chạy"
  if [ -z "$what" ]; then
    choose "Bước 1/4 · Chạy gì?" 1 "Mẫu trong hàng đợi (đã gửi vào Ubuntu)" "Chạy thử lành tính (busybox của image, để kiểm môi trường)"
    what=run; [ "$CHOICE" = 2 ] && what=selftest
  fi
  if [ "$what" = run ]; then
    choose "Bước 2/4 · Chip nào?" 1 "Cả 4 chip (lần lượt từng chip, như CIC)" "${names[@]}"
  else
    choose "Bước 2/4 · Chip nào?" 1 "Cả 4 chip (cùng lúc)" "${names[@]}"
  fi
  if [ "$CHOICE" = 1 ]; then chips_txt="cả 4 chip"; else args+=("${CHIPS[$((CHOICE - 2))]}"); chips_txt="${names[$((CHOICE - 2))]}"; fi
  choose "Bước 3/4 · Mạng cho máy IoT?" 1 \
    "Cô lập: máy IoT gửi gói ra nhưng không ai trả lời (mặc định)" \
    "Mạng giả INetSim: có trả lời DNS/HTTP/IRC giả (kết quả để riêng, không trộn với cô lập)"
  if [ "$CHOICE" = 2 ]; then args+=(--inetsim); net_txt="mạng giả INetSim"; else net_txt="cô lập"; fi
  rt_load
  choose "Bước 4/4 · Theo dõi realtime?" 1 "Không" "Có: gửi tới $(rt_to), tốc độ $(rt_speed)" "Có, nhưng đổi cài đặt realtime trước"
  case "$CHOICE" in
    1) rt_txt="không" ;;
    3) wiz_realtime; rt_load; args+=(--realtime); rt_txt="có → $(rt_to)" ;;
    *) args+=(--realtime); rt_txt="có → $(rt_to)" ;;
  esac
  printf '\n  %sSẽ chạy:%s %s · %s · %s · realtime %s\n' "$C_B" "$C_0" \
    "$([ "$what" = run ] && echo "mẫu trong hàng đợi" || echo "chạy thử lành tính")" "$chips_txt" "$net_txt" "$rt_txt"
  ask_yn "  Bắt đầu?" y || return 0
  if [ "$what" = run ] && [ "$WHERE" = laptop ]; then sb run --max-parallel "$MAX_PARALLEL" "${args[@]}"
  else sb "$what" "${args[@]}"; fi
}

wiz_console() {
  choose "Máy IoT nào?" 1 "ARM" "MIPS" "MIPSEL" "x86" "Máy khác (gõ tên, vd arm-2)"
  local m
  if [ "$CHOICE" = 5 ]; then ask "Tên máy" "arm-2" '^(arm|mips|mipsel|x86)(-([1-9]|10))?$'; m="$ANSWER"
  else m="${CHIPS[$((CHOICE - 1))]}"; fi
  sb console "$m"
}
wiz_watch() {
  title "Theo dõi"
  choose "Xem gì?" 1 "Bảng trạng thái các máy IoT (tự làm mới)" "Console 1 máy IoT" "Realtime các mẫu đang chạy (strace / pcap)"
  case "$CHOICE" in 1) sb watch ;; 2) wiz_console ;; 3) sb realtime --follow ;; esac
}
wiz_prepare() {
  title "Chuẩn bị"
  choose "Làm gì?" 1 "Kiểm & sửa môi trường (lần đầu, hoặc khi có lỗi)" "Cài đặt realtime: Wazuh / Splunk, tốc độ"
  case "$CHOICE" in 1) main doctor ;; 2) wiz_realtime ;; esac
}

# ---------------------------------------------------------------- menu: cây, đi tuần tự từ trên xuống
banner() {
  detect_where
  local where
  if [ "$WHERE" = here ]; then where="trong Ubuntu sandbox ($(hostname)), làm tại chỗ"
  elif [ -f "$CONF" ]; then where="laptop → $(conf_get VM_USER)@$(conf_get VM_IP) qua SSH"
  else where="laptop, chưa có lab.conf (bước 1 sẽ tạo)"; fi
  printf '%s━━━ IoT sandbox ━━━%s  %s\n' "$C_B" "$C_0" "$where"
}
# số|lệnh|tên|nhánh con (cách nhau bằng ;)|chỉ trên laptop?
MENU=(
  "1|prepare|Chuẩn bị|Kiểm & sửa môi trường;Cài đặt realtime (Wazuh / Splunk, tốc độ)|"
  "2|start|Bật sandbox||"
  "3|push|Gửi mẫu vào Ubuntu||laptop"
  "4|run-any|Chạy|Mẫu trong hàng đợi / chạy thử lành tính;rồi hỏi: chip → mạng → realtime|"
  "5|watch-any|Theo dõi|Bảng trạng thái;Console 1 máy IoT;Realtime|"
  "6|pull|Lấy kết quả về laptop||laptop"
  "7|stop|Tắt sandbox||"
)
show_tree() {
  local e n cmd name subs only i b k
  detect_where
  for e in "${MENU[@]}"; do
    IFS='|' read -r n cmd name subs only <<< "$e"
    if [ "$only" = laptop ] && [ "$WHERE" = here ]; then
      printf '    %s%s  %s (làm trên laptop)%s\n' "$C_DIM" "$n" "$name" "$C_0"; continue
    fi
    [ "$WHERE" = here ] && case "$cmd" in start) name="Bật worker" ;; stop) name="Dừng worker" ;; esac
    printf '    %s%s%s  %s\n' "$C_OK" "$n" "$C_0" "$name"
    if [ -n "$subs" ]; then
      IFS=';' read -r -a b <<< "$subs"
      for ((k = 0; k < ${#b[@]}; k++)); do
        if [ $k -eq $((${#b[@]} - 1)) ]; then i="└─"; else i="├─"; fi
        printf '       %s%s %s%s\n' "$C_DIM" "$i" "${b[$k]}" "$C_0"
      done
    fi
  done
}
menu() {
  while true; do
    echo; banner; show_tree
    printf '    %s0%s  Thoát\n' "$C_OK" "$C_0"
    local x e n cmd name subs only
    read -r -p "Chọn: " x || return 0
    [ -z "$x" ] || [ "$x" = 0 ] && return 0
    for e in "${MENU[@]}"; do
      IFS='|' read -r n cmd name subs only <<< "$e"
      [ "$n" = "$x" ] || continue
      if [ "$only" = laptop ] && [ "$WHERE" = here ]; then warn "$name: làm trên laptop"; break; fi
      case "$cmd" in
        prepare) wiz_prepare || true ;;
        run-any) wiz_run || true ;;
        watch-any) wiz_watch || true ;;
        *) main "$cmd" || true ;;
      esac
      [ -t 0 ] && read -r -p "  (Enter để về menu) " _ || true
    done
  done
}
show_help() {
  banner
  printf '\n  Gõ %slab%s (không kèm gì) để mở menu, đi lần lượt từ 1 tới 7:\n\n' "$C_B" "$C_0"
  show_tree
  printf '\n  %sLệnh tắt (không kèm gì là hỏi như menu):%s lab doctor · lab realtime-setup · lab start · lab push\n' "$C_B" "$C_0"
  printf '  · lab run · lab selftest · lab watch · lab console · lab realtime · lab pull · lab stop\n'
  printf '  %sCài lần đầu (trong Ubuntu): bash emu/sandbox/lab.sh install. Windows: lab.ps1, cùng menu.%s\n' "$C_DIM" "$C_0"
}

main() {
  local c="${1:-menu}"; shift || true
  detect_where
  case "$c" in
    doctor) if [ "$WHERE" = here ]; then bash "$HOST_DIR/setup/sandbox_env.sh" check "$@"; else doctor; fi ;;
    start) if [ "$WHERE" = here ]; then sb start "$@"; else cmd_start; fi ;;
    stop) if [ "$WHERE" = here ]; then sb stop "$@"; else cmd_stop "$@"; fi ;;
    install)
      [ "$WHERE" = here ] || [ "${FORCE_HERE:-0}" = 1 ] || [ -n "${SSH_CONNECTION:-}" ] || ask_yn \
        "install cài sandbox lên CHÍNH máy này ($(hostname)). Đây là Ubuntu sandbox (không phải laptop)?" n \
        || die "Trên laptop: tạo máy ảo Ubuntu, clone repo trong đó rồi chạy 'bash emu/sandbox/lab.sh install' (README mục 10)."
      bash "$HOST_DIR/setup/sandbox_env.sh" install "$@" ;;
    check) if [ "$WHERE" = here ]; then bash "$HOST_DIR/setup/sandbox_env.sh" check "$@"; else sb check "$@"; fi ;;
    run|selftest)
      # không kèm gì: hỏi từng bước. Kèm tham số (script tự động): chuyển thẳng cho sandbox
      if [ $# -eq 0 ]; then wiz_run "$c"
      elif [ "$c" = run ] && [ "$WHERE" = laptop ]; then load_conf; sb run --max-parallel "$MAX_PARALLEL" "$@"
      else sb "$c" "$@"; fi ;;
    console) if [ $# -eq 0 ]; then wiz_console; else
               [[ "$1" =~ ^(arm|mips|mipsel|x86)(-([1-9]|10))?$ ]] || die "Máy không hợp lệ: $1 (vd arm, arm-2)"
               sb console "$@"; fi ;;
    realtime) if [ $# -eq 0 ]; then sb realtime --follow; else sb realtime "$@"; fi ;;
    realtime-setup) wiz_realtime ;;
    realtime-test) sb realtime --test ;;
    status|watch|queue|tmux|path|net|conf) sb "$c" "$@" ;;
    push) laptop_only push "chép mẫu thẳng vào $(sbq path inbox), rồi: lab run"; cmd_push "$@" ;;
    pull) laptop_only pull "kết quả nằm ở $(sbq path var)/runs"; cmd_pull "$@" ;;
    menu) menu ;;
    -h|--help|help) show_help ;;
    *) die "Lệnh lạ: $c (lab help, hoặc gõ lab để mở menu)" ;;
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
