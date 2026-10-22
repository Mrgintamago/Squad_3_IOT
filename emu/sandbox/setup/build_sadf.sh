#!/usr/bin/env bash
# Build `sadf` đúng bản CIC đã dùng để giải mã sar.out thành dataset/<chip>/sar.parquet, chạy trên Ubuntu.
# Ghim theo commit → chạy lại ra y hệt; cần Internet lúc cài (card NAT).
#   build_sadf.sh <thư mục đích>        → <đích>/sadf-12.7.9/{sadf,sysstat.ioconf}
#
# Vì sao 12.7.9 (không phải sysstat trong máy IoT: ARM 11.6.0, 3 chip kia 12.7.5):
#   - Cả 4 chip trong dataset có cột `network.net-etcp.retrseg` (sadf đổi tên từ `retrans` ở 12.7.6) và
#     `memory.shared` (thêm ở 12.7.8). sadf 12.7.5 thiếu 2 cột này; 12.7.8/12.7.9/12.8.0 ra ĐÚNG tập cột và thứ tự cột
#     của dataset (đã so trên log tự thu mips/mipsel/x86). 12.8.0 ra sau khi bài báo đăng → loại.
#   - 12.7.8 và 12.7.9 giải mã giống hệt (khác nhau ở rd_stats.c, phần thu trong máy, không phải sadf); chọn 12.7.9,
#     bản mới nhất lúc CIC chuyển dữ liệu (lành tính chạy 01/2026).
#   - File ARM (format 0x2173 của 11.6.0) phải nâng định dạng bằng `sadf -c` rồi mới `sadf -j` (cli/sar_ram.py làm).
# sadf đọc tên thiết bị đĩa từ ./sysstat.ioconf (LOCAL_IOCONF) → chép kèm.
set -euo pipefail

REPO_URL="https://github.com/sysstat/sysstat"
declare -A COMMIT=( [12.7.9]=b8f987807e7c7ba5c1b2ca8b7b1e9d80e61bce6c )

dest="${1:?Cách dùng: build_sadf.sh <thư mục đích>}"
command -v git >/dev/null || { echo "Thiếu git" >&2; exit 1; }
if ! command -v make >/dev/null || ! command -v cc >/dev/null; then echo "Thiếu make/gcc (cài build-essential)" >&2; exit 1; fi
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
echo "Xong: $dest/sadf-12.7.9/sadf"
