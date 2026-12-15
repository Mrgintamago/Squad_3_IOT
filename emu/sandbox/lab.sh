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
# QUIET=1 (màn 1 của e2e, e2e chọn "Sửa"): không in mục ĐẠT / tên nhóm, chỉ hiện chỗ hỏng và cách sửa (vẫn ghi lab.log)
QUIET=0
step() { [ $QUIET = 1 ] || printf '\n%s==== %s ====%s\n' "$C_B" "$*" "$C_0"; _log "==== $*"; }
ok()   { [ $QUIET = 1 ] || printf '  %s[ĐẠT]%s %s\n' "$C_OK" "$C_0" "$*"; _log "[ĐẠT] $*"; }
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
  SSH_KEY="${SSH_KEY:-$HOME/.ssh/id_ed25519}"; VIRT="${VIRT:-auto}"; MAX_PARALLEL="${MAX_PARALLEL:-3}"
  PULL_DIR="${PULL_DIR:-sandbox_pull}"; case "$PULL_DIR" in /*) ;; *) PULL_DIR="$HOST_DIR/$PULL_DIR" ;; esac
}
prof() { sed -n "s/^$1=\([^#]*\).*/\1/p" "$PROFILE" | tr -d ' \r'; }

SSH_OPTS=()
ssh_opts() {
  # accept-new: lần đầu tự nhận host key của Ubuntu (mạng Host-only riêng), về sau đổi key thì vẫn báo lỗi như thường.
  # Không có dòng này thì lệnh không tương tác (BatchMode) bị chặn ở câu hỏi "yes/no" và lab start chờ mãi.
  SSH_OPTS=(-o ConnectTimeout=5 -o ServerAliveInterval=15 -o ServerAliveCountMax=40 -o StrictHostKeyChecking=accept-new)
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
  IN_DOCTOR=1
  load_conf; ssh_opts; detect_virt
  say "${C_B}lab doctor${C_0} (lab.conf: $CONF, nhật ký: $LOG)"

  step "CPU, RAM, ổ đĩa của laptop"
  local cores threads mem vcpus=0 vmmem=0 allowed=99
  threads="$(nproc)"
  cores="$(lscpu -p=core,socket 2>/dev/null | grep -v '^#' | sort -u | wc -l)"; [ "$cores" -gt 0 ] || cores=$threads
  mem="$(awk '/^MemTotal:/{print int($2/1024)}' /proc/meminfo)"
  if [ "$cores" -ge "$(prof VCPU_MIN)" ]; then ok "CPU $cores nhân / $threads luồng"
  else warn "CPU chỉ $cores nhân (cần ≥ $(prof VCPU_MIN)): mỗi máy IoT QEMU chiếm gần trọn 1 nhân. Đề nghị chạy ít máy IoT cùng lúc."; fi
  if [ "$mem" -ge "$(prof LAPTOP_RAM_MIN)" ]; then ok "RAM laptop $mem MB"
  else warn "RAM laptop $mem MB (< 16 GB): cấp 8 GB cho máy ảo sẽ làm laptop chậm hoặc dùng swap."; fi
  auto_vm || true
  read -r vcpus vmmem <<< "$(vm_shape)"
  if [ "${vmmem:-0}" -gt 0 ]; then
    say "  Máy ảo Ubuntu ($VMX_PATH$VBOX_NAME): $vmmem MB RAM, $vcpus vCPU"
    # đề xuất theo laptop thật (số luồng, RAM laptop đang tự dùng), không bao giờ thấp hơn mức đang có
    vm_size_pick "$threads" "$mem" "$vcpus" "$vmmem" && read -r vcpus vmmem <<< "$(vm_shape)"
  fi
  local vmtotal=""
  ssh_ok && vmtotal="$(ssh "${SSH_OPTS[@]}" -o BatchMode=yes "$(target)" "awk '/^MemTotal:/{print int(\$2/1024)}' /proc/meminfo; nproc" 2>/dev/null | tr '\n' ' ')"
  local v_mem v_cpu
  read -r v_mem v_cpu <<< "${vmtotal:-}"
  [ -n "${v_cpu:-}" ] && vcpus="$v_cpu"
  [ -n "${v_mem:-}" ] && say "  Ubuntu báo: MemTotal $v_mem MB, $v_cpu vCPU (đo qua SSH)"
  # số máy IoT cùng lúc: tính từ máy thật (MemTotal / nproc đo qua SSH, chưa SSH được thì RAM cấp − ~200 MB)
  local memu="${v_mem:-}"; [ -n "$memu" ] || { [ "${vmmem:-0}" -gt 0 ] && memu=$((vmmem - 200)); }
  if [ -n "${memu:-}" ] && [ "${vcpus:-0}" -gt 0 ]; then
    local fit bc br cpu1 ram1
    read -r fit bc br cpu1 ram1 <<< "$(iot_fit "$vcpus" "$memu")"
    say "  Mỗi máy IoT chạy mẫu tốn ~$cpu1 % 1 vCPU, ~$ram1 MB (QEMU + tshark + worker + bộ đọc realtime + INetSim; đo $(prof CPU_PCT_AT))."
    say "  $vcpus vCPU (chừa $(prof CPU_RESERVE) cho Ubuntu) → $bc máy; $memu MB RAM → $br máy."
    [ "$fit" -lt "$allowed" ] && allowed=$fit
    ok "Đề nghị tối đa $allowed máy IoT cùng lúc (theo đợt từng chip thì mỗi đợt còn bị chặn bởi SLOTS_PER_CHIP)"
  fi
  [ "${vcpus:-0}" -gt 0 ] && [ "$vcpus" -lt "$(prof VCPU_MIN)" ] && warn "Máy ảo chỉ có $vcpus vCPU (cần ≥ $(prof VCPU_MIN)): máy IoT chạy chậm, số đo lệch dataset. Tăng bằng: lab.sh vm"
  if [ "${vmmem:-0}" -gt 0 ]; then
    local used; used=$(host_used_mb "$vmmem")
    [ $((vmmem + used)) -gt "$mem" ] && warn "Máy ảo $vmmem MB + laptop đang tự dùng $used MB > RAM laptop $mem MB: sẽ dùng swap."
  fi
  if [ "$MAX_PARALLEL" -gt "$allowed" ]; then
    bad "lab.conf MAX_PARALLEL=$MAX_PARALLEL lớn hơn mức đề nghị $allowed"
    fix "ghi MAX_PARALLEL=$allowed vào lab.conf (lab run sẽ tôn trọng)" "conf_set MAX_PARALLEL $allowed" && FAILS=$((FAILS - 1))
  elif [ "$MAX_PARALLEL" -lt "$allowed" ]; then
    # máy ảo vừa nâng cấu hình: trước đây chỉ hạ, không bao giờ nâng lại (vd kẹt ở 1 sau khi lên 4 vCPU / 8 GB)
    warn "lab.conf MAX_PARALLEL=$MAX_PARALLEL thấp hơn mức máy chạy được ($allowed)"
    fix "ghi MAX_PARALLEL=$allowed vào lab.conf" "conf_set MAX_PARALLEL $allowed" && MAX_PARALLEL=$allowed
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
    if [ -f "$VMX_PATH" ]; then ok "VMX_PATH: $VMX_PATH"; else auto_vm || true; fi
  fi
  if [ "$MODE" = virtualbox ]; then
    if [ -n "$VBOX_NAME" ] && "$VBOXM" list vms | grep -qF "\"$VBOX_NAME\""; then ok "VirtualBox VM: $VBOX_NAME"
    else auto_vm || true; fi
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
        ip link show vmnet1 >/dev/null 2>&1 || info "    Làm tay: sudo vmware-netcfg → Add Network → vmnet1 → Host-only, bỏ 'Connect a host virtual adapter' KHÔNG chọn; Subnet $(free_subnet).0/24 (chưa trùng mạng nào của máy này). Rồi VM Settings → Network Adapter → Custom: vmnet1."
      fi ;;
    virtualbox)
      if "$VBOXM" list hostonlyifs 2>/dev/null | grep -q '^Name:'; then ok "VirtualBox Host-only: $("$VBOXM" list hostonlyifs | sed -n 's/^Name: *//p' | tr '\n' ' ')"
      else
        bad "VirtualBox chưa có card Host-only"
        local sn; sn="$(free_subnet)"
        fix "tạo card Host-only $sn.1/24 (dải chưa trùng mạng nào của máy này)" "'$VBOXM' hostonlyif create" "'$VBOXM' hostonlyif ipconfig vboxnet0 --ip $sn.1 --netmask 255.255.255.0" && FAILS=$((FAILS - 1))
      fi ;;
  esac
  if [ -n "$VM_IP" ]; then
    local pre="${VM_IP%.*}."
    # VM_IP cũ / mặc định không cùng mạng: dò lại IP thật của Ubuntu trước khi báo
    ip -o -4 addr | awk '{print $4}' | grep -q "^${pre//./\\.}" || ssh_ok || { find_ip || true; pre="${VM_IP%.*}."; }
    ip -o -4 addr | awk '{print $4}' | grep -q "^${pre//./\\.}" && ok "laptop có IP cùng mạng với Ubuntu ($VM_IP)" \
      || warn "laptop không có IP nào cùng mạng ${pre}0/24 với VM_IP=$VM_IP, và không dò được Ubuntu: máy Ubuntu đã bật? card mạng của nó là Host-only?"
  else info "lab.conf chưa có VM_IP: lab tự dò khi Ubuntu bật"; fi

  step "SSH"
  command -v ssh >/dev/null && command -v scp >/dev/null && ok "có ssh/scp" || bad "thiếu ssh/scp: sudo apt install openssh-client"
  if ssh_ok || find_ip; then ok "SSH vào $(target) được (khoá $SSH_KEY)"
  else
    if [ "$MODE" != ssh ] && ! vm_running; then
      bad "Máy Ubuntu chưa bật / chưa tới được"
      [ "$MODE" = vmware ] || [ "$MODE" = virtualbox ] && ask_yn "    Bật máy Ubuntu?" y && { start_vm || true; }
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
        ask_user
        [ "$ANSWER" = "$VM_USER" ] || { conf_set VM_USER "$ANSWER"; VM_USER="$ANSWER"; }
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
    if ! sbx_installed; then install_sandbox || true
    else sbx_check || FAILS=$((FAILS + 1)); fi
  fi

  step "Kết quả"
  if [ $FAILS -le 0 ]; then say "  ${C_OK}lab doctor: đạt${C_0}"; else say "  ${C_BAD}lab doctor: $FAILS mục còn hỏng${C_0} (nhật ký $LOG)"; fi
  [ $FAILS -le 0 ]
}

