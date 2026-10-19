@echo off
rem OpenWrt malta-le (MIPSEL), luu tren dia ext4. Thoat: Ctrl+A roi X (nen go "poweroff" truoc).
rem SSH: ssh -p 2222 root@127.0.0.1
"C:\Program Files\qemu\qemu-system-mipsel.exe" -M malta -m 64 -nographic ^
  -kernel "%~dp0openwrt-25.12.6-malta-le-vmlinux.elf" ^
  -drive file="%~dp0openwrt-25.12.6-malta-le-rootfs-ext4.img",format=raw ^
  -append "root=/dev/sda rootwait" ^
  -netdev user,id=n0,net=192.168.1.0/24,host=192.168.1.2,hostfwd=tcp::2222-192.168.1.1:22 ^
  -device pcnet,netdev=n0
