@echo off
rem OpenWrt malta-le (MIPSEL), luu tren dia ext4. Thoat: Ctrl+A roi X (nen go "poweroff" truoc).
rem SSH: ssh -p 2222 root@127.0.0.1 · detectord: 127.0.0.1:9000
rem restrict=on: may ao KHONG ra Internet (yeu cau an toan). Can opkg install thi tam bo restrict=on.
"C:\Program Files\qemu\qemu-system-mipsel.exe" -M malta -m 64 -nographic ^
  -kernel "%~dp0openwrt-25.12.6-malta-le-vmlinux.elf" ^
  -drive file="%~dp0openwrt-25.12.6-malta-le-rootfs-ext4.img",format=raw ^
  -append "root=/dev/sda rootwait" ^
  -netdev user,id=n0,restrict=on,net=192.168.1.0/24,host=192.168.1.2,hostfwd=tcp::2222-192.168.1.1:22,hostfwd=tcp::9000-192.168.1.1:9000 ^
  -device pcnet,netdev=n0