# ---------------------------------------------------------------- lệnh
# start_fail: lab start không xong. Gọi từ doctor thì quay về doctor (bước SSH ngay sau đó chép khoá) thay vì thoát
start_fail() { if [ -n "${IN_DOCTOR:-}" ]; then warn "$*"; return 1; fi; die "$*"; }
# start_vm: bật máy Ubuntu (nếu tắt) và chờ SSH được. cmd_start: thêm rút card NAT, đồng bộ code, bật worker máy IoT
start_vm() {
  load_conf; ssh_opts; detect_virt
  if ssh_ok || find_ip; then say "Ubuntu đang chạy ($VM_IP)."
  else
    auto_vm || die "Chạy: lab.sh doctor"
    case "$MODE" in
      vmware) vm_running || { say "\$ vmrun -T ws start $VMX_PATH nogui"; "$VMRUN" -T ws start "$VMX_PATH" nogui; } ;;
      virtualbox) vm_running || { say "\$ VBoxManage startvm $VBOX_NAME --type headless"; "$VBOXM" startvm "$VBOX_NAME" --type headless; } ;;
      ssh) say "Chế độ chỉ SSH: hãy bật máy Ubuntu trong VMware Player."; [ -t 0 ] && read -r -p "Bật xong thì Enter... " _ ;;
      none) die "Không có VMware/VirtualBox. Chạy: lab.sh doctor" ;;
    esac
    say "Chờ SSH vào Ubuntu (tối đa 3 phút; IP tự dò nếu khác $VM_IP)..."
    local end=$((SECONDS + 180)) next=$((SECONDS + 20))
    until ssh_ok; do
      [ $SECONDS -lt $end ] || { start_fail "Không SSH được sau 3 phút (card Host-only của Ubuntu có IP chưa?). Chạy: lab.sh doctor"; return 1; }
      if [ $SECONDS -ge $next ]; then
        find_ip && break
        # cổng 22 mở chưa có nghĩa là thiếu khoá (sshd vừa khởi động chưa nhận đăng nhập): chỉ dừng khi bị từ chối khoá rõ ràng
        timeout 1 bash -c "exec 3<>/dev/tcp/$VM_IP/22" 2>/dev/null \
          && ssh "${SSH_OPTS[@]}" -o BatchMode=yes "$(target)" true 2>&1 | grep -q 'Permission denied' \
          && { start_fail "Ubuntu đã bật ở $VM_IP nhưng không nhận khoá SSH của máy này: lab doctor (mục 1) chép khoá, cần mật khẩu Ubuntu 1 lần"; return 1; }
        next=$((SECONDS + 15))
      fi
      sleep 3
    done
  fi
}
cmd_start() {
  start_vm || return 1
  nat_card off
  sync_code
  rsh "sandbox start" || die "sandbox start lỗi (Ubuntu đã cài sandbox chưa? mục 1)"
}
cmd_stop() {
  load_conf; ssh_opts; detect_virt
  if ssh_ok; then rsh "sandbox stop" || { warn "Còn mẫu đang chạy; chưa tắt máy. Thêm --force để huỷ: lab.sh stop --force"; [ "${1:-}" = --force ] || return 1; rsh "sandbox stop --force"; }; fi
  # vm_poweroff chờ máy tắt hẳn rồi báo (trước chỉ gửi lệnh tắt, không báo gì nên trông như kẹt)
  case "$MODE" in
    vmware|virtualbox) if vm_poweroff; then ok "Đã tắt máy Ubuntu. Bật lại: lab.sh (menu mục 2 hoặc 8)"; else warn "Máy Ubuntu chưa tắt"; fi ;;
    *) if ask_yn "Tắt máy Ubuntu (sudo poweroff)?" n; then rsh "sudo poweroff" || true; ok "Đã gửi lệnh tắt máy Ubuntu"; fi ;;
  esac
}
# first_install: Ubuntu chưa có sandbox → git bundle nhánh hiện tại (commit rồi mới sang; phần chưa commit sync_code chép
# sau), clone thành ~/Squad_3_IOC (đã có thì giữ), chạy install. nohup + tee bỏ qua SIGHUP: install đổi IP Host-only
# làm rớt SSH thì vẫn chạy tiếp trong Ubuntu (log /tmp/sbx_install.log), không để dpkg bị ngắt giữa chừng.
first_install() {
  local b br origin busy="pgrep -f '^bash .*sandbox_env[.]sh install'"
  if ssh -n "${SSH_OPTS[@]}" -o BatchMode=yes "$(target)" "$busy >/dev/null"; then
    warn "Lượt cài trước vẫn đang chạy trong Ubuntu: xem tiếp tới khi xong (không cài thêm lượt song song)"
    rsh "tail -n 30 -f --pid=\$($busy | head -1) /tmp/sbx_install.log"; return
  fi
  b="$(mktemp -u)/lab_repo.bundle"; mkdir -p "$(dirname "$b")"
  br="$(git -C "$REPO_DIR" rev-parse --abbrev-ref HEAD)"; origin="$(git -C "$REPO_DIR" remote get-url origin 2>/dev/null || true)"
  say "\$ git bundle create $b $br"; git -C "$REPO_DIR" bundle create "$b" "$br" || return 1
  scp -q "${SSH_OPTS[@]}" "$b" "$(target):/tmp/lab_repo.bundle" || { rm -rf "$(dirname "$b")"; return 1; }
  rm -rf "$(dirname "$b")"
  rsh "[ -d ~/Squad_3_IOC/.git ] || { git clone -q -b $br /tmp/lab_repo.bundle ~/Squad_3_IOC && git -C ~/Squad_3_IOC remote set-url origin '$origin'; }; rm -f /tmp/lab_repo.bundle; set -o pipefail; cd ~/Squad_3_IOC && LAB_NAT=1 nohup bash emu/sandbox/setup/sandbox_env.sh install 2>&1 | (trap '' HUP; exec tee --output-error=warn /tmp/sbx_install.log)"
}
need_ssh() {
  load_conf; ssh_opts
  ssh_ok || { detect_virt; find_ip; } || die "Không SSH được vào Ubuntu. Chạy: lab.sh start hoặc lab.sh doctor"
  sync_code
}
REPO_DIR="$(cd "$HOST_DIR/../.." && pwd)"

