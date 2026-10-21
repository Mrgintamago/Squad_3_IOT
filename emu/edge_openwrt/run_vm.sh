#!/usr/bin/env bash
# Bật 1 máy ảo CIC trên bản sao ổ đĩa trong emu/edge_openwrt/run/<ARCH>/. Cần chạy emu/edge_openwrt/setup_env.sh trước.
# Hướng dẫn đầy đủ: emu/edge_openwrt/setup_summary.md.
#
# Dùng:  bash emu/edge_openwrt/run_vm.sh <ARM|MIPS|MIPSEL|x86> prepare-edge   bản sao ổ đĩa mới làm thiết bị biên (máy ảo
#                                                                phải tắt): gói Python, luật firewall, tự cài
#                                                                Python và tự chạy /root/edge/detector.py khi bật
#        bash emu/edge_openwrt/run_vm.sh <ARCH> up                            bật máy ảo chạy nền, chờ SSH sẵn sàng; console
#                                                                ghi vào emu/edge_openwrt/run/<ARCH>/console.log
#        bash emu/edge_openwrt/run_vm.sh <ARCH> push <file|thư mục>...        chép vào /root/edge/ của máy ảo đang chạy
#        bash emu/edge_openwrt/run_vm.sh <ARCH> restart                       chạy lại /root/edge/detector.py
#        bash emu/edge_openwrt/run_vm.sh <ARCH> ssh [lệnh]                    vào máy ảo, hoặc chạy 1 lệnh trong máy ảo
#        bash emu/edge_openwrt/run_vm.sh <ARCH> down                          tắt máy ảo (poweroff), chờ QEMU thoát
#        bash emu/edge_openwrt/run_vm.sh <ARCH> qemu [--print]                bật máy ảo, console trong terminal này
#        bash emu/edge_openwrt/run_vm.sh <ARCH> prepare                       bản sao ổ đĩa nguyên trạng image CIC, không bật
#                                                                máy: thu dữ liệu giống CIC (tuỳ chọn)
#        bash emu/edge_openwrt/run_vm.sh <ARCH> tap  [--print]                bật máy ảo, mạng tap0 + NAT như CIC (tạo tap0
#                                                                trước): thu dữ liệu giống CIC (tuỳ chọn)
# up/qemu dùng mạng có sẵn của QEMU (không cần sudo): cổng 9000 (detector) và 2222 (SSH) trên 127.0.0.1 của
# laptop chuyển vào máy ảo, nên mỗi lúc chỉ bật được 1 máy ảo. up/qemu/tap dùng bản sao đang có, chưa có thì tạo.
# --print chỉ in lệnh QEMU, không chạy. Thoát máy ảo bị treo: Ctrl+A rồi X (qemu/tap), hoặc down.
set -euo pipefail

EMU_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
VM_DIR="$EMU_DIR/vm"
RUN_DIR="$EMU_DIR/run"
PKG_DIR="$EMU_DIR/pkgs"
DETECTOR_PORT=9000   # cổng detector.py trong máy ảo (docs/200lab/system-design/spec.md)
SSH_PORT=2222        # cổng SSH của máy ảo trên laptop (chỉ 127.0.0.1)
# Máy ảo không có mật khẩu root, cổng chỉ mở trên 127.0.0.1. Dropbear của OpenWrt 18.06 chỉ có khoá ssh-rsa,
# OpenSSH mới tắt mặc định nên phải bật lại. Khoá máy ảo đổi sau mỗi prepare-edge nên không lưu known_hosts.
SSH_OPTS=(-p "$SSH_PORT" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR
          -o BatchMode=yes -o ConnectTimeout=10 -o HostKeyAlgorithms=+ssh-rsa)

die() { printf '[LỖI] %s\n' "$*" >&2; exit 1; }
usage() { sed -n '5,21p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 1; }

ARCH="${1:-}"; MODE="${2:-}"
case "$ARCH" in ARM|MIPS|MIPSEL|x86) ;; *) usage ;; esac
case "$MODE" in prepare|prepare-edge|up|push|restart|ssh|down|tap|qemu) ;; *) usage ;; esac
shift 2
PRINT=""
if [ "$MODE" = "qemu" ] || [ "$MODE" = "tap" ]; then
  PRINT="${1:-}"
  case "$PRINT" in ""|--print) ;; *) usage ;; esac
fi

img="$VM_DIR/$ARCH/image"
run="$RUN_DIR/$ARCH"
root="$run/root.ext4"
pidfile="$run/qemu.pid"
[ -f "$img/root.ext4" ] || die "Chưa cài máy ảo $ARCH. Cài thêm: bash emu/edge_openwrt/setup_env.sh --archs $ARCH"

