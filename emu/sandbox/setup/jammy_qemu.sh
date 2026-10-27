#!/usr/bin/env bash
# Dựng lại QEMU 6.2 + tshark 3.6 của Ubuntu 22.04 (như worker CIC) trong /opt/jammy, chạy được bằng user thường, không
# đổi máy chủ 24.04 (chỉ thêm /opt/jammy, /opt/jammy-qemu; switch.sh on|off đặt / gỡ liên kết trong /usr/local/bin).
# Chạy TRONG Ubuntu, cần Internet tạm (cắm NAT rồi rút, như lúc cài 27/10):  sudo bash jammy_qemu.sh
# (`sandbox check` / lab: mục "QEMU / tshark như CIC" gọi script này khi chưa có /opt/jammy-qemu)
#
# Lặp lại được: gói lấy từ snapshot.ubuntu.com đúng thời điểm cài lần đầu (SNAP), ghim đúng phiên bản trong
# jammy_packages.txt (396 gói, dpkg của /opt/jammy ngày 27/10); cuối script so lại phiên bản + sha256 (jammy_qemu_sha256.txt).
# Lần đầu (27/10) cài từ archive.ubuntu.com trực tiếp, không ghim — các bước dưới đây chép đúng lệnh đã chạy.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
J=/opt/jammy; Q=/opt/jammy-qemu; B=$Q/bin
SNAP=${SNAP:-http://snapshot.ubuntu.com/ubuntu/20261027T100000Z}
LD=$J/usr/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2      # KHÔNG dùng $J/lib64/…: liên kết tuyệt đối về ld.so của 24.04
[ "$(id -u)" = 0 ] || { echo "chạy bằng sudo"; exit 1; }

apt-get -qq install -y debootstrap patchelf >/dev/null
[ -x $J/usr/bin/apt-get ] || debootstrap --variant=minbase jammy $J "$SNAP"
printf 'deb %s jammy main universe\ndeb %s jammy-updates main universe\ndeb %s jammy-security main universe\n' \
  "$SNAP" "$SNAP" "$SNAP" > $J/etc/apt/sources.list
cp /etc/resolv.conf $J/etc/resolv.conf
for m in proc sys dev; do mountpoint -q $J/$m || mount --bind /$m $J/$m; done
trap 'for m in dev sys proc; do umount $J/$m 2>/dev/null || true; done' EXIT
echo "wireshark-common wireshark-common/install-setuid boolean false" | chroot $J debconf-set-selections
chroot $J env DEBIAN_FRONTEND=noninteractive apt-get -qq update
# ghim mọi gói về đúng bản ngày 27/10 (gồm cả gói nền của debootstrap)
chroot $J env DEBIAN_FRONTEND=noninteractive apt-get -qq install -y --allow-downgrades $(cat "$here/jammy_packages.txt") >/dev/null

mkdir -p $B $Q/wrap
for q in arm mips mipsel i386; do
  cp $J/usr/bin/qemu-system-$q $B/
  patchelf --set-interpreter $LD --force-rpath --set-rpath "$J/usr/lib/x86_64-linux-gnu:$J/usr/lib/x86_64-linux-gnu/pulseaudio" $B/qemu-system-$q
  printf '#!/bin/sh\n# QEMU 6.2 (Ubuntu 22.04, như worker CIC) - thí nghiệm 27/10, bật/tắt: /opt/jammy-qemu/switch.sh on|off\nQEMU_MODULE_DIR=%s/usr/lib/x86_64-linux-gnu/qemu exec %s/qemu-system-%s -L %s/usr/share/qemu "$@"\n' \
    $J $B $q $J > $Q/wrap/qemu-system-$q
  chmod 755 $Q/wrap/qemu-system-$q
done
for t in tshark dumpcap; do
  cp $J/usr/bin/$t $B/
  patchelf --set-interpreter $LD --force-rpath --set-rpath "$J/usr/lib/x86_64-linux-gnu" $B/$t
done
chgrp wireshark $B/dumpcap; chmod 750 $B/dumpcap; setcap cap_net_admin,cap_net_raw=eip $B/dumpcap
cat > $Q/switch.sh <<'SW'
#!/bin/sh
# on: /usr/local/bin/qemu-system-* trỏ tới lệnh bọc QEMU 6.2, tshark / dumpcap 3.6 (gói Ubuntu 22.04); off: gỡ (về QEMU 8.2 của Ubuntu 24.04). Không đụng repo.
set -e
for q in arm mips mipsel i386; do
  case "$1" in
    on) ln -sfn /opt/jammy-qemu/wrap/qemu-system-$q /usr/local/bin/qemu-system-$q ;;
    off) [ -L /usr/local/bin/qemu-system-$q ] && rm -f /usr/local/bin/qemu-system-$q || true ;;
    *) echo "cách dùng: switch.sh on|off"; exit 2 ;;
  esac
done
for t in tshark dumpcap; do
  case "$1" in
    on) ln -sfn /opt/jammy-qemu/bin/$t /usr/local/bin/$t ;;
    off) [ -L /usr/local/bin/$t ] && rm -f /usr/local/bin/$t || true ;;
  esac
done
qemu-system-arm --version | head -1; tshark --version | head -1
SW
chmod 755 $Q/switch.sh

# kiểm: không thư viện ngoài /opt/jammy, đúng phiên bản gói, sha256 như 27/10 (khác bản patchelf thì sha có thể khác)
for f in $B/*; do bad=$(LD_TRACE_LOADED_OBJECTS=1 $f 2>/dev/null | grep -v -E "$J/|linux-vdso" || true)
  [ -z "$bad" ] || { echo "LỖI $f dùng thư viện ngoài jammy: $bad"; exit 1; }; done
diff <(dpkg-query --admindir=$J/var/lib/dpkg -W -f '${Package}=${Version}\n' | sort) "$here/jammy_packages.txt" \
  && echo "gói: khớp jammy_packages.txt" || echo "CẢNH BÁO: gói khác bản 27/10 (xem diff trên)"
(cd $Q && sha256sum -c "$here/jammy_qemu_sha256.txt") || echo "CẢNH BÁO: sha256 khác 27/10 (patchelf $(patchelf --version))"
echo "xong; bật: sudo $Q/switch.sh on"
