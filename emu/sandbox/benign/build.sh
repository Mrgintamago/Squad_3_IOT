#!/usr/bin/env bash
# Build chương trình C cho 4 chip bằng toolchain OpenWrt (benign/toolchains.sh), đúng kiểu file lành tính của CIC:
# ĐỘNG, musl của image, nạp libgcc_s.so.1 (mặc định của gcc OpenWrt; xem benign/README.md "Tĩnh hay động").
#   bash emu/sandbox/benign/build.sh [thư mục nguồn .c] [thư mục đích]
#   mặc định: emu/sandbox/benign/src  →  ~/sandbox_var/benign/build
# Đích: <đích>/<chip>/<tên>  +  <đích>/manifest.tsv (tên, chip, sha256 file ELF, sha256 file .c, nhãn Benign, mô hình)
# convert/ dùng manifest.tsv để gán nhãn Benign; mô hình (= tên thư mục nguồn) khác gpt-4.1-mini → tập riêng. Đưa vào chạy: chép file vào samples/inbox rồi `sandbox queue`.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
VAR="${SBX_VAR:-$HOME/sandbox_var}"
SRC="${1:-$HERE/src}"
OUT="${2:-$VAR/benign/build}"
TC="$VAR/tools/openwrt"
CFLAGS=(-O2 -Wall)
MODEL="$(basename "$SRC")"

gcc_of() {   # đường dẫn gcc OpenWrt của chip
  find "$TC/$1" -path '*toolchain-*/bin/*-openwrt-linux-*gcc' 2>/dev/null | sort | head -1
}

mkdir -p "$OUT"
manifest="$OUT/manifest.tsv"
[ -f "$manifest" ] || printf 'name\tchip\tsha256\tsrc_sha256\tlabel\tmodel\n' > "$manifest"
n=0
for chip in arm mips mipsel x86; do
  cc="$(gcc_of "$chip")"
  [ -x "$cc" ] || { echo "$chip: chưa có toolchain. Chạy: bash $HERE/toolchains.sh" >&2; exit 1; }
  export STAGING_DIR; STAGING_DIR="$(dirname "$(dirname "$cc")")"
  mkdir -p "$OUT/$chip"
  for c in "$SRC"/*.c; do
    [ -e "$c" ] || continue
    name="$(basename "$c" .c)"
    "$cc" "${CFLAGS[@]}" -o "$OUT/$chip/$name" "$c" 2> "$OUT/$chip/$name.build.log" \
      || { echo "$chip/$name: build lỗi (xem $OUT/$chip/$name.build.log)"; continue; }
    rm -f "$OUT/$chip/$name.build.log"
    sha="$(sha256sum "$OUT/$chip/$name" | cut -d' ' -f1)"
    srcsha="$(sha256sum "$c" | cut -d' ' -f1)"
    grep -q "	$sha	" "$manifest" || printf '%s\t%s\t%s\t%s\tBenign\t%s\n' "$name" "$chip" "$sha" "$srcsha" "$MODEL" >> "$manifest"
    n=$((n + 1))
  done
done
echo "Xong: $n file → $OUT (manifest.tsv)"