vm_running() { [ -f "$pidfile" ] && kill -0 "$(cat "$pidfile")" 2>/dev/null; }
vm_ssh() { ssh "${SSH_OPTS[@]}" root@127.0.0.1 "$@"; }
need_up() {
  command -v ssh >/dev/null || die "Chưa có lệnh ssh. Cài: sudo apt-get install -y openssh-client"
  vm_ssh true </dev/null 2>/dev/null || die "Không SSH được vào máy ảo. Bật bằng: bash emu/edge_openwrt/run_vm.sh $ARCH up"
}

# Chép file vào ổ đĩa máy ảo (máy ảo phải tắt), chủ sở hữu root.
vm_write() {
  debugfs -w -R "rm $2" "$root" >/dev/null 2>&1 || true
  debugfs -w -R "write $1 $2" "$root" >/dev/null 2>&1 || die "Không chép được $1 vào máy ảo ($2)."
  debugfs -w -R "set_inode_field $2 uid 0" "$root" >/dev/null 2>&1
  debugfs -w -R "set_inode_field $2 gid 0" "$root" >/dev/null 2>&1
}

# Bản sao ổ đĩa: máy ảo ghi vào đĩa, bản gốc trong emu/edge_openwrt/vm/ để chỉ đọc. e2fsck sửa cờ "chưa tắt sạch"
# (3 image CIC có sẵn cờ này, và mỗi lần thoát bằng Ctrl+A X cũng để lại).
fresh_copy() {
  mkdir -p "$run"
  rm -f "$root"
  cp "$img/root.ext4" "$root"
  chmod u+w "$root"
}

# Thiết bị biên: thêm vào bản sao ổ đĩa
#   /etc/config/firewall  mở cổng 22 và 9000 cho mọi zone (ARM nhận mạng QEMU ở zone wan, các máy khác ở lan)
#   /root/edge-ctl.sh     start|stop|restart|status cho /root/edge/detector.py, in ra console máy ảo
#   /etc/rc.local         khi bật: chờ IP 10.0.2.15, cài Python lần đầu, chạy detector.py nếu có, rồi tạo
#                         /tmp/edge-ready (up chờ file này)
setup_edge() {
  local tmp; tmp=$(mktemp -d)
  debugfs -R "dump /etc/config/firewall $tmp/firewall" "$root" >/dev/null 2>&1 || die "Không đọc được firewall của máy ảo."
  cat >> "$tmp/firewall" <<EOF

# Thêm bởi emu/edge_openwrt/run_vm.sh prepare-edge
config rule
	option name		Allow-Edge-SSH
	option src		*
	option proto		tcp
	option dest_port	22
	option target		ACCEPT

config rule
	option name		Allow-Edge-Detector
	option src		*
	option proto		tcp
	option dest_port	$DETECTOR_PORT
	option target		ACCEPT
EOF
  cat > "$tmp/edge-ctl.sh" <<'EOF'
#!/bin/sh
# Chạy TRONG máy ảo: sh /root/edge-ctl.sh start|stop|restart|status (tạo bởi emu/edge_openwrt/run_vm.sh prepare-edge).
# detector.py in ra console máy ảo (lệnh up ghi console vào emu/edge_openwrt/run/<ARCH>/console.log trên laptop).
PID=/var/run/detector.pid
DIR=/root/edge
PORT_HEX=@PORT_HEX@
running() { [ -f $PID ] && kill -0 "$(cat $PID)" 2>/dev/null; }
start() {
  running && { echo "detector.py dang chay, pid $(cat $PID)"; return 0; }
  [ -f $DIR/detector.py ] || { echo "Chua co $DIR/detector.py (chep vao bang: run_vm.sh <ARCH> push)"; return 1; }
  command -v python3 >/dev/null || sh /root/py/install.sh
  start-stop-daemon -S -b -m -p $PID -x /bin/sh -- -c "cd $DIR && exec python3 -u detector.py >/dev/console 2>&1"
  # Sẵn sàng = cổng đã mở (detector.py chỉ mở cổng sau khi nạp xong mô hình). Đọc /proc/net/tcp vì không
  # phải bản OpenWrt nào cũng có netstat.
  sleep 1   # start-stop-daemon -b ghi pidfile sau khi tách nền
  i=1
  until grep -q ":$PORT_HEX 00000000:0000 0A" /proc/net/tcp; do
    running || { echo "detector.py da dung, xem console"; return 1; }
    [ $i -ge 120 ] && { echo "detector.py chua mo cong sau 120 giay, xem console"; return 1; }
    sleep 1; i=$((i+1))
  done
  echo "detector.py chay, pid $(cat $PID), mo cong sau ${i}s"
}
stop() {
  running && kill "$(cat $PID)" && echo "Da dung detector.py"
  rm -f $PID
}
case "$1" in
  start) start ;;
  stop) stop ;;
  restart) stop; start ;;
  status) running && echo "detector.py dang chay, pid $(cat $PID)" || echo "detector.py khong chay" ;;
  *) echo "Dung: sh /root/edge-ctl.sh start|stop|restart|status"; exit 1 ;;
