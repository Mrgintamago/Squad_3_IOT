#!/usr/bin/env bash
# Chạy server.py của worker CIC trong netns sbx-<máy>, thay cho 1 container worker (worker/CHANGES.md).
#   sandbox_worker.sh <máy>                 chạy server.py ở tiền cảnh (iot-sandbox-worker@<máy>.service gọi kiểu này)
#   sandbox_worker.sh <máy> --run <lệnh...>  chạy lệnh khác trong đúng môi trường đó (đo RAM, console tay)
# máy: arm, mips, mipsel, x86 (máy 1 của chip) hoặc <chip>-k (vd arm-2), xem SLOTS_PER_CHIP trong sandbox.conf.
#
# - Từ chối chạy nếu cấu hình cô lập của máy chưa đúng (sandbox_net.sh verify). Kiểm thật bằng máy dò do `sandbox run`
#   làm trước mỗi lượt chạy mẫu.
# - /tmp riêng cho từng máy (file khoá /tmp/sandbox_worker.lock của CIC), bằng mount namespace.
# - server.py, analysis.py, QEMU, tshark chạy bằng user thường, không phải root.
# - Thư mục làm việc ~/sandbox_var/worker/<máy>/: .env và liên kết <ARCH>/ → emu/cic_images/<ARCH>/ (analysis.py
#   đọc ./<ARCH>/image.zip và giải nén mới cho mỗi mẫu, không chạy e2fsck).
set -euo pipefail
# shellcheck source=emu/sandbox/setup/lib.sh
. "$(cd "$(dirname "${BASH_SOURCE[0]}")/../setup" && pwd)/lib.sh"

[ "$(id -u)" -eq 0 ] || exec sudo bash "${BASH_SOURCE[0]}" "$@"
slot="${1:-}"
sbx_is_slot "$slot" || die "Cách dùng: sandbox_worker.sh <máy> [--run <lệnh...>]   (máy: ${SBX_CHIPS[*]} hoặc <chip>-k, vd arm-2)"
chip="$(sbx_slot_chip "$slot")"
shift
cmd=("$SBX_VENV/bin/python" "$SBX_DIR/worker/server.py")
if [ "${1:-}" = "--run" ]; then
  shift
  [ $# -gt 0 ] || die "--run cần lệnh"
  cmd=("$@")
elif [ $# -gt 0 ]; then
  die "Tham số lạ: $*"
fi
sbx_conf_load
arch="${SBX_ARCH[$chip]}"
ns="$(sbx_ns "$slot")"

bash "$SBX_DIR/net/sandbox_net.sh" verify -q "$slot" \
  || die "Mạng/luật cô lập của $slot chưa đúng, không chạy worker. Xem: sandbox check"
[ -x "$SBX_VENV/bin/python" ] || die "Chưa có venv $SBX_VENV. Chạy: sandbox_env.sh install"

wdir="$SBX_VAR/worker/$slot"
sbx_mkdir "$wdir" "$SBX_VAR/data" "$SBX_VAR/tmp/$slot"
ln -sfn "$SBX_IMG_DIR/$arch" "$wdir/$arch"
# Chỉ các khoá Settings của worker CIC (config/settings.py). Giá trị lấy từ sandbox.conf.
cat > "$wdir/.env" <<EOF
# Sinh bởi sandbox_worker.sh từ $SBX_CONF, đừng sửa tay
PORT=$SBX_WORKER_PORT
APP_BASE_URL=$SBX_WORKER_BASE_URL
APP_NAME=sandbox-worker-$slot
DATA_DIR=$SBX_VAR/data/
ANALYSIS_DURATION=$ANALYSIS_DURATION
POST_ANALYSIS_WAIT=$POST_ANALYSIS_WAIT
EOF
# Cách đọc realtime worker này đang dùng (sandbox run ghi vào run.json, cảnh báo nếu khác sandbox.conf)
printf '%s\n' "$RT_DIRTY_CENTISECS" > "$wdir/rt_dirty_cs"
chown -h "$SBX_USER:" "$wdir/.env" "$wdir/$arch" "$wdir/rt_dirty_cs"

uid="$(id -u "$SBX_USER")"; gid="$(id -g "$SBX_USER")"
[ "${cmd[1]:-}" = "$SBX_DIR/worker/server.py" ] && \
  echo "worker $slot ($arch): netns $ns, IP $(sbx_wip "$slot"):$SBX_WORKER_PORT, ANALYSIS_DURATION=$ANALYSIS_DURATION, user $SBX_USER${RT_DIRTY_CENTISECS:+, realtime: dirty $RT_DIRTY_CENTISECS cs}"
# shellcheck disable=SC2016  # $1 $2 $@ là của sh -c
exec ip netns exec "$ns" unshare --mount --propagation private -- \
  sh -c 'mount --bind "$1" /tmp && cd "$2" && shift 2 && exec "$@"' sh "$SBX_VAR/tmp/$slot" "$wdir" \
  setpriv --reuid="$uid" --regid="$gid" --init-groups \
  env -i HOME="$SBX_HOME" USER="$SBX_USER" LOGNAME="$SBX_USER" LANG=C.UTF-8 PYTHONUNBUFFERED=1 \
      TERM="${TERM:-xterm}" SBX_CHIP="$chip" SBX_SLOT="$slot" SBX_VAR="$SBX_VAR" SBX_RT_DIRTY_CS="$RT_DIRTY_CENTISECS" \
      PATH="$SBX_VENV/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin" \
  "${cmd[@]}"