# ---------------------------------------------------------------- tự tìm máy Ubuntu, IP, đồng bộ code (không điền tay)
# auto_vm: VMX_PATH / VBOX_NAME trống hoặc sai → tìm máy ảo Ubuntu; 1 máy thì ghi luôn vào
# lab.conf, nhiều máy thì hỏi chọn
auto_vm() {
  local c=() f
  case "$MODE" in
    vmware)
      [ -f "$VMX_PATH" ] && return 0
      while IFS= read -r f; do
        [ -f "$f" ] && grep -qi '^guestOS *= *"ubuntu' "$f" && c+=("$f")
      # inventory.vmls: mọi máy từng mở trong VMware Workstation (vmlistN.config = "đường dẫn .vmx")
      done < <({ "$VMRUN" list 2>/dev/null | grep -i '\.vmx$'
                 sed -n 's/^vmlist[0-9]*\.config *= *"\(.*\.vmx\)"/\1/p' "$HOME/.vmware/inventory.vmls" 2>/dev/null
                 find "$HOME/vmware" "$HOME" -maxdepth 4 -name '*.vmx' 2>/dev/null; } | tr -d '\r' | sort -u)
      [ ${#c[@]} -gt 0 ] || { bad "Không tìm thấy máy ảo Ubuntu nào (.vmx, guestOS ubuntu) trong ~/vmware, ~. Tạo máy theo README mục 10."; return 1; }
      if [ ${#c[@]} -gt 1 ]; then choose "Máy ảo Ubuntu sandbox là máy nào?" 1 "${c[@]}"; f="${c[$((CHOICE - 1))]}"; else f="${c[0]}"; fi
      conf_set VMX_PATH "$f"; VMX_PATH="$f"; ok "Máy Ubuntu: $f (đã ghi vào lab.conf)" ;;
    virtualbox)
      [ -n "$VBOX_NAME" ] && "$VBOXM" list vms | grep -qF "\"$VBOX_NAME\"" && return 0
      while IFS= read -r f; do
        "$VBOXM" showvminfo "$f" --machinereadable 2>/dev/null | grep -qi '^ostype="ubuntu' && c+=("$f")
      done < <("$VBOXM" list vms | cut -d'"' -f2)
      [ ${#c[@]} -gt 0 ] || { bad "VirtualBox không có máy Ubuntu nào. Tạo máy theo README mục 10."; return 1; }
      if [ ${#c[@]} -gt 1 ]; then choose "Máy ảo Ubuntu sandbox là máy nào?" 1 "${c[@]}"; f="${c[$((CHOICE - 1))]}"; else f="${c[0]}"; fi
      conf_set VBOX_NAME "$f"; VBOX_NAME="$f"; ok "Máy Ubuntu: $f (đã ghi vào lab.conf)" ;;
  esac
}
# vmx_set khoá=giá_trị...: sửa / thêm dòng trong .vmx (chỉ khi máy tắt; VMware ghi đè .vmx lúc máy chạy). Bản cũ: .vmx.bak
vmx_set() {
  grep -q '^config\.version *=' "$VMX_PATH" 2>/dev/null \
    || { bad "$VMX_PATH không đọc được / không giống file .vmx (thiếu config.version): không sửa"; return 1; }
  cp -f "$VMX_PATH" "$VMX_PATH.bak" || return 1
  local kv k v cr=""
  grep -q $'\r$' "$VMX_PATH" && cr=$'\r'          # giữ CRLF nếu file đang CRLF (.vmx chép từ Windows)
  for kv in "$@"; do
    k="${kv%%=*}"; v="${kv#*=}"
    # sed -b: không tự đổi CRLF (Git Bash), trên Linux không đổi gì
    if grep -q "^${k//./\\.} *=" "$VMX_PATH"; then sed -b -i "s|^${k//./\\.} *=.*|$k = \"$v\"$cr|" "$VMX_PATH"
    else printf '%s = "%s"%s\n' "$k" "$v" "$cr" >> "$VMX_PATH"; fi
  done
}
# vm_shape → "vCPU RAM_MB" đang cấp cho máy Ubuntu ("0 0" nếu không biết)
vm_shape() {
  case "$MODE" in
    vmware) [ -f "$VMX_PATH" ] && { local c m; c="$(vmx_get numvcpus)"; m="$(vmx_get memsize)"; echo "${c:-1} ${m:-0}"; return; } ;;
    virtualbox) [ -n "$VBOX_NAME" ] && { "$VBOXM" showvminfo "$VBOX_NAME" --machinereadable 2>/dev/null \
                  | awk -F= '$1=="cpus"{c=$2} $1=="memory"{m=$2} END{print c+0, m+0}'; return; } ;;
  esac
  echo "0 0"
}
# vm_poweroff: tắt mềm máy Ubuntu, chờ tối đa 2 phút; chưa tắt thì hỏi tắt cứng
vm_poweroff() {
  vm_running || return 0
  say "  Tắt mềm máy Ubuntu..."
  case "$MODE" in
    vmware) "$VMRUN" -T ws stop "$VMX_PATH" soft >/dev/null 2>&1 || true ;;
    virtualbox) "$VBOXM" controlvm "$VBOX_NAME" acpipowerbutton >/dev/null 2>&1 || true ;;
  esac
  local end=$((SECONDS + 120))
  while vm_running && [ $SECONDS -lt $end ]; do sleep 2; done
  if ! vm_running; then
    # vmrun list hết tên máy nhưng vmware-vmx còn vài giây mới thoát, lúc thoát có thể ghi đè .vmx: chờ đúng máy này
    if [ "$MODE" = vmware ]; then
      end=$((SECONDS + 30))
      while [ $SECONDS -lt $end ] && pgrep -f "vmware-vmx.*$(basename "$VMX_PATH")" >/dev/null 2>&1; do sleep 1; done
    fi
    return 0
  fi
  ask_yn "  Máy ảo chưa tắt sau 2 phút (thiếu VMware Tools / đang bận). Tắt cứng (như rút điện)?" n || return 1
  case "$MODE" in
    vmware) "$VMRUN" -T ws stop "$VMX_PATH" hard >/dev/null 2>&1 || true ;;
    virtualbox) "$VBOXM" controlvm "$VBOX_NAME" poweroff >/dev/null 2>&1 || true ;;
  esac
  sleep 3; ! vm_running
}
# free_subnet: dải 192.168.N (không kèm .0) chưa trùng mạng nào của máy này (dò lúc gọi), để tạo card Host-only mới
free_subnet() {
  local used n; used="$(ip -4 -o addr 2>/dev/null | awk '{split($4, a, "."); print a[1] "." a[2] "." a[3]}')"
  for n in $(seq 56 254); do grep -qx "192.168.$n" <<< "$used" || { echo "192.168.$n"; return 0; }; done
  return 1
}
# iot_fit <vCPU> <MemTotal MB> → "n theo_cpu theo_ram cpu1 ram1": số máy IoT chạy mẫu cùng lúc được, tính từ số đo trong
# setup/ram_profile.conf (CPU và RAM mỗi máy lúc chạy mẫu, gồm bộ đọc realtime), không dùng ngưỡng cố định
# Tính riêng từng chip, chip nặng nhất quyết định: in "n theo_cpu theo_ram cpu1_max ram1_max"
iot_fit() {
  local c="$1" m="$2" ch c1 r1 bc br n=999 mc=999 mr=999 xc=0 xr=0
  for ch in ARM MIPS MIPSEL X86; do
    c1=$(( $(prof CPU_QEMU_PCT_$ch) + $(prof CPU_READER_PCT_$ch) + $(prof CPU_EXTRA_PCT) ))
    r1=$(( $(prof QEMU_RSS_$ch) + $(prof PER_CHIP_EXTRA) + $(prof RT_READER_RSS_$ch) + $(prof INETSIM_RSS) ))
    bc=$(( (c - $(prof CPU_RESERVE)) * 100 / c1 )); [ $bc -ge 1 ] || bc=1
    br=$(( (m - $(prof UBUNTU_BASE)) / r1 )); [ $br -ge 1 ] || br=1
    [ $bc -lt $mc ] && mc=$bc; [ $br -lt $mr ] && mr=$br; [ $c1 -gt $xc ] && xc=$c1; [ $r1 -gt $xr ] && xr=$r1
  done
  n=$(( mc < mr ? mc : mr ))
  echo "$n $mc $mr $xc $xr"
}
# host_used_mb <RAM máy ảo MB>: RAM laptop đang dùng, không tính máy ảo Ubuntu (đo lúc gọi)
host_used_mb() {
  local u; u=$(awk '/^MemTotal:/{t=$2} /^MemAvailable:/{a=$2} END{print int((t-a)/1024)}' /proc/meminfo)
  [ "${1:-0}" -gt 0 ] && vm_running && u=$((u - $1))
  [ $u -ge 0 ] || u=0; echo $u
}
# vm_size_pick <luồng laptop> <RAM laptop MB> <vCPU> <RAM máy ảo MB>: cho chọn cấu hình máy Ubuntu trong sức laptop thật:
# vCPU 4 / 8 (không quá nửa số luồng), RAM giữ / +4 / +8 GB (chừa phần laptop đang tự dùng + HOST_HEADROOM). 0 nếu đã đổi
vm_size_pick() {
  local th="$1" mem="$2" vc="$3" vm="$4" maxc maxm used c m f opts=() vals=() keep
  maxc=$((th / 2)); [ $maxc -ge 1 ] || maxc=1; [ $maxc -ge "$vc" ] || maxc=$vc
  used=$(host_used_mb "$vm"); maxm=$((mem - used - $(prof HOST_HEADROOM)))
  say "  Laptop $th luồng / $mem MB, đang tự dùng $used MB (không tính máy ảo) → máy ảo tối đa $maxc vCPU / $maxm MB"
  for c in $(printf '%s\n' "$vc" 4 8 | sort -nu); do
    [ "$c" -ge "$vc" ] && [ "$c" -le "$maxc" ] || continue
    for m in $(printf '%s\n' "$vm" $((vm + 4096)) $((vm + 8192)) | sort -nu); do
      [ "$m" = "$vm" ] || [ "$m" -le "$maxm" ] || continue
      read -r f _ <<< "$(iot_fit "$c" $((m - 200)))"
      keep=""; [ "$c" = "$vc" ] && [ "$m" = "$vm" ] && keep="  · giữ nguyên"
      opts+=("$c vCPU / $((m / 1024)) GB → chạy được ~$f máy IoT$keep"); vals+=("$c $m")
    done
  done
  [ ${#opts[@]} -gt 1 ] || { ok "máy ảo $vc vCPU / $vm MB đã ở mức laptop cho phép"; return 1; }
  pick "Cấu hình máy ảo Ubuntu (đổi thì tắt máy ảo, sửa, bật lại)" 1 "${opts[@]}"
  [ "$CHOICE" -gt 1 ] || return 1
  if ssh_ok && ssh "${SSH_OPTS[@]}" -o BatchMode=yes "$(target)" "tmux has-session -t sbxrun 2>/dev/null || tmux has-session -t sbxtest 2>/dev/null" 2>/dev/null; then
    warn "Ubuntu đang có lượt chạy trong tmux: không tắt máy ảo. Chờ xong rồi chạy lại: lab.sh vm"; return 1
  fi
  read -r c m <<< "${vals[$((CHOICE - 1))]}"
  upgrade_vm "$c" "$m"
}
# upgrade_vm <vCPU> <RAM MB>: tắt máy nếu đang chạy, đặt cấu hình, rồi bật lại nếu trước đó đang chạy
upgrade_vm() {
  local c="$1" m="$2" was=0
  vm_running && was=1
  if [ $was = 1 ] && ! vm_poweroff; then bad "Chưa tắt được máy Ubuntu: không sửa cấu hình. Tắt tay rồi chạy lại doctor."; return 1; fi
  case "$MODE" in
    vmware) vmx_set "numvcpus=$c" "cpuid.coresPerSocket=$c" "memsize=$m" || { bad "sửa $VMX_PATH lỗi"; return 1; }
            ok "Đã đặt $c vCPU / $m MB trong $VMX_PATH (bản cũ: .vmx.bak)" ;;
    virtualbox) "$VBOXM" modifyvm "$VBOX_NAME" --cpus "$c" --memory "$m" || { bad "VBoxManage modifyvm lỗi"; return 1; }
                ok "Đã đặt $c vCPU / $m MB cho máy VirtualBox $VBOX_NAME" ;;
    *) return 1 ;;
  esac
  if [ $was = 1 ]; then
    say "  Bật lại máy Ubuntu..."
    case "$MODE" in
      vmware) "$VMRUN" -T ws start "$VMX_PATH" nogui ;;
      virtualbox) "$VBOXM" startvm "$VBOX_NAME" --type headless ;;
    esac
    nat_card off                # máy vừa bật lại có card NAT cắm sẵn: rút ngay
  fi
}
# guest_var <tên>: guestinfo.sbx.<tên> mà Ubuntu ghi lúc khởi động (setup/guestinfo.sh); đọc không cần mật khẩu, chỉ
# khi VMware Tools (open-vm-tools) đang chạy trong máy
guest_var() {
  [ "$MODE" = vmware ] && [ -f "$VMX_PATH" ] || return 0
  local v; v="$("$VMRUN" -T ws readVariable "$VMX_PATH" guestVar "sbx.$1" 2>/dev/null | tr -d '\r')" || return 0
  case "$v" in Error*) ;; *) echo "$v" ;; esac
}
# user_candidates: user Ubuntu có thể dùng (mỗi dòng 1 tên): guestinfo (user chủ sandbox trước, rồi mọi user đăng nhập
# được), mục trong ~/.ssh/config của laptop có HostName = VM_IP, rồi VM_USER đang ghi
user_candidates() {
  {
    guest_var user
    guest_var users | tr ',' '\n'
    [ -n "$VM_IP" ] && awk -v ip="$VM_IP" '
      tolower($1) == "host" { if (hn == ip && us != "") print us; hn = ""; us = "" }
      tolower($1) == "hostname" { hn = $2 } tolower($1) == "user" { us = $2 }
      END { if (hn == ip && us != "") print us }' "$HOME/.ssh/config" 2>/dev/null
    echo "$VM_USER"
  } | tr -d '\r' | grep -E '^[a-z_][a-z0-9_-]*$' | awk '!seen[$0]++'
}
# ask_user → ANSWER: nhiều user → chọn bằng ↑/↓ (thêm "Gõ tên khác..."); 1 user → hỏi gõ, mặc định user đó
ask_user() {
  local re='^[a-z_][a-z0-9_-]*$' list=() u def=1 i
  while IFS= read -r u; do list+=("$u"); done < <(user_candidates)
  if [ ${#list[@]} -le 1 ]; then ask "User đăng nhập Ubuntu (Enter: giữ nguyên)" "${list[0]:-sandbox}" "$re"; return; fi
  for i in "${!list[@]}"; do [ "${list[$i]}" = "$VM_USER" ] && def=$((i + 1)); done
  pick "User đăng nhập Ubuntu?" "$def" "${list[@]}" "Gõ tên khác..."
  if [ "$CHOICE" -le ${#list[@]} ]; then ANSWER="${list[$((CHOICE - 1))]}"; else ask "User đăng nhập Ubuntu" "$VM_USER" "$re"; fi
}
# guest_fill: Ubuntu báo user khác VM_USER trong lab.conf → hỏi rồi ghi
guest_fill() {
  local u; u="$(guest_var user)"
  [[ "$u" =~ ^[a-z_][a-z0-9_-]*$ ]] && [ "$u" != "$VM_USER" ] || return 0
  ask_yn "  Ubuntu (guestinfo) báo user đăng nhập là '$u', lab.conf đang ghi '$VM_USER'. Ghi VM_USER=$u?" y \
    && { conf_set VM_USER "$u"; VM_USER="$u"; }
}
# find_ip: VM_IP không SSH được → hỏi VMware/VirtualBox IP của máy, rồi quét mạng Host-only của laptop tìm cổng 22.
# Máy nào SSH được (hoặc chỉ có 1 máy mở cổng 22) thì ghi VM_IP vào lab.conf.
find_ip() {
  local ips=() ip open=() old="$VM_IP"
  guest_fill
  ip="$(guest_var ip)"; [[ "$ip" =~ ^[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+$ ]] && ips+=("$ip")
  case "$MODE" in
    vmware) [ -f "$VMX_PATH" ] && ip="$("$VMRUN" -T ws getGuestIPAddress "$VMX_PATH" 2>/dev/null | tr -d '\r')" \
              && [[ "$ip" =~ ^[0-9.]+$ ]] && ips+=("$ip") ;;
    virtualbox) [ -n "$VBOX_NAME" ] && while read -r ip; do ips+=("$ip"); done < <("$VBOXM" guestproperty enumerate "$VBOX_NAME" 2>/dev/null \
              | grep -E 'Net/[0-9]+/V4/IP' | grep -oE '([0-9]{1,3}\.){3}[0-9]{1,3}' | grep -v '^10\.0\.2\.') ;;
  esac
  # mạng Host-only của laptop (vmnet1, vboxnet*): quét .2-.254 cổng 22 song song, ~1 s
  local net pre i
  for net in $(ip -o -4 addr 2>/dev/null | awk '$2 ~ /^(vmnet|vboxnet)/ {split($4, a, "/"); print a[1]}'); do
    pre="${net%.*}"
    while read -r ip; do [ "$ip" != "$net" ] && ips+=("$ip"); done < <(
      for i in $(seq 2 254); do (timeout 1 bash -c "exec 3<>/dev/tcp/$pre.$i/22" 2>/dev/null && echo "$pre.$i") & done; wait)
  done
  # IP nào đúng là của máy Ubuntu: MAC của máy (vmx / VirtualBox) khớp bảng ARP sau khi quét; card Host-only trước NAT
  local mine=() mac
  while read -r mac; do
    while read -r ip; do mine+=("$ip"); done < <(ip neigh 2>/dev/null | awk -v m="$mac" 'tolower($5) == m {print $1}')
  done < <(vm_macs | sort -k2 | cut -d' ' -f1)
  # máy có card Host-only thì không nhận IP của card NAT (NAT bị ngắt trước khi chạy mẫu). Mới bật máy, card NAT có IP
  # trước card Host-only vài giây: bỏ qua NAT, lần dò sau (cmd_start dò lại mỗi 15 s) sẽ thấy Host-only
  local nat_ips=" "
  if vm_macs | awk '$2 == 0 { f = 1 } END { exit !f }'; then
    while read -r mac; do
      nat_ips+="$(ip neigh 2>/dev/null | awk -v m="$mac" 'tolower($5) == m {printf "%s ", $1}')"
    done < <(vm_macs | awk '$2 == 1 {print $1}')
  fi
  for ip in "${mine[@]}" "${ips[@]}"; do
    [ "$ip" = "$old" ] && continue
    case "$nat_ips" in *" $ip "*) info "  $ip là card NAT của Ubuntu: bỏ qua, chờ card Host-only"; continue ;; esac
    case " ${open[*]} " in *" $ip "*) continue ;; esac
    VM_IP="$ip"
    if ssh_ok; then conf_set VM_IP "$ip"; ok "Tìm thấy Ubuntu ở $ip (đã ghi VM_IP vào lab.conf)"; return 0; fi
    timeout 1 bash -c "exec 3<>/dev/tcp/$ip/22" 2>/dev/null && open+=("$ip")
  done
  VM_IP="$old"
  # chưa chép khoá SSH nên chưa SSH được: nhận IP của chính máy này (theo MAC) đang mở cổng 22, hoặc nếu chỉ 1 máy mở
  # cổng 22 thì nhận luôn; lab doctor sẽ chép khoá
  local pick=""
  for ip in "${mine[@]}"; do case " ${open[*]} " in *" $ip "*) pick="$ip"; break ;; esac; done
  [ -n "$pick" ] || [ ${#open[@]} -ne 1 ] || pick="${open[0]}"
  if [ -n "$pick" ]; then VM_IP="$pick"; conf_set VM_IP "$pick"; ok "Ubuntu ở $pick (cổng 22 mở, chưa SSH được bằng khoá; đã ghi VM_IP vào lab.conf)"; fi
  return 1
}
# vm_macs: "mac nat(0/1) thiết_bị" các card mạng của máy Ubuntu (mac chữ thường, dạng aa:bb:..), card NAT ghi 1;
# thiết bị: ethernetN của .vmx / số nic của VirtualBox (nat_card cắm / rút theo đó)
vm_macs() {
  case "$MODE" in
    vmware) [ -f "$VMX_PATH" ] && awk -F' *= *' '
        { gsub(/"/, "", $2) }
        $1 ~ /^ethernet[0-9]+\.(generatedAddress|address|connectionType|vnet)$/ { split($1, a, "."); v[a[1] "." a[2]] = $2; n[a[1]] = 1 }
        END { for (e in n) { m = v[e ".address"] != "" ? v[e ".address"] : v[e ".generatedAddress"]
              if (m != "") print tolower(m), (v[e ".connectionType"] == "nat" || v[e ".vnet"] == "VMnet8") ? 1 : 0, e } }' "$VMX_PATH" ;;
    virtualbox) [ -n "$VBOX_NAME" ] && "$VBOXM" showvminfo "$VBOX_NAME" --machinereadable 2>/dev/null | awk -F'"' '
        /^nic[0-9]+=/ { split($1, a, "="); sub(/^nic/, "", a[1]); nat[a[1]] = ($2 == "nat") }
        /^macaddress[0-9]+=/ { split($1, a, "="); sub(/^macaddress/, "", a[1]); m[a[1]] = tolower($2) }
        END { for (i in m) { s = m[i]; gsub(/../, "&:", s); print substr(s, 1, 17), nat[i] ? 1 : 0, i } }' ;;
  esac
}
# sync_code: chép code sandbox của laptop (emu/sandbox + hash_list.csv + split_offline.json để tách lượt hash test, cả phần sửa chưa commit của file đã có trong git)
# vào repo trong Ubuntu (SBX_REPO), để Ubuntu luôn chạy đúng bản trên laptop, không phải git pull trong đó. git archive
# giữ quyền chạy file; core.autocrlf=false để file ra LF như trong git (laptop Windows/Git Bash không chèn CRLF).
# 1 lần mỗi lệnh lab.
SYNCED=0
sync_code() {
  [ $SYNCED = 0 ] || return 0; SYNCED=1
  local rrepo rev
  rrepo="$(ssh -n "${SSH_OPTS[@]}" -o BatchMode=yes "$(target)" "sed -n 's/^SBX_REPO=//p' /etc/iot-sandbox.conf" 2>/dev/null | tr -d '\r"')"
  [ -n "$rrepo" ] || { warn "Ubuntu chưa cài sandbox (thiếu SBX_REPO trong /etc/iot-sandbox.conf): bỏ qua đồng bộ code"; return 0; }
  command -v git >/dev/null && git -C "$REPO_DIR" rev-parse --git-dir >/dev/null 2>&1 \
    || { warn "Laptop không có git / repo không phải bản clone: bỏ qua đồng bộ code, Ubuntu chạy code đang có trong đó"; return 0; }
  local new; new="$(git -C "$REPO_DIR" ls-files --others --exclude-standard emu/sandbox | head -5)"
  [ -z "$new" ] || warn "File mới chưa git add nên KHÔNG sang Ubuntu: $(echo "$new" | tr '\n' ' ')"
  rev="$(git -C "$REPO_DIR" stash create 2>/dev/null || true)"
  # GNU tar mặc định đã xoá file cũ rồi mới ghi (inode mới) nên script bash / worker đang chạy dở vẫn đọc bản cũ (thử
  # 2026-10-24: file đang mở thành "(deleted)"). Không --unlink-first: cờ đó xoá cả thư mục đã có → lỗi, mã thoát 2
  git -C "$REPO_DIR" -c core.autocrlf=false archive --format=tar "${rev:-HEAD}" emu/sandbox outputs/results/hash_list.csv \
      outputs/results/offline/split_offline.json \
    | ssh "${SSH_OPTS[@]}" -o BatchMode=yes "$(target)" "tar -xf - -C '$rrepo'" \
    || { warn "Đồng bộ code sang Ubuntu lỗi ($rrepo ghi được không?): Ubuntu có thể đang chạy code cũ"; return 0; }
  # Lặp lại được: giữ commit đã gửi ở refs/sync/<giờ> (stash create không có ref thì git gc xoá), ghi mã vào .sync_rev
  # bên Ubuntu → run.json provenance.code_sync (git checkout <sync> = đúng code đã chạy)
  local head sync; head="$(git -C "$REPO_DIR" rev-parse HEAD)"; sync="$(git -C "$REPO_DIR" rev-parse "${rev:-HEAD}")"
  [ "$sync" = "$head" ] || git -C "$REPO_DIR" update-ref "refs/sync/$(date +%Y%m%d-%H%M%S)" "$sync"
  ssh "${SSH_OPTS[@]}" -o BatchMode=yes "$(target)" "printf 'head=%s\nsync=%s\nat=%s\n' $head $sync $(date +%FT%T) > '$rrepo/.sync_rev'" \
    && info "Đã đồng bộ code sandbox của laptop sang Ubuntu ($rrepo)" \
    || warn "Đồng bộ code xong nhưng ghi .sync_rev lỗi: run.json sẽ thiếu code_sync"
}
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
# lab push [link] [--limit N]: Ubuntu tự lấy hết zip mới trong thư mục Google Drive (rclone) vào inbox, không qua
# laptop. Link: tham số > GDRIVE_FOLDER trong lab.conf > GDRIVE_FOLDER trong .env của repo (download_samples.py dùng).
# Không có link nào thì gửi mẫu trong SAMPLES_DIR của laptop như trước.
cmd_push_drive() {
  local link="" rest=()
  case "${1:-}" in ""|--*) ;; *) link="$1"; shift ;; esac
  rest=("$@")
  detect_where
  if [ "$WHERE" = here ]; then sandbox_here drive ${link:+"$link"} "${rest[@]}"; return; fi
  need_ssh
  nat_card on
  local rc=0; push_drive "$link" "${rest[@]}" || rc=$?
  nat_card off
  return $rc
}
push_drive() {
  local link="$1" rest=("${@:2}")
  [ -n "$link" ] || link="$(conf_get GDRIVE_FOLDER)"
  [ -n "$link" ] || link="$(sed -n 's/^GDRIVE_FOLDER=//p' "$REPO_DIR/.env" 2>/dev/null | tail -1 | tr -d '\r"')"
  if [ -z "$link" ]; then
    info "Chưa có link thư mục Drive (GDRIVE_FOLDER trong lab.conf / .env): gửi mẫu trong $SAMPLES_DIR"
    cmd_push; return
  fi
  ssh -n "${SSH_OPTS[@]}" -o BatchMode=yes "$(target)" "command -v rclone" >/dev/null 2>&1 \
    || fix "Ubuntu chưa có rclone, cài bằng apt" "rsh 'sudo apt-get install -y rclone'" || die "Cần rclone trong Ubuntu."
  if ! ssh -n "${SSH_OPTS[@]}" -o BatchMode=yes "$(target)" "rclone listremotes" 2>/dev/null | tr -d '\r' | grep -qx 'gdrive:'; then
    local cf=""
    command -v rclone >/dev/null && rclone listremotes 2>/dev/null | grep -qx 'gdrive:' && cf="$(rclone config file 2>/dev/null | tail -1)"
    [ -f "$cf" ] || die "Ubuntu chưa có remote gdrive của rclone, laptop cũng chưa có. Trên laptop: rclone config (tạo remote kiểu drive tên gdrive) rồi chạy lại."
    ask_yn "Ubuntu chưa có remote gdrive. Chép mục [gdrive] trong cấu hình rclone của laptop ($cf, có token Google Drive) sang Ubuntu?" y \
      || die "Không có remote gdrive trong Ubuntu."
    # chỉ nối thêm mục [gdrive] (không ghi đè rclone.conf của Ubuntu: có thể có remote khác)
    tr -d '\r' < "$cf" | awk '/^\[/ { on = ($0 == "[gdrive]") } on' \
      | ssh "${SSH_OPTS[@]}" -o BatchMode=yes "$(target)" \
          "mkdir -p ~/.config/rclone && chmod 700 ~/.config/rclone && { echo; cat; } >> ~/.config/rclone/rclone.conf && chmod 600 ~/.config/rclone/rclone.conf" \
      || die "Chép cấu hình rclone lỗi."
    ssh -n "${SSH_OPTS[@]}" -o BatchMode=yes "$(target)" "rclone listremotes" 2>/dev/null | tr -d '\r' | grep -qx 'gdrive:' \
      || die "Đã chép nhưng Ubuntu vẫn không thấy remote gdrive (rclone trong Ubuntu quá cũ? rclone version)"
    ok "Đã chép remote gdrive của rclone sang Ubuntu"
  fi
  rsh "sandbox drive $(printf '%q ' "$link" "${rest[@]}")"
}
cmd_pull() {
  need_ssh
  local dst ex=() var
  var="$(remote_path var)"
  dst="$PULL_DIR/$(date +%Y%m%d_%H%M%S)"; mkdir -p "$dst"
  # network.pcap chứa cả lượt máy IoT tải mẫu về qua HTTP (như CIC) → --no-pcap nếu không muốn có bản mẫu trong pcap
  [ "${1:-}" = --no-pcap ] && ex=("--exclude='*.pcap'")
  # convert trước (log → bảng cửa sổ features/) để 1 lần kéo có đủ bảng của lượt vừa chạy; lỗi thì vẫn kéo log thô
  rsh "sandbox convert --all" || warn "sandbox convert lỗi: vẫn kéo log thô, chạy lại convert sau"
  say "\$ ssh $(target) \"tar -C '$var' -cf - ${ex[*]} features runs logs\" | tar -xf - -C $dst"
  ssh "${SSH_OPTS[@]}" "$(target)" "tar -C '$var' -cf - ${ex[*]} features runs logs" | tar -xf - -C "$dst"
  say "Đã chép về $dst (không có samples/, data/). Muốn lên git: chép phần cần vào outputs/results/sandbox/ rồi commit."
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
# sb_run <lệnh sandbox...>: lệnh dài (run / selftest). Trên laptop chạy trong tmux "sbxrun" của Ubuntu rồi gắn vào xem:
# rớt ssh không giết lệnh (25/10: ssh rớt lúc Ubuntu tải 15 → sandbox run chết theo phiên), gắn lại tới khi xong;
# mã thoát ở ~/.sbx_run.rc
sb_run() {
  detect_where
  [ "$WHERE" = here ] && { sandbox_here "$@"; return; }
  need_ssh
  local q=(ssh -n "${SSH_OPTS[@]}" -o BatchMode=yes "$(target)") s rc
  local has='tmux has-session -t sbxrun 2>/dev/null && echo on || echo off'
  if [ "$("${q[@]}" "$has" 2>/dev/null | tr -d '\r')" = on ]; then
    warn "Ubuntu đang có lượt chạy dở (tmux sbxrun): gắn vào xem tiếp, không chạy lệnh mới"
  else
    "${q[@]}" "rm -f ~/.sbx_run.rc; tmux new-session -d -s sbxrun 'sandbox $(printf '%q ' "$@"); rc=\$?; echo \$rc > ~/.sbx_run.rc; echo; echo [lượt chạy xong, mã \$rc]; sleep 5' \\; set status off \\; set mouse on" \
      || { warn "Không mở được tmux trong Ubuntu"; return 1; }
  fi
  while :; do
    rsh "tmux attach -t sbxrun" || true
    s=$("${q[@]}" "$has" 2>/dev/null | tr -d '\r')
    case "$s" in
      off) break ;;
      on) warn "Rời màn tmux nhưng lượt chạy vẫn tiếp trong Ubuntu: gắn lại" ;;
      *) warn "Mất kết nối Ubuntu, thử lại sau 10 s (lượt chạy vẫn tiếp trong Ubuntu)"; sleep 10 ;;
    esac
  done
  rc=$("${q[@]}" 'cat ~/.sbx_run.rc 2>/dev/null' | tr -d '\r')
  [[ "$rc" =~ ^[0-9]+$ ]] && return "$rc"
  return 1
}
# sbq: như sb nhưng không cần màn hình, để đọc kết quả (cài đặt trong Ubuntu)
sbq() {
  detect_where
  if [ "$WHERE" = here ]; then sandbox_here "$@"
  else need_ssh; ssh "${SSH_OPTS[@]}" -o BatchMode=yes "$(target)" "sandbox $(printf '%q ' "$@")" | tr -d '\r'; fi
}
laptop_only() { detect_where; [ "$WHERE" = laptop ] || die "'$1' chỉ dùng trên laptop. Đang ở trong Ubuntu: $2"; }