esac
EOF
  cat > "$tmp/rc.local" <<'EOF'
# Thiết bị biên (tạo bởi emu/edge_openwrt/run_vm.sh prepare-edge). Chạy nền để không chặn khởi động.
(
  i=0
  while ! ip -4 addr | grep -q 'inet 10.0.2.15/' && [ $i -lt 20 ]; do sleep 1; i=$((i+1)); done
  ip -4 addr | grep -q 'inet 10.0.2.15/' || ip addr add 10.0.2.15/24 brd + dev br-lan
  command -v python3 >/dev/null || sh /root/py/install.sh >/root/py/install.log 2>&1
  [ -f /root/edge/detector.py ] && sh /root/edge-ctl.sh start
  touch /tmp/edge-ready
) >/dev/console 2>&1 &
exit 0
EOF
  sed -i "s/@PORT_HEX@/$(printf '%04X' "$DETECTOR_PORT")/" "$tmp/edge-ctl.sh"
  vm_write "$tmp/firewall" /etc/config/firewall
  vm_write "$tmp/edge-ctl.sh" /root/edge-ctl.sh
  vm_write "$tmp/rc.local" /etc/rc.local
  debugfs -w -R "mkdir /root/edge" "$root" >/dev/null 2>&1 || true
  rm -rf "$tmp"
}

if [ "$MODE" = "prepare" ] || [ "$MODE" = "prepare-edge" ]; then
  vm_running && die "Máy ảo $ARCH đang chạy, ghi vào ổ đĩa lúc này sẽ hỏng. Tắt trước: bash emu/edge_openwrt/run_vm.sh $ARCH down"
  fresh_copy
  e2fsck -fy "$root" >/dev/null 2>&1 || true
  echo "Đã tạo bản sao nguyên trạng của image CIC: $root"
  [ "$MODE" = "prepare" ] && exit 0
  # Thiết bị biên: chép gói Python (setup_env.sh tải vào emu/edge_openwrt/pkgs/<ARCH>/) vào /root/py/. Bản sao khi đó khác
  # image CIC (thêm Python), nên không dùng để thu dữ liệu đối chiếu với dataset (dùng prepare).
  [ -f "$PKG_DIR/$ARCH/.ok" ] || die "Chưa có gói Python cho $ARCH (emu/edge_openwrt/pkgs/$ARCH/). Chạy: bash emu/edge_openwrt/setup_env.sh --archs $ARCH"
  debugfs -w -R "mkdir /root/py" "$root" >/dev/null 2>&1
  for f in "$PKG_DIR/$ARCH"/*; do vm_write "$f" "/root/py/${f##*/}"; done
  setup_edge
  echo "Đã chép gói Python vào /root/py/, mở cổng 22 và $DETECTOR_PORT, thêm /root/edge-ctl.sh."
  echo "Tiếp theo: bash emu/edge_openwrt/run_vm.sh $ARCH up"
  exit 0
fi

case "$MODE" in
  push)
    [ $# -gt 0 ] || die "Thiếu file. Ví dụ: bash emu/edge_openwrt/run_vm.sh $ARCH push edge/detector.py edge/model.py"
    need_up
    targs=()
    for f in "$@"; do
      [ -e "$f" ] || die "Không có $f"
      targs+=(-C "$(cd "$(dirname "$f")" && pwd)" "$(basename "$f")")
    done
    # Một kết nối cho mọi file (scp của OpenSSH mới cần sftp-server, dropbear không có).
    tar --owner=0 --group=0 -cf - "${targs[@]}" | vm_ssh 'mkdir -p /root/edge && tar -xf - -C /root/edge' || die "Chép vào máy ảo lỗi."
    echo "Đã chép vào /root/edge/: $*"
    exit 0 ;;
  restart) need_up; vm_ssh 'sh /root/edge-ctl.sh restart' </dev/null; exit $? ;;
  ssh)
    need_up
    if [ $# -eq 0 ]; then exec ssh -t "${SSH_OPTS[@]}" root@127.0.0.1; fi
    exec ssh "${SSH_OPTS[@]}" root@127.0.0.1 "$@" ;;
  down)
    vm_running || { echo "Máy ảo $ARCH không chạy."; rm -f "$pidfile"; exit 0; }
    vm_ssh poweroff </dev/null 2>/dev/null || true
    for _ in $(seq 60); do vm_running || break; sleep 1; done
    if vm_running; then
      kill "$(cat "$pidfile")"; echo "Máy ảo không tự tắt sau 60 giây, đã dừng QEMU."
    else
      echo "Đã tắt máy ảo $ARCH."
    fi
    rm -f "$pidfile"
    exit 0 ;;
