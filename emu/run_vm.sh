#!/usr/bin/env bash
# Bật 1 máy ảo CIC (console trong terminal) trên bản sao ổ đĩa trong emu/run/<ARCH>/.
# Cần chạy emu/setup_env.sh trước. Hướng dẫn đầy đủ: emu/setup_summary.md.
#
# Dùng:  bash emu/run_vm.sh <ARM|MIPS|MIPSEL|x86> prepare-edge   bản sao ổ đĩa mới + gói Python vào /root/py/,
#                                                                không bật máy: thiết bị biên chạy mô hình ML
#        bash emu/run_vm.sh <ARCH> qemu [--print]                bật máy ảo, mạng có sẵn của QEMU (không cần
#                                                                sudo); cổng 9000 của laptop chuyển vào máy ảo
#        bash emu/run_vm.sh <ARCH> prepare                       bản sao ổ đĩa nguyên trạng image CIC, không bật
#                                                                máy: thu dữ liệu giống CIC (tuỳ chọn)
#        bash emu/run_vm.sh <ARCH> tap  [--print]                bật máy ảo, mạng tap0 + NAT như CIC (tạo tap0
#                                                                trước): thu dữ liệu giống CIC (tuỳ chọn)
# qemu/tap dùng bản sao đang có (để giữ file đã chép vào bằng debugfs), chưa có thì tạo.
# --print chỉ in lệnh QEMU, không chạy. Thoát máy ảo bị treo: Ctrl+A rồi X.
set -euo pipefail

EMU_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
VM_DIR="$EMU_DIR/vm"
RUN_DIR="$EMU_DIR/run"
PKG_DIR="$EMU_DIR/pkgs"
DETECTOR_PORT=9000   # cổng detector.py trong máy ảo (docs/200lab/system-design/spec.md mục 4)

die() { printf '[LỖI] %s\n' "$*" >&2; exit 1; }
usage() { sed -n '4,14p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 1; }

ARCH="${1:-}"; MODE="${2:-}"; PRINT="${3:-}"
case "$ARCH" in ARM|MIPS|MIPSEL|x86) ;; *) usage ;; esac
case "$MODE" in prepare|prepare-edge|tap|qemu) ;; *) usage ;; esac
case "$PRINT" in ""|--print) ;; *) usage ;; esac

img="$VM_DIR/$ARCH/image"
run="$RUN_DIR/$ARCH"
root="$run/root.ext4"
[ -f "$img/root.ext4" ] || die "Chưa cài máy ảo $ARCH. Cài thêm: bash emu/setup_env.sh --archs $ARCH"

# Bản sao ổ đĩa: máy ảo ghi vào đĩa, bản gốc trong emu/vm/ để chỉ đọc. e2fsck sửa cờ "chưa tắt sạch"
# (3 image CIC có sẵn cờ này, và mỗi lần thoát bằng Ctrl+A X cũng để lại).
fresh_copy() {
  mkdir -p "$run"
  rm -f "$root"
  cp "$img/root.ext4" "$root"
  chmod u+w "$root"
}
if [ "$MODE" = "prepare" ] || [ "$MODE" = "prepare-edge" ]; then
  fresh_copy
  e2fsck -fy "$root" >/dev/null 2>&1 || true
  echo "Đã tạo bản sao nguyên trạng của image CIC: $root"
  [ "$MODE" = "prepare" ] && exit 0
  # Thiết bị biên: chép gói Python (setup_env.sh tải vào emu/pkgs/<ARCH>/) vào /root/py/. Bản sao khi đó khác
  # image CIC (thêm Python), nên không dùng để thu dữ liệu đối chiếu với dataset (dùng prepare).
  if [ -f "$PKG_DIR/$ARCH/.ok" ]; then
    debugfs -w -R "mkdir /root/py" "$root" >/dev/null 2>&1
    for f in "$PKG_DIR/$ARCH"/*; do
      debugfs -w -R "write $f /root/py/${f##*/}" "$root" >/dev/null 2>&1 || die "Không chép được $f vào máy ảo."
    done
    echo "Đã chép gói Python vào /root/py/. Trong máy ảo chạy: sh /root/py/install.sh"
  else
    echo "Chưa có gói Python cho $ARCH (emu/pkgs/$ARCH/). Chạy: bash emu/setup_env.sh --archs $ARCH"
  fi
  exit 0
fi

if [ "$MODE" = "tap" ]; then
  net=(-netdev tap,id=n0,ifname=tap0,script=no,downscript=no)
else
  net=(-netdev "user,id=n0,hostfwd=tcp:127.0.0.1:$DETECTOR_PORT-:$DETECTOR_PORT")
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
  die "Chưa có card tap0. Tạo theo emu/setup_summary.md mục 4.1 (mạng tap), hoặc dùng mạng QEMU: bash emu/run_vm.sh $ARCH qemu"
fi
[ -f "$root" ] || fresh_copy
e2fsck -fy "$root" >/dev/null 2>&1 || true
exec "${cmd[@]}"