# ---------------------------------------------------------------- card NAT, cài, kiểm (dùng chung doctor / e2e)
# nat_card on|off: cắm / rút card NAT của máy Ubuntu lúc máy đang chạy (vmrun connectNamedDevice / VBoxManage
# setlinkstate): cần Internet (cài gói, kéo Drive) thì cắm, xong việc và trước khi bật worker / chạy mẫu thì rút (yêu cầu
# lab: cả máy không ra Internet khi chạy mẫu). Không phải vào VMware làm tay. SSH đi card Host-only nên không rớt.
# Máy tắt / không có card NAT / chế độ chỉ SSH: không làm gì. on: chờ Ubuntu ra được Internet (tối đa 30 s)
nat_card() {
  [ -n "$MODE" ] || detect_virt
  case "$MODE" in vmware|virtualbox) vm_running || return 0 ;; *) return 0 ;; esac
  local mac nat dev n=0 end
  while read -r mac nat dev; do
    [ "$nat" = 1 ] || continue; n=$((n + 1))
    if [ "$MODE" = vmware ]; then "$VMRUN" -T ws "$([ "$1" = on ] && echo connectNamedDevice || echo disconnectNamedDevice)" "$VMX_PATH" "$dev" >/dev/null 2>&1 || true
    else "$VBOXM" controlvm "$VBOX_NAME" "setlinkstate$dev" "$1" >/dev/null 2>&1 || true; fi
  done < <(vm_macs)
  [ $n -gt 0 ] || return 0
  if [ "$1" != on ]; then info "  (đã rút card NAT: Ubuntu không ra Internet)"; return 0; fi
  end=$((SECONDS + 30))
  until ssh -n "${SSH_OPTS[@]}" -o BatchMode=yes "$(target)" "timeout 3 bash -c 'exec 3<>/dev/tcp/1.1.1.1/443'" 2>/dev/null; do
    [ $SECONDS -lt $end ] || { warn "Đã cắm card NAT nhưng Ubuntu chưa ra được Internet sau 30 s (mạng NAT của VMware / Wi-Fi laptop?)"; return 0; }
    sleep 2
  done
  info "  (đã cắm card NAT tạm: Ubuntu ra được Internet)"
}
sbx_installed() { ssh -n "${SSH_OPTS[@]}" -o BatchMode=yes "$(target)" test -f /etc/iot-sandbox.conf 2>/dev/null; }
# sbx_check [tham số]: sandbox check trong Ubuntu (QUIET=1: -q, chỉ in mục hỏng); cắm NAT vì sửa có thể cần apt, LAB_NAT=1
# để không nhắc rút card (lab tự rút ngay sau)
sbx_check() {
  local rc=0 q=""; [ $QUIET = 1 ] && q=" -q"
  nat_card on
  rsh "LAB_NAT=1 sandbox check$q${*:+ $*}" || rc=$?
  nat_card off
  return $rc
}
# install_sandbox: Ubuntu chưa có sandbox → hỏi y/N, first_install (cắm NAT suốt lúc cài), rồi kiểm lại (SSH rớt vì IP
# đổi thì tự dò IP mới). 0 nếu cài xong và kiểm đạt. doctor và e2e (ensure) dùng chung
install_sandbox() {
  bad "Ubuntu chưa cài sandbox (chưa có /etc/iot-sandbox.conf)"
  local rc=0
  nat_card on
  fix "chép repo của laptop sang ~/Squad_3_IOC trong Ubuntu (git bundle: repo private, Ubuntu không clone được) rồi chạy sandbox_env.sh install, hiện tiến trình tại đây (vài phút tới vài chục phút)" first_install || rc=1
  nat_card off
  [ $rc = 0 ] || return 1
  ssh_ok || find_ip || { warn "Mất SSH sau khi cài (sandbox_env.sh đổi sang IP cố định Host-only) và chưa dò lại được: chạy lại mục 1"; return 1; }
  FAILS=$((FAILS - 1))
  sbx_check && return 0
  FAILS=$((FAILS + 1)); return 1
}
# ensure: màn 1 của e2e, chỉ làm đúng chỗ còn thiếu và chỉ in chỗ hỏng (QUIET): bật máy ảo + SSH (không được thì doctor),
# chưa cài sandbox thì install_sandbox, cài rồi thì sandbox check -q. Mọi câu hỏi y/N do người dùng bấm
ensure() {
  QUIET=1
  start_vm || warn "Chưa bật được máy / chưa SSH được"
  if ! ssh_ok; then warn "Chưa SSH được vào Ubuntu: sửa phần SSH"; doctor || true; ssh_ok || die "Vẫn chưa SSH được vào Ubuntu"; fi
  if ! sbx_installed; then install_sandbox || die "Chưa cài xong sandbox"; QUIET=0; return 0; fi
  sync_code
  sbx_check || die "sandbox check còn mục hỏng (xem trên)"
  QUIET=0; ok "máy ảo, SSH, sandbox: sẵn sàng"
}