esac

if [ "$MODE" = "tap" ]; then
  net=(-netdev tap,id=n0,ifname=tap0,script=no,downscript=no)
else
  net=(-netdev "user,id=n0,hostfwd=tcp:127.0.0.1:$DETECTOR_PORT-:$DETECTOR_PORT,hostfwd=tcp:127.0.0.1:$SSH_PORT-:22")
fi
if [ "$MODE" = "up" ]; then
  out=(-display none -monitor none -serial "file:$run/console.log" -daemonize -pidfile "$pidfile")
else
  out=(-nographic)
fi
case "$ARCH" in
  ARM)    cmd=(qemu-system-arm -M virt-2.9 -kernel "$img/zImage" -no-reboot "${out[@]}" -device virtio-net-pci "${net[@]}"
               -device virtio-net-pci,netdev=n0 -drive "file=$root,if=virtio,format=raw" -append "root=/dev/vda") ;;
  MIPS)   cmd=(qemu-system-mips -M malta -kernel "$img/vmlinux" -hda "$root" -append "root=/dev/sda"
               "${out[@]}" -no-reboot -device pcnet,netdev=n0 "${net[@]}") ;;
  MIPSEL) cmd=(qemu-system-mipsel -m 512 -kernel "$img/vmlinux" -hda "$root" -append "root=/dev/sda"
               "${out[@]}" -no-reboot -device pcnet,netdev=n0 "${net[@]}") ;;
  x86)    cmd=(qemu-system-i386 -m 512 -kernel "$img/vmlinux" -hda "$root" -append "root=/dev/sda"
               "${out[@]}" -no-reboot -device pcnet,netdev=n0 "${net[@]}") ;;
esac

if [ "$PRINT" = "--print" ]; then
  # Chỉ quote tham số có ký tự đặc biệt, để lệnh in ra dễ đọc như lệnh CIC.
  for x in "${cmd[@]}"; do
    if [[ "$x" =~ ^[A-Za-z0-9_./:=,+@%-]+$ ]]; then printf '%s ' "$x"; else printf '%q ' "$x"; fi
  done; echo
  exit 0
fi

if [ "$MODE" = "tap" ] && ! ip link show tap0 >/dev/null 2>&1; then
  die "Chưa có card tap0. Tạo theo emu/edge_openwrt/setup_summary.md mục 4.1 (mạng tap), hoặc dùng mạng QEMU: bash emu/edge_openwrt/run_vm.sh $ARCH qemu"
fi
vm_running && die "Máy ảo $ARCH đã chạy (pid $(cat "$pidfile")). Tắt: bash emu/edge_openwrt/run_vm.sh $ARCH down"
[ -f "$root" ] || fresh_copy
e2fsck -fy "$root" >/dev/null 2>&1 || true
[ "$MODE" = "up" ] || exec "${cmd[@]}"

command -v ssh >/dev/null || die "Chưa có lệnh ssh. Cài: sudo apt-get install -y openssh-client"
debugfs -R "stat /root/edge-ctl.sh" "$root" >/dev/null 2>&1 \
  || die "Bản sao ổ đĩa chưa làm thiết bị biên. Chạy trước: bash emu/edge_openwrt/run_vm.sh $ARCH prepare-edge"
: > "$run/console.log"
"${cmd[@]}" || die "QEMU không bật được (cổng $DETECTOR_PORT hoặc $SSH_PORT đang bị chiếm?)."
echo "Đang khởi động máy ảo $ARCH (pid $(cat "$pidfile")), console: $run/console.log"
t0=$(date +%s)
until vm_ssh 'test -f /tmp/edge-ready' </dev/null 2>/dev/null; do
  vm_running || { tail -20 "$run/console.log"; die "QEMU đã thoát khi đang khởi động."; }
  if [ $(( $(date +%s) - t0 )) -gt 300 ]; then
    tail -20 "$run/console.log"; die "Máy ảo chưa sẵn sàng sau 300 giây. Tắt: bash emu/edge_openwrt/run_vm.sh $ARCH down"
  fi
  sleep 3
done
echo "Máy ảo sẵn sàng sau $(( $(date +%s) - t0 )) giây: SSH 127.0.0.1:$SSH_PORT, detector 127.0.0.1:$DETECTOR_PORT."
vm_ssh 'python3 --version; sh /root/edge-ctl.sh status' </dev/null
