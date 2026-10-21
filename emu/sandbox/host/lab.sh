#!/usr/bin/env bash
# shellcheck disable=SC2015,SC2029
# Điều khiển sandbox (VMware Ubuntu + 4 máy IoT QEMU) từ laptop Linux, qua SSH trên mạng Host-only.
# Bản Windows: lab.ps1, cùng bộ lệnh. Thiết kế: emu/sandbox/README.md mục 6, 7.
#
#   lab.sh                    menu
#   lab.sh doctor             kiểm laptop + máy ảo, mục nào hỏng thì hỏi y/N có sửa không (in lệnh trước khi chạy)
#   lab.sh start | stop       bật / tắt máy Ubuntu (vmrun hoặc VBoxManage) và worker trong đó
#   lab.sh status | watch     bảng trạng thái các máy IoT
#   lab.sh run [--inetsim] [chip...]   chạy hàng đợi mẫu trong Ubuntu (tôn trọng MAX_PARALLEL), theo đợt từng chip;
#                             --inetsim: bật mạng giả lúc chạy mẫu (mặc định cô lập). Cờ khác của `sandbox run` cũng nhận
#   lab.sh console <chip|máy> xem console máy IoT (arm, mips, mipsel, x86: máy đang chạy của chip; arm-2: đúng máy đó)
#   lab.sh push [file|thư mục]  chép mẫu (zip có mật khẩu) vào inbox của Ubuntu (sandbox path inbox). Không kèm gì:
#                             gửi mọi file trong SAMPLES_DIR (lab.conf, mặc định ~/sandbox_samples) rồi chuyển vào sent/
#   lab.sh pull [--no-pcap]   chép kết quả + log về PULL_DIR; KHÔNG chép mẫu (samples/, data/)
#
# Cấu hình: lab.conf cạnh file này (chép từ lab.conf.example). Cờ -y: tự trả lời "có".
set -euo pipefail

HOST_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CONF="$HOST_DIR/lab.conf"
PROFILE="$HOST_DIR/../setup/ram_profile.conf"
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
  [ -f "$CONF" ] || { cp "$HOST_DIR/lab.conf.example" "$CONF"; warn "Chưa có lab.conf, đã tạo từ lab.conf.example: $CONF (sửa VM_IP, VM_USER, VMX_PATH)"; }
  VM_IP="$(conf_get VM_IP)"; VM_USER="$(conf_get VM_USER)"; SSH_KEY="$(conf_get SSH_KEY)"
  VIRT="$(conf_get VIRT)"; VMX_PATH="$(conf_get VMX_PATH)"; VBOX_NAME="$(conf_get VBOX_NAME)"
  MAX_PARALLEL="$(conf_get MAX_PARALLEL)"; PULL_DIR="$(conf_get PULL_DIR)"; SAMPLES_DIR="$(conf_get SAMPLES_DIR)"
  SAMPLES_DIR="${SAMPLES_DIR:-$HOME/sandbox_samples}"; case "$SAMPLES_DIR" in "~"*) SAMPLES_DIR="$HOME${SAMPLES_DIR#\~}" ;; esac
  SSH_KEY="${SSH_KEY:-$HOME/.ssh/id_ed25519}"; VIRT="${VIRT:-auto}"; MAX_PARALLEL="${MAX_PARALLEL:-4}"
  PULL_DIR="${PULL_DIR:-sandbox_pull}"; case "$PULL_DIR" in /*) ;; *) PULL_DIR="$HOST_DIR/$PULL_DIR" ;; esac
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
REPO_DIR="$(cd "$HOST_DIR/../../.." && pwd)"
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
menu() {
  local items=("doctor" "start" "status" "watch" "run" "run --inetsim" "console arm" "console mips" "console mipsel" "console x86" "pull" "stop")
  while true; do
    echo; local i=1 x
    for x in "${items[@]}"; do printf '  %2d) lab %s\n' $i "$x"; i=$((i + 1)); done
    echo "   0) Thoát"
    read -r -p "Chọn: " x || return 0
    [ -z "$x" ] || [ "$x" = 0 ] && return 0
    [[ "$x" =~ ^[0-9]+$ ]] && [ "$x" -le ${#items[@]} ] || continue
    # shellcheck disable=SC2086
    main ${items[$((x - 1))]} || true
  done
}

main() {
  local c="${1:-menu}"; shift || true
  case "$c" in
    doctor) doctor ;;
    start) cmd_start ;;
    stop) cmd_stop "$@" ;;
    status) need_ssh; rsh "sandbox status" ;;
    watch) need_ssh; rsh "sandbox watch" ;;
    run)
      local x; for x in "$@"; do [[ "$x" =~ ^[A-Za-z0-9=_-]+$ ]] || die "Tham số lạ cho run: $x"; done
      need_ssh; rsh "sandbox run --max-parallel $MAX_PARALLEL $*" ;;
    console)
      local m="${1:-}" re
      re="^($(IFS='|'; echo "${CHIPS[*]}"))(-([1-9]|10))?$"
      [[ "$m" =~ $re ]] || die "Cách dùng: lab.sh console <arm|mips|mipsel|x86>[-k]  (vd arm, arm-2)"
      need_ssh; rsh "sandbox console $m" ;;
    push) cmd_push "$@" ;;
    pull) cmd_pull "$@" ;;
    menu) menu ;;
    -h|--help|help) sed -n '2,17p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//' ;;
    *) die "Lệnh lạ: $c (lab.sh help)" ;;
  esac
}

args=()
for a in "$@"; do [ "$a" = -y ] && YES=1 || args+=("$a"); done
main "${args[@]}"