# ---------------------------------------------------------------- bảng theo dõi bên phải (lab_board.py) trong tmux
# set_board màn [mô tả]: ghi bước đang làm cho lab_board.py (cùng file với lab.ps1: <tmp>/lab_board.txt).
# giới hạn: 1 file chung cho mọi phiên lab trên máy; 2 phiên cùng lúc thì bảng theo phiên đổi bước sau cùng
BOARD_FILE="${TMPDIR:-/tmp}/lab_board.txt"
set_board() { printf '%s\n%s\n' "$1" "${2:-}" > "$BOARD_FILE" 2>/dev/null || true; }
board_of() {
  case "$1" in
    doctor|check|install|prepare) echo prepare ;; push) echo push ;; pull|convert) echo pull ;; start|stop) echo start ;;
    run|selftest) echo plan ;; *) echo run ;;
  esac
}
# split_session lệnh [tham số]: cả phiên lab chạy trong tmux chia đôi: trái = lệnh / menu (bàn phím ở đây), phải =
# lab_board.py. Đang trong tmux thì tách pane tại chỗ (0: chạy tiếp ở đây); ngoài tmux thì mở phiên tmux mới chạy lại
# đúng lệnh này (1: phiên này xong việc khi thoát tmux). Thiếu tmux / python3 rich thì hỏi cài, không cài thì chạy không bảng
split_session() {
  [ -z "${LAB_IN_PANE:-}" ] && [ -t 0 ] && [ -t 1 ] || return 0
  command -v tmux >/dev/null || { fix "cài tmux (màn hình chia đôi: trái các bước, phải bảng theo dõi)" "sudo apt-get install -y tmux" || return 0; }
  python3 -c 'import rich' 2>/dev/null \
    || fix "cài rich cho Python của laptop (bảng theo dõi lab_board.py, cùng bản Ubuntu dùng)" "python3 -m pip install --user rich==13.9.4 || sudo apt-get install -y python3-rich" \
    || return 0
  python3 -c 'import rich' 2>/dev/null || { warn "Cài rich xong vẫn không import được: tạm chạy không có bảng"; return 0; }
  local board="python3 '$HOST_DIR/lab_board.py'"
  export LAB_IN_PANE=1
  # bảng ở TRÊN (-v -b: pane mới nằm trên, 2/3), các bước ở dưới giữ bàn phím
  if [ -n "${TMUX:-}" ]; then tmux split-window -v -b -p 67 "$board" \; select-pane -D; return 0; fi
  local me; me="$(printf '%q ' bash "$HOST_DIR/lab.sh" "$@")"; [ $YES = 1 ] && me+=" -y"
  tmux new-session -s "lab$$" "LAB_IN_PANE=1 $me; read -r -p '(Enter để đóng) ' _" \; split-window -v -b -p 67 "$board" \; select-pane -D
  return 1
}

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
# pick "câu hỏi" <số mặc định> "lựa chọn 1" ...: danh sách chọn bằng ↑/↓ + Enter → CHOICE (1, 2, ...).
# -y / không có bàn phím thật: như choose (gõ số)
pick() {
  local q="$1" def="$2" i n k key first=1; shift 2
  if [ "$YES" = 1 ] || [ ! -t 0 ] || [ ! -t 1 ]; then choose "$q" "$def" "$@"; return; fi
  local opts=("$@"); n=$#; i=$((def - 1)); [ $i -ge 0 ] && [ $i -lt $n ] || i=0
  printf '\n  %s%s%s  %s(↑/↓ hoặc phím số, Enter chọn%s)%s\n' "$C_B" "$q" "$C_0" "$C_DIM" "$([ "${PICK_ESC:-0}" = 1 ] && echo ' · Esc thoát')" "$C_0"
  while true; do
    [ $first = 1 ] || printf '\e[%dA' "$n"; first=0
    for ((k = 0; k < n; k++)); do
      if [ $k = $i ]; then printf '\r\e[2K  %s► %s%s\n' "$C_OK" "${opts[$k]}" "$C_0"; else printf '\r\e[2K    %s\n' "${opts[$k]}"; fi
    done
    IFS= read -rsn1 key || { CHOICE=$((i + 1)); return 0; }
    case "$key" in
      $'\e') IFS= read -rsn2 -t 0.1 key || key=""
             case "$key" in '[A'|'OA') i=$(((i - 1 + n) % n)) ;; '[B'|'OB') i=$(((i + 1) % n)) ;;
               '') [ "${PICK_ESC:-0}" = 1 ] && { CHOICE=0; return 0; } ;; esac ;;
      [1-9]) [ "$key" -le "$n" ] && { CHOICE="$key"; _log "CHỌN $q → ${opts[$((key - 1))]}"; return 0; } ;;
      0|q) [ "${PICK_ESC:-0}" = 1 ] && { CHOICE=0; return 0; } ;;
      '') CHOICE=$((i + 1)); _log "CHỌN $q → ${opts[$i]}"; return 0 ;;
    esac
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
# ---------------------------------------------------------------- chạy: hỏi lần lượt
# ask_plan [run|selftest]: hỏi chạy gì / chip / số mẫu / realtime → PLAN_WHAT (real|selftest), PLAN_ARGS, PLAN_DESC.
# Chỉ chạy mẫu thật (Phần I: thu dữ liệu như dataset) hoặc chạy thử busybox
PLAN_WHAT=""; PLAN_ARGS=(); PLAN_DESC=""
ask_plan() {
  local what="${1:-}" args=() chips_txt net_txt rt_txt kind_txt names=(ARM MIPS MIPSEL x86)
  load_conf; ssh_opts; detect_where
  if [ "$what" != selftest ]; then
    choose "Bước 1/5 · Chạy gì?" 1 "Mẫu thật trong hàng đợi (Phần I: thu dữ liệu như dataset)" \
      "Chạy thử (busybox của image, để kiểm môi trường)"
    case "$CHOICE" in 1) what=real ;; *) what=selftest ;; esac
  fi
  case "$what" in real|run) what=real; kind_txt="mẫu thật" ;; *) kind_txt="chạy thử (busybox)" ;; esac
  if [ "$what" != selftest ]; then
    choose "Bước 2/5 · Chip nào?" 1 "Cả 4 chip (lần lượt từng chip, như CIC)" "${names[@]}"
  else
    choose "Bước 2/5 · Chip nào?" 1 "Cả 4 chip (cùng lúc)" "${names[@]}"
  fi
  if [ "$CHOICE" = 1 ]; then chips_txt="cả 4 chip"; else args+=("${CHIPS[$((CHOICE - 2))]}"); chips_txt="${names[$((CHOICE - 2))]}"; fi
  local lim=0 lim_txt=""
  if [ "$what" != selftest ]; then
    choose "Bước 3/5 · Bao nhiêu mẫu?" 1 "Thử nhanh: 5 mẫu thật mỗi chip" "10 mỗi chip" "20 mỗi chip" "Hết hàng đợi"
    case "$CHOICE" in 1) lim=5 ;; 2) lim=10 ;; 3) lim=20 ;; esac
    [ $lim = 0 ] || { args+=(--limit "$lim"); lim_txt=" · $lim mẫu/chip"; }
  fi
  # Mạng: cùng 3 lựa chọn với dashboard. Chuẩn Phần I (27/10) = im lặng + responder giả Internet trả lời (net/responder.conf:
  # RST / SYN-ACK / ICMP unreachable theo tỉ lệ đo từ dataset, DNS trả đủ); INetSim lệch strace → chỉ để đối chiếu
  choose "Bước 4/5 · Mạng?" 1 "Im lặng + giả Internet trả lời (chuẩn Phần I)" "INetSim (đối chiếu, bản cũ)" "Cô lập (đối chiếu)"
  case "$CHOICE" in 1) args+=(--silent); net_txt="mạng im lặng + responder" ;; 2) args+=(--inetsim); net_txt="mạng giả INetSim" ;; *) net_txt="cô lập" ;; esac
  # Phần I KHÔNG realtime: bộ đọc realtime ăn 40–75 % 1 vCPU mỗi máy, máy IoT chạy chậm, lệch dataset
  choose "Bước 5/5 · Realtime?" 1 "Không (Phần I: như dataset)" "Có, đọc RAM máy IoT từ ngoài (Phần II)"
  case "$CHOICE" in 1) rt_txt="không" ;; *) args+=(--realtime); rt_txt="đọc RAM" ;; esac
  PLAN_WHAT="$what"; PLAN_ARGS=("${args[@]}"); PLAN_DESC="$kind_txt · $chips_txt$lim_txt · $net_txt · realtime $rt_txt"
  printf '\n  %sSẽ chạy:%s %s\n' "$C_B" "$C_0" "$PLAN_DESC"
}
do_run() {
  local run=(run)
  [ "$WHERE" = laptop ] && { nat_card off; run+=(--max-parallel "$MAX_PARALLEL"); }
  if [ "$PLAN_WHAT" = selftest ]; then sb_run selftest "${PLAN_ARGS[@]}"; return; fi
  sb_run "${run[@]}" "${PLAN_ARGS[@]}"
}
wiz_run() {   # wiz_run [run|selftest]: không ghi thì hỏi
  title "Chạy"
  ask_plan "${1:-}"
  ask_yn "  Bắt đầu?" y || return 0
  do_run
}

