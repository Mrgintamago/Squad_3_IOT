#!/usr/bin/env bash
# Tải toolchain OpenWrt cho 4 chip, đúng dòng OpenWrt của image CIC, kiểm SHA-256 rồi giải nén.
#   bash emu/sandbox/benign/toolchains.sh [thư mục]     (mặc định ~/sandbox_var/tools/openwrt)
# Bài báo CIC (tr. 8): lành tính "biên dịch bằng toolchain OpenWrt của từng chip". Dataset cho thấy file lành tính là
# file ĐỘNG (musl của image) có nạp libgcc_s.so.1 (12 syscall đầu của mọi mẫu Benign: README benign/). gcc của OpenWrt
# link libgcc_s động theo mặc định, nên build mặc định của toolchain này ra đúng kiểu đó.
#   ARM    : image OpenWrt 18.06.1 armvirt/32 (musl 1.1.19)  → SDK 18.06.1 (gcc 7.3.0), toolchain nằm trong SDK
#   MIPS   : image snapshot r30207 malta/be                   → toolchain 24.10.8 malta-be (gcc 13.3.0, musl 1.2.5)
#   MIPSEL : image snapshot r30200 malta/le                   → toolchain 24.10.8 malta-le
#   x86    : image snapshot r30238 x86/generic i386_pentium4  → toolchain 24.10.8 x86-generic
# Snapshot 2025 không còn trên máy chủ OpenWrt; 24.10.8 cùng kernel 6.6, cùng musl 1.2.5 (iot_emulation_kiem_chung.md 2.5).
set -euo pipefail

DEST="${1:-${SBX_VAR:-$HOME/sandbox_var}/tools/openwrt}"
BASE="https://downloads.openwrt.org/releases"
# chip|đường dẫn|tên file|sha256 (lấy từ file sha256sums của OpenWrt)
LIST=(
  "arm|18.06.1/targets/armvirt/32|openwrt-sdk-18.06.1-armvirt-32_gcc-7.3.0_musl_eabi.Linux-x86_64.tar.xz|260a44bcc9d917944978eaf694832c6a8098e4e642213167323867cd03c755c3"
  "mips|24.10.8/targets/malta/be|openwrt-toolchain-24.10.8-malta-be_gcc-13.3.0_musl.Linux-x86_64.tar.zst|6c61707645a0c1a49a6e4e3263d1c169273286c6b6d931e2dd11eef739bb1b2a"
  "mipsel|24.10.8/targets/malta/le|openwrt-toolchain-24.10.8-malta-le_gcc-13.3.0_musl.Linux-x86_64.tar.zst|a78ef1e62ef38a504ba6566cc93acb33aacfc63813a947f1ee2d0a74ffc5f2a9"
  "x86|24.10.8/targets/x86/generic|openwrt-toolchain-24.10.8-x86-generic_gcc-13.3.0_musl.Linux-x86_64.tar.zst|35d19a102db343933a23e376b2687976b7c44797fcd272de7c04d9e87cac5dec"
)

mkdir -p "$DEST"
for row in "${LIST[@]}"; do
  IFS='|' read -r chip path file sum <<< "$row"
  if [ -f "$DEST/$chip/.ok" ] && [ "$(cat "$DEST/$chip/.ok")" = "$sum" ]; then echo "$chip: đã có"; continue; fi
  echo "$chip: tải $file"
  curl -fsSL --retry 3 -o "$DEST/$file" "$BASE/$path/$file"
  echo "$sum  $DEST/$file" | sha256sum -c --quiet - || { echo "$chip: SAI SHA-256, bỏ" >&2; rm -f "$DEST/$file"; exit 1; }
  rm -rf "${DEST:?}/$chip"; mkdir -p "$DEST/$chip"
  case "$file" in
    *.zst) tar --zstd -xf "$DEST/$file" -C "$DEST/$chip" ;;
    *.xz)  tar -xJf "$DEST/$file" -C "$DEST/$chip" ;;
  esac
  rm -f "$DEST/$file"
  echo "$sum" > "$DEST/$chip/.ok"
done

# In đường dẫn gcc của từng chip (build.sh dùng)
for chip in arm mips mipsel x86; do
  gcc="$(find "$DEST/$chip" -path '*toolchain-*/bin/*-openwrt-linux-*gcc' -type f 2>/dev/null | head -1)"
  [ -n "$gcc" ] || gcc="$(find "$DEST/$chip" -path '*toolchain-*/bin/*-openwrt-linux-*gcc' 2>/dev/null | head -1)"
  echo "$chip: ${gcc:-KHÔNG THẤY gcc}"
done
