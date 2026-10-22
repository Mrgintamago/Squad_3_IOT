#!/usr/bin/env bash
# Build `sadf` của ĐÚNG hai bản sysstat có trong image CIC, để đọc realtime sar từ RAM (cli/sar_ram.py) giải mã được
# nhị phân sar.out của máy IoT ngay trên Ubuntu. Ghim theo commit → chạy lại ra y hệt; cần Internet lúc cài (card NAT).
#   build_sadf.sh <thư mục đích>
# Đích: <đích>/sadf-11.6.0/{sadf,sysstat.ioconf} và <đích>/sadf-12.7.5/{sadf,sysstat.ioconf}
#   ARM dùng sysstat 11.6.0; MIPS/MIPSEL/x86 dùng 12.7.5 (emu/sandbox/README.md, handoff mục 9).
# sadf đọc tên thiết bị đĩa từ ./sysstat.ioconf (LOCAL_IOCONF) → chép kèm để tên khớp sadf chạy trong máy IoT.
set -euo pipefail

REPO_URL="https://github.com/sysstat/sysstat"
# Commit ghim (tag v11.6.0 / v12.7.5 của sysstat/sysstat). Đổi bản thì đổi cả version lẫn commit ở đây.
declare -A COMMIT=( [11.6.0]=94388af3677e4f0d1c94b3bbd7a3af5b23fd6372
                    [12.7.5]=2d7682f26f42cef9127b123e319349b330c4ab8f )

dest="${1:?Cách dùng: build_sadf.sh <thư mục đích>}"
command -v git >/dev/null || { echo "Thiếu git" >&2; exit 1; }
command -v make >/dev/null && command -v cc >/dev/null || { echo "Thiếu make/gcc (cài build-essential)" >&2; exit 1; }
mkdir -p "$dest"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

for ver in "${!COMMIT[@]}"; do
  out="$dest/sadf-$ver"
  src="$work/$ver"
  echo "== sysstat $ver (${COMMIT[$ver]})"
  git clone -q "$REPO_URL" "$src"
  git -C "$src" checkout -q "${COMMIT[$ver]}"
  ( cd "$src" && ./configure --disable-nls --disable-sensors --disable-documentation >/dev/null 2>&1 \
      && make -s sadf >/dev/null 2>&1 )
  [ -x "$src/sadf" ] || { echo "Build sadf $ver thất bại" >&2; exit 1; }
  mkdir -p "$out"
  install -m 755 "$src/sadf" "$out/sadf"
  install -m 644 "$src/sysstat.ioconf" "$out/sysstat.ioconf"
  "$out/sadf" -V 2>&1 | head -1
done
echo "Xong: $dest/sadf-11.6.0/sadf, $dest/sadf-12.7.5/sadf"