# ---------------------------------------------------------------- e2e: các màn nối nhau, hỏng màn nào thì hỏi
# Mỗi màn chạy trong subshell: die / lệnh lỗi (set -e) chỉ kết thúc màn đó, không thoát cả lab ("bắt lỗi"). Kế hoạch
# chạy (màn 2) qua file vì subshell không trả biến về được.
PLAN_FILE=""
plan_load() { local pl=(); mapfile -t pl < "$PLAN_FILE"; PLAN_WHAT="${pl[0]:-}"; PLAN_DESC="${pl[1]:-}"; PLAN_ARGS=("${pl[@]:2}"); [ -n "$PLAN_WHAT" ]; }
e2e_plan() {
  : > "$PLAN_FILE"; ask_plan ""
  if [ "$PLAN_WHAT" != selftest ] && [[ "$(sbq conf get SAMPLE_RUN_APPROVED)" != *=yes* ]]; then
    die "Mẫu thật chưa được phép chạy (SAMPLE_RUN_APPROVED khác yes, chỉ đổi khi GVHD đồng ý): chọn Thử lại rồi chọn selftest"
  fi
  printf '%s\n' "$PLAN_WHAT" "$PLAN_DESC" "${PLAN_ARGS[@]}" > "$PLAN_FILE"
}
e2e_push() {
  plan_load || die "chưa chọn bài chạy (màn 2)"
  if [ "$PLAN_WHAT" = selftest ]; then touch "$PLAN_FILE.skip"; info "Chạy thử busybox: không cần gửi mẫu"; return 0; fi
  cmd_push_drive
}
e2e_run() { plan_load || die "chưa chọn bài chạy (màn 2)"; say "  $PLAN_DESC"; do_run || die "lượt chạy có mục hỏng / bị huỷ / chưa được phép (xem dòng trên)"; }
stage_head() {
  local bar="" j; for ((j = 1; j <= $2; j++)); do if [ "$j" -le "$1" ]; then bar+="■"; else bar+="□"; fi; done
  printf '\n  %s╓─ MÀN %s/%s  [%s]%s  %s\n' "$C_B" "$1" "$2" "$bar" "$C_0" "$3"; _log "==== MÀN $1/$2 $3"
}
# start_dashboard: dashboard web 127.0.0.1:8765 (emu/sandbox/dashboard/app.py). Laptop: chạy nền, tự mở trình duyệt.
# Trong Ubuntu (WHERE=here): --local (lệnh tại chỗ), xem từ máy khác bằng ssh -L 8765:127.0.0.1:8765
# dash_ok: có dashboard thật (app.py) + python → e2e giao phần chọn / chạy cho dashboard
dash_ok() { [ -f "$HOST_DIR/dashboard/app.py" ] && { command -v python3 || command -v python; } >/dev/null; }
start_dashboard() {
  detect_where
  local app="$HOST_DIR/dashboard/app.py" py; py="$(command -v python3 || command -v python)"
  [ -f "$app" ] || { info "Dashboard web chưa có: tiếp tục trong terminal"; return 0; }
  [ -n "$py" ] || { warn "Cần python3 để chạy dashboard"; return 0; }
  if [ "$WHERE" = here ]; then
    nohup "$py" "$app" --local --no-browser > "$HOST_DIR/dashboard.log" 2>&1 &
    info "Dashboard (tại chỗ): http://127.0.0.1:8765 · từ máy khác: ssh -L 8765:127.0.0.1:8765 $(id -un)@<IP Ubuntu>"
  else
    nohup "$py" "$app" > "$HOST_DIR/dashboard.log" 2>&1 &
    info "Dashboard: cổng 8765, bận thì cổng kế tiếp; xem dashboard.log (tiến trình $!, nhật ký dashboard.log)"
  fi
}
# cmd_live: kết quả realtime về máy này (Phần II). Ubuntu đẩy NDJSON tới RT_EDGE=127.0.0.1:9900 qua đường hầm ssh -R chạy
# trong vòng lặp (rớt thì 2 s sau tự mở lại; bên gửi giữ hàng đợi 20.000 bản tin); máy này chạy src/realtime/live.py
cmd_live() {
  laptop_only live "kết quả realtime về laptop"
  need_ssh
  local py raw=(); py="$(command -v python3 || command -v python)"; [ -n "$py" ] || die "Cần python3 (src/requirements.txt)"
  # mô hình: mặc định luật không sar (D19, chạy sống 3/11); họ mã độc E9 không có lớp lành tính, chỉ dùng với mẫu mã độc
  if [ "${1:-}" = raw ]; then raw=(--raw); else
    choose "Mô hình chấm?" 1 "Mirai / lành tính, không dùng sar (luật đã chạy sống 3/11, ĐATN mục 3.8.5)" \
      "Họ mã độc E9, 3 nguồn (không có lớp lành tính: chỉ dùng với mẫu mã độc)"
    [ "$CHOICE" = 1 ] && raw=(--task mirai --model-dir "$REPO_DIR/outputs/models/shortcut/bo100_nosar")
  fi
  sbq conf get RT_EDGE | grep -q '=127\.0\.0\.1:9900' || { sbq conf set RT_EDGE=127.0.0.1:9900 >/dev/null; info "Đặt RT_EDGE=127.0.0.1:9900 trong sandbox.conf của Ubuntu"; }
  ( while true; do ssh "${SSH_OPTS[@]}" -o BatchMode=yes -o ExitOnForwardFailure=yes -N -R 9900:127.0.0.1:9900 "$(target)"; sleep 2; done ) &
  local tun=$!
  trap 'kill $tun 2>/dev/null; pkill -P $tun 2>/dev/null' EXIT
  info "Đường hầm realtime: tự nối lại khi rớt (ssh -R 9900)"
  set_board live
  PYTHONIOENCODING=utf-8 "$py" "$REPO_DIR/src/realtime/live.py" --listen 127.0.0.1:9900 "${raw[@]}"
}
cmd_e2e() {
  laptop_only e2e "lab push rồi lab run"
  title "Chạy hết 1 lượt"
  PLAN_FILE="$(mktemp)"; rm -f "$PLAN_FILE.skip"
  local names=("Chuẩn bị: máy ảo, SSH, cài / sửa sandbox" "Chọn bài chạy" "Gửi mẫu vào Ubuntu (Google Drive)" "Bật worker máy IoT" "Chạy" "Lấy kết quả về laptop")
  local boards=(prepare plan push start run pull) fns=(ensure e2e_plan e2e_push cmd_start e2e_run cmd_pull) dash=0
  if dash_ok; then
    # Terminal cài / kiểm / gửi mẫu / bật worker; chọn chạy, chạy, theo dõi ở dashboard (27/10)
    dash=1
    names=("Chuẩn bị: máy ảo, SSH, cài / sửa sandbox" "Gửi mẫu vào Ubuntu (Google Drive)" "Bật worker máy IoT" "Mở dashboard: chọn chạy, chạy, theo dõi ở đó")
    boards=(prepare push start home) fns=(ensure cmd_push_drive cmd_start start_dashboard)
  fi
  local n=${#names[@]} k rc res tries t0 rows=() row name
  for ((k = 0; k < n; k++)); do
    name="${names[$k]}"; tries=0; t0=$SECONDS
    while true; do
      stage_head $((k + 1)) "$n" "$name"
      set_board "${boards[$k]}" "$([ "${boards[$k]}" = run ] && sed -n 2p "$PLAN_FILE")"
      tries=$((tries + 1))
      set +e; ( set -e; "${fns[$k]}" ); rc=$?; set -e
      if [ $rc = 0 ]; then res="ĐẠT"; [ -f "$PLAN_FILE.skip" ] && { res="BỎ"; rm -f "$PLAN_FILE.skip"; }; break; fi
      # -y: thử sửa 1 lần rồi dừng (không lặp vô hạn khi không có người)
      pick "Màn $((k + 1)) hỏng. Làm gì?" "$([ $tries -ge 2 ] && echo 4 || echo 2)" "Thử lại" "Sửa (chỉ hiện chỗ hỏng) rồi thử lại" "Bỏ qua, sang màn sau" "Dừng lượt chạy"
      case "$CHOICE" in
        2) set_board prepare; set +e; ( QUIET=1; doctor ); set -e ;;
        3) res="HỎNG"; break ;;
        4) res="HỎNG"; k=$n; break ;;
      esac
    done
    rows+=("$res|$((SECONDS - t0))|$name")
  done
  rm -f "$PLAN_FILE" "$PLAN_FILE.skip"
  printf '\n  %s╔══ KẾT QUẢ LƯỢT CHẠY ══%s\n' "$C_B" "$C_0"
  for row in "${rows[@]}"; do
    IFS='|' read -r res t0 name <<< "$row"
    case "$res" in ĐẠT) c="$C_OK" ;; HỎNG) c="$C_BAD" ;; *) c="$C_DIM" ;; esac
    printf '  ║ %s%s%s %s %s s\n' "$c" "$(pad "[$res]" 7)" "$C_0" "$(pad "$name" 46)" "$t0"; _log "KẾT QUẢ [$res] $name $t0 s"
  done
  if [ $dash = 1 ]; then info "Chọn chạy trên dashboard (trình duyệt tự mở; cổng 8765, bận thì cổng kế tiếp, tab Chạy mẫu). Xong thì kéo kết quả: lab.sh pull"; return 0; fi
  if ask_yn "Tắt sandbox?" n; then cmd_stop; fi
  set_board home
  info "Xong lượt. Kết quả ở PULL_DIR; chạy tiếp: lab.sh (menu) hoặc lab.sh e2e"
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
  choose "Xem gì?" 1 "Bảng trạng thái các máy IoT (tự làm mới)" "Console 1 máy IoT" "Realtime các mẫu đang chạy (strace / pcap)" \
    "Kết quả realtime về máy này: máy biên chấm từng mẫu, báo động ngay khi có (mở TRƯỚC khi chạy mẫu)" \
    "Dữ liệu realtime đổ về máy này, chưa chấm (xem luồng strace / sar / pcap tới tay)"
  case "$CHOICE" in 1) sb watch ;; 2) wiz_console ;; 3) sb realtime --follow ;; 4) cmd_live ;; 5) cmd_live raw ;; esac
}
wiz_prepare() {
  title "Chuẩn bị"
  main doctor
}

