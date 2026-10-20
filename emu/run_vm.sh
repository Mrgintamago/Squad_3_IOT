#!/usr/bin/env bash
# Bật 1 máy ảo CIC (console trong terminal) trên bản sao ổ đĩa trong emu/run/<ARCH>/.
# Cần chạy emu/setup_env.sh trước. Hướng dẫn đầy đủ: emu/setup_summary.md.
#
# Dùng:  bash emu/run_vm.sh <ARM|MIPS|MIPSEL|x86> prepare        tạo bản sao ổ đĩa sạch (xoá bản cũ), không bật máy
#        bash emu/run_vm.sh <ARCH> tap  [--print]                cách A: card tap0 + NAT như CIC (tạo tap0 trước)
#        bash emu/run_vm.sh <ARCH> dump [--print]                cách B: NAT có sẵn của QEMU, QEMU tự ghi gói tin,
#                                                                cổng 9000 của laptop chuyển vào máy ảo (detectord)
# tap/dump dùng bản sao đang có (để giữ file đã chép vào bằng debugfs), chưa có thì tạo.
# --print chỉ in lệnh QEMU, không chạy. Thoát máy ảo bị treo: Ctrl+A rồi X.
set -euo pipefail

EMU_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
VM_DIR="$EMU_DIR/vm"
RUN_DIR="$EMU_DIR/run"
DETECTORD_PORT=9000   # cổng detectord trong máy ảo (docs/200lab/system-design/spec.md mục 4)

die() { printf '[LỖI] %s\n' "$*" >&2; exit 1; }
usage() { sed -n '4,10p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 1; }

ARCH="${1:-}"; MODE="${2:-}"; PRINT="${3:-}"
case "$ARCH" in ARM|MIPS|MIPSEL|x86) ;; *) usage ;; esac
case "$MODE" in prepare|tap|dump) ;; *) usage ;; esac
case "$PRINT" in ""|--print) ;; *) usage ;; esac

img="$VM_DIR/$ARCH/image"
run="$RUN_DIR/$ARCH"
root="$run/root.ext4"
[ -f "$img/root.ext4" ] || die "Chưa có $img/root.ext4. Chạy: bash emu/setup_env.sh"

# Bản sao ổ đĩa: máy ảo ghi vào đĩa, bản gốc trong emu/vm/ để chỉ đọc. e2fsck sửa cờ "chưa tắt sạch"
# (3 image CIC có sẵn cờ này, và mỗi lần thoát bằng Ctrl+A X cũng để lại).
fresh_copy() {
  mkdir -p "$run"
  rm -f "$root"
  cp "$img/root.ext4" "$root"
  chmod u+w "$root"
}
if [ "$MODE" = "prepare" ]; then
  fresh_copy
  e2fsck -fy "$root" >/dev/null 2>&1 || true
  echo "Đã tạo bản sao sạch: $root"
  exit 0
fi

if [ "$MODE" = "tap" ]; then
  net=(-netdev tap,id=n0,ifname=tap0,script=no,downscript=no)
else
  net=(-netdev "user,id=n0,hostfwd=tcp:127.0.0.1:$DETECTORD_PORT-:$DETECTORD_PORT"
       -object "filter-dump,id=d0,netdev=n0,file=$run/network.pcap")
fi
case "$ARCH" in
  ARM)    cmd=(qemu-system-arm -M virt-2.9 -kernel "$img/zImage" -no-reboot -nographic -device virtio-net-pci "${net[@]}"
               -device virtio-net-pci,netdev=n0 -drive "file=$root,if=virtio,format=raw" -append "root=/dev/vda") ;;
  MIPS)   cmd=(qemu-system-mips -M malta -kernel "$img/vmlinux" -hda "$root" -append "root=/dev/sda"
               -nographic -no-reboot -device pcnet,netdev=n0 "${net[@]}") ;;
  MIPSEL) cmd=(qemu-system-mipsel -m 512 -kernel "$img/vmlinux" -hda "$root" -append "root=/dev/sda"
               -nographic -no-reboot -device pcnet,netdev=n0 "${net[@]}") ;;
  x86)    cmd=(qemu-system-i386 -m 512 -kernel "$img/vmlinux" -hda "$root" -append "root=/dev/sda"
               -nographic -no-reboot -device pcnet,netdev=n0 "${net[@]}") ;;
esac

if [ "$PRINT" = "--print" ]; then
  # Chỉ quote tham số có ký tự đặc biệt, để lệnh in ra dễ đọc như lệnh CIC.
  for x in "${cmd[@]}"; do
    if [[ "$x" =~ ^[A-Za-z0-9_./:=,+@%-]+$ ]]; then printf '%s ' "$x"; else printf '%q ' "$x"; fi
  done; echo
  exit 0
fi

if [ "$MODE" = "tap" ] && ! ip link show tap0 >/dev/null 2>&1; then
  die "Chưa có card tap0. Tạo theo emu/setup_summary.md mục 3.2 (cách A), hoặc dùng: bash emu/run_vm.sh $ARCH dump"
fi
[ -f "$root" ] || fresh_copy
e2fsck -fy "$root" >/dev/null 2>&1 || true
exec "${cmd[@]}"
