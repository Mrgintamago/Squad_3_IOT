#!/usr/bin/env bash
# Ghi user / IP Host-only / repo của sandbox vào guestinfo của VMware, để lab.ps1 / lab.sh trên laptop đọc bằng
# `vmrun readVariable <vmx> guestVar sbx.user` mà KHÔNG cần mật khẩu (tự điền lab.conf). guestinfo mất khi tắt máy nên
# dịch vụ iot-sandbox-guestinfo.service chạy lại script này mỗi lần khởi động (sandbox_env.sh cài).
set -u
command -v vmware-rpctool >/dev/null || exit 0
# shellcheck disable=SC1091
. /etc/iot-sandbox.conf 2>/dev/null || exit 0
conf="${SBX_VAR:-$(getent passwd "${SBX_OWNER:-}" | cut -d: -f6)/sandbox_var}/sandbox.conf"
ip="$(sed -n 's/^HOSTONLY_IP="\{0,1\}\([0-9.]*\).*/\1/p' "$conf" 2>/dev/null | tail -1)"
# mọi user đăng nhập được (UID ≥ 1000, có shell): lab cho chọn bằng ↑/↓ nếu có nhiều
users="$(getent passwd | awk -F: '$3 >= 1000 && $3 < 65534 && $7 !~ /(nologin|false)$/ {print $1}' | paste -sd, -)"
for kv in "user=${SBX_OWNER:-}" "users=$users" "ip=$ip" "repo=${SBX_REPO:-}"; do
  [ -n "${kv#*=}" ] && vmware-rpctool "info-set guestinfo.sbx.${kv%%=*} ${kv#*=}" >/dev/null 2>&1
done
exit 0