# ---------------------------------------------------------------- menu: cây, đi tuần tự từ trên xuống
banner() {
  detect_where
  local where
  if [ "$WHERE" = here ]; then where="trong Ubuntu sandbox ($(hostname)), làm tại chỗ"
  elif [ -f "$CONF" ]; then where="laptop → $(conf_get VM_USER)@$(conf_get VM_IP) qua SSH"
  else where="laptop, chưa có lab.conf (bước 1 sẽ tạo)"; fi
  printf '  %s██▓ IoT %sSANDBOX LAB%s   %s%s%s\n' "$C_B" "$C_OK" "$C_0" "$C_DIM" "$where" "$C_0"
}
# hud: đèn máy ảo / SSH / sandbox đã cài → HUD_DEF = mục menu nên chọn tiếp (con trỏ đứng sẵn ở đó)
HUD_DEF=1
hud() {
  load_conf; ssh_opts; detect_virt
  local vm=0 sh=0 inst=0
  if [ "$MODE" != none ] && vm_running; then vm=1; ssh_ok && sh=1; fi
  [ $sh = 1 ] && sbx_installed && inst=1
  local d; for d in "$vm|Máy ảo" "$sh|SSH $(target)" "$inst|Sandbox"; do
    if [ "${d%%|*}" = 1 ]; then printf '  %s●%s %s' "$C_OK" "$C_0" "${d#*|}"; else printf '  %s○%s %s' "$C_BAD" "$C_0" "${d#*|}"; fi
  done
  printf '   %ssong song ≤ %s%s\n' "$C_DIM" "$MAX_PARALLEL" "$C_0"
  if [ $inst = 1 ]; then HUD_DEF=8; printf '  %s» sẵn sàng: chọn 8 chạy hết 1 lượt, hoặc đi từng bước 2 → 7%s\n' "$C_WARN" "$C_0"
  else HUD_DEF=1; printf '  %s» chưa sẵn sàng: chọn 1 (tự bật máy, SSH, cài) hoặc 8 (làm luôn cả lượt)%s\n' "$C_WARN" "$C_0"; fi
}
# số|lệnh|tên|nhánh con (cách nhau bằng ;)|chỉ trên laptop?
MENU=(
  "1|prepare|Chuẩn bị (kiểm & sửa môi trường)||"
  "2|start|Bật sandbox||"
  "3|push|Gửi mẫu vào Ubuntu (lấy hết từ thư mục Google Drive)||"
  "4|run-any|Chạy|Mẫu thật / chạy thử;rồi hỏi: chip → mạng → realtime|"
  "5|watch-any|Theo dõi|Bảng trạng thái;Console 1 máy IoT;Realtime|"
  "6|pull|Lấy kết quả về laptop||laptop"
  "7|stop|Tắt sandbox||"
  "8|e2e|Chạy hết 1 lượt|cài / kiểm → gửi mẫu → bật worker, rồi mở dashboard để chọn chạy (không có dashboard: chọn + chạy + kéo về ở đây)|laptop"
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
  local e n cmd name subs only opts
  while true; do
    [ -t 1 ] && clear
    set_board home; banner
    if [ "$WHERE" = laptop ]; then hud; else HUD_DEF=1; fi
    opts=()
    for e in "${MENU[@]}"; do IFS='|' read -r n cmd name subs only <<< "$e"; opts+=("$n  $name${subs:+  ${C_DIM}(${subs//;/ · })${C_0}}"); done
    PICK_ESC=1 pick "Chọn màn" "$HUD_DEF" "${opts[@]}"
    [ "$CHOICE" = 0 ] && return 0
    IFS='|' read -r n cmd name subs only <<< "${MENU[$((CHOICE - 1))]}"
    echo
    if [ "$only" = laptop ] && [ "$WHERE" = here ]; then warn "$name: làm trên laptop"
    else
      case "$cmd" in
        prepare) set_board prepare; wiz_prepare || true ;;
        run-any) set_board plan; wiz_run || true ;;
        watch-any) set_board run; wiz_watch || true ;;
        *) main "$cmd" || true ;;
      esac
    fi
    [ -t 0 ] && read -r -p "  (Enter để về menu) " _ || true
  done
}
show_help() {
  banner
  printf '\n  Gõ %slab%s (không kèm gì) để mở menu, đi lần lượt từ 1 tới 7, hoặc 8 để chạy hết 1 lượt:\n\n' "$C_B" "$C_0"
  show_tree
  printf '\n  %sLệnh tắt (không kèm gì là hỏi như menu):%s lab e2e · lab doctor · lab vm · lab dashboard · lab live · lab start · lab push\n' "$C_B" "$C_0"
  printf '  · lab push [link] [--limit N]: Ubuntu tự lấy hết zip mới trong thư mục Google Drive (GDRIVE_FOLDER)\n'
  printf '  · lab push <file|thư mục>: chép mẫu trên laptop sang\n'
  printf '  · lab run · lab selftest · lab watch · lab console · lab realtime · lab convert · lab pull · lab stop\n'
  printf '  %sCài lần đầu: lab doctor (mục 1) trên laptop tự chép repo và cài. Windows: lab.ps1, cùng menu.%s\n' "$C_DIM" "$C_0"
}

main() {
  local c="${1:-menu}"; shift || true
  detect_where
  # laptop: lệnh có chạy bước → tmux chia đôi, phải là bảng theo dõi (lab_board.py)
  if [ "$WHERE" = laptop ] && [[ " menu e2e doctor start push run selftest pull stop convert check " == *" $c "* ]]; then
    split_session "$c" "$@" || return 0
  fi
  [[ " board help -h --help menu " == *" $c "* ]] || set_board "$(board_of "$c")"
  case "$c" in
    doctor) if [ "$WHERE" = here ]; then bash "$HOST_DIR/setup/sandbox_env.sh" check "$@"; else doctor; fi ;;
    vm) laptop_only vm "đổi vCPU / RAM máy ảo làm trên máy chủ (laptop)"; load_conf; detect_virt; auto_vm || true
        read -r _vc _vm <<< "$(vm_shape)"; [ "${_vm:-0}" -gt 0 ] || die "Không đọc được cấu hình máy ảo (VMX_PATH / VBOX_NAME trong lab.conf): lab.sh doctor"
        say "  Máy ảo Ubuntu đang $_vc vCPU / $_vm MB"
        vm_size_pick "$(nproc)" "$(awk '/^MemTotal:/{print int($2/1024)}' /proc/meminfo)" "$_vc" "$_vm" || true ;;
    hyperv-restore) say "hyperv-restore chỉ có trên Windows (Hyper-V/VBS): .\lab.ps1 hyperv-restore" ;;
    start) if [ "$WHERE" = here ]; then sb start "$@"; else cmd_start; fi ;;
    stop) if [ "$WHERE" = here ]; then sb stop "$@"; else cmd_stop "$@"; fi ;;
    install)
      [ "$WHERE" = here ] || [ "${FORCE_HERE:-0}" = 1 ] || [ -n "${SSH_CONNECTION:-}" ] || ask_yn \
        "install cài sandbox lên CHÍNH máy này ($(hostname)). Đây là Ubuntu sandbox (không phải laptop)?" n \
        || die "Trên laptop: lab doctor (mục 1) tự chép repo sang Ubuntu và cài (README mục 10)."
      bash "$HOST_DIR/setup/sandbox_env.sh" install "$@" ;;
    check) if [ "$WHERE" = here ]; then bash "$HOST_DIR/setup/sandbox_env.sh" check "$@"; else need_ssh; sbx_check "$@"; fi ;;
    board) python3 "$HOST_DIR/lab_board.py" ;;
    run|selftest)
      # không kèm gì: hỏi từng bước. Kèm tham số (script tự động): chuyển thẳng cho sandbox
      if [ $# -eq 0 ]; then wiz_run "$c"
      elif [ "$c" = run ] && [ "$WHERE" = laptop ]; then load_conf; sb_run run --max-parallel "$MAX_PARALLEL" "$@"
      else sb "$c" "$@"; fi ;;
    console) if [ $# -eq 0 ]; then wiz_console; else
               [[ "$1" =~ ^(arm|mips|mipsel|x86)(-([1-9]|10))?$ ]] || die "Máy không hợp lệ: $1 (vd arm, arm-2)"
               sb console "$@"; fi ;;
    realtime) if [ $# -eq 0 ]; then sb realtime --follow; else sb realtime "$@"; fi ;;
    status|watch|queue|tmux|path|net|conf|convert) sb "$c" "$@" ;;
    # mặc định lấy từ Drive; kèm file/thư mục có thật trên laptop thì chép thứ đó như cũ
    push) [ "${1:-}" = --drive ] && shift
          if [ -n "${1:-}" ] && [ -e "$1" ]; then laptop_only push "chép mẫu thẳng vào $(sbq path inbox), rồi: lab run"; cmd_push "$@"
          else cmd_push_drive "$@"; fi ;;
    e2e) cmd_e2e ;;
    dashboard) start_dashboard ;;
    live) cmd_live "$@" ;;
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
