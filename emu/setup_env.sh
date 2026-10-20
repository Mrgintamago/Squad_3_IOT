#!/usr/bin/env bash
# Cài môi trường giả lập giống CIC cho Linux và WSL2 (Ubuntu/Debian):
# QEMU + trình biên dịch chéo 4 kiến trúc + toolchain OpenWrt cho MIPS/MIPSEL
# + giải nén image CIC từ emu/cic_images/. Hướng dẫn: emu/README.md; chi tiết kỹ thuật: docs/research_notes/Phát hiện mã độc IoT bằng C/iot_emulation_kiem_chung.md.
#
# Chạy:  bash emu/setup_env.sh                    (chạy bằng user thường, script tự xin sudo khi cần)
#        bash emu/setup_env.sh --platform wsl2    (bỏ qua menu; setup_windows.ps1 gọi kiểu này)
set -euo pipefail

EMU_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
IMG_SRC="$EMU_DIR/cic_images"   # image.zip của CIC (có trên git)
VM_DIR="$EMU_DIR/vm"            # image đã giải nén (không lên git)
TC_DIR="$EMU_DIR/toolchains"    # toolchain OpenWrt (không lên git)
ENV_FILE="$EMU_DIR/env.sh"      # biến môi trường sinh ra sau khi cài
RUN_DIR="$EMU_DIR/run"          # bản sao root.ext4 + pcap mỗi lần chạy máy ảo (không lên git)
SUMMARY_FILE="$EMU_DIR/setup_summary.md"  # hướng dẫn riêng cho máy này, sinh sau khi cài
LOG_FILE="$EMU_DIR/setup_env.log"
NEED_FREE_MB=2500               # ~600 MB image + ~500 MB toolchain + gói apt + dư

OWRT_VER="24.10.8"
OWRT_URL="https://downloads.openwrt.org/releases/$OWRT_VER/targets/malta"
declare -A TC_SHA=(
  [le]="a78ef1e62ef38a504ba6566cc93acb33aacfc63813a947f1ee2d0a74ffc5f2a9"
  [be]="6c61707645a0c1a49a6e4e3263d1c169273286c6b6d931e2dd11eef739bb1b2a"
)
declare -A IMG_SHA=(
  [ARM]="1775e3285b3975dd6fe12ab17047fb2270b65a0876037028e3975917d66d7095"
  [MIPS]="0aa4928e2c35dcf986443cfe58bd48525f0a68fde8d2366ebdf7d6eaaa6733a6"
  [MIPSEL]="56de03fbea56754bb692746a4b584afd52dec2731f061d88cfa30bafa4f9674b"
  [x86]="cea13867521ba8dd2ab916c1c9434f7d25a9ac33fac8a687dd15eaddbffa0055"
)
ARCHS=(ARM MIPS MIPSEL x86)

# Ubuntu 24.04 đã thử. Cài QEMU KÈM gói khuyến nghị: thiếu seabios/ipxe-qemu
# thì QEMU báo "failed to find romfile" (xem docs/research_notes/Phát hiện mã độc IoT bằng C/iot_emulation_kiem_chung.md, Q5).
APT_PKGS=(
  qemu-system-arm qemu-system-mips qemu-system-x86 qemu-utils qemu-user-static
  gcc-arm-linux-gnueabihf gcc-i686-linux-gnu
  tshark iproute2 iptables e2fsprogs file unzip zstd curl ca-certificates
)

SUDO=""
PLATFORM=""       # linux | wsl2
TSHARK_NONROOT="false"
DO_BOOT_TEST="no"
DO_DOCKER="no"          # cài Docker Engine (gói docker.io của Ubuntu)
DOCKER_GROUP="no"       # thêm user vào nhóm docker
SELFTEST_RESULT=""      # ghi vào setup_summary.md
BOOT_RESULT=""

# ---------------------------------------------------------------- tiện ích
say()  { printf '%s\n' "$*" | tee -a "$LOG_FILE"; }
warn() { printf '\n[LƯU Ý] %s\n' "$*" | tee -a "$LOG_FILE"; }
die()  { printf '\n[LỖI] %s\n' "$*" | tee -a "$LOG_FILE" >&2; exit 1; }
step() { printf '\n==== %s ====\n' "$*" | tee -a "$LOG_FILE"; }

# ask_yn "câu hỏi" y|n  -> 0 nếu trả lời có. Mặc định dùng khi bấm Enter.
ask_yn() {
  local q="$1" def="${2:-n}" hint ans
  [ "$def" = "y" ] && hint="[Y/n]" || hint="[y/N]"
  while true; do
    read -r -p "$q $hint " ans || die "Không đọc được câu trả lời (stdin đã đóng)."
    ans="${ans:-$def}"
    case "${ans,,}" in
      y|yes|c|co|có) return 0 ;;
      n|no|k|khong|không) return 1 ;;
      *) echo "Gõ y (có) hoặc n (không)." ;;
    esac
  done
}

# Dừng nếu người dùng không đồng ý tiếp tục sau một lưu ý.
confirm_or_exit() { ask_yn "$1 Tiếp tục?" "${2:-n}" || { say "Đã dừng theo lựa chọn của bạn."; exit 0; }; }

is_wsl() { grep -qi microsoft /proc/sys/kernel/osrelease 2>/dev/null || [ -n "${WSL_DISTRO_NAME:-}" ]; }

# ---------------------------------------------------------------- menu
choose_platform() {
  cat <<'EOF'

Cài môi trường giả lập IoT giống CIC-YNU-IoTMal 2026
  0) Thoát
  1) Linux (Ubuntu/Debian cài trực tiếp)
  2) WSL2 trên Windows (Ubuntu trong WSL2)
EOF
  while true; do
    read -r -p "Chọn 0/1/2: " c || die "Không đọc được lựa chọn."
    case "$c" in
      0) say "Thoát."; exit 0 ;;
      1) PLATFORM="linux"; break ;;
      2) PLATFORM="wsl2"; break ;;
      *) echo "Chỉ nhận 0, 1 hoặc 2." ;;
    esac
  done
  say "Đã chọn: $PLATFORM"
}

# ---------------------------------------------------------------- kiểm tra
check_privileges() {
  step "Kiểm tra quyền"
  if [ "$EUID" -eq 0 ]; then
    if [ -n "${SUDO_USER:-}" ]; then
      warn "Script đang chạy bằng sudo. File giải nén (vm/, toolchains/) sẽ thuộc root, user $SUDO_USER sau này sửa/xoá phải dùng sudo. Nên thoát rồi chạy lại KHÔNG có sudo: bash emu/setup_env.sh"
      confirm_or_exit "Vẫn chạy bằng root?"
    else
      say "Đang chạy bằng root, không cần sudo."
    fi
    SUDO=""
    return
  fi
  command -v sudo >/dev/null 2>&1 || die "Không có quyền root và máy không có sudo.
Cần quyền root để: cài gói apt (${APT_PKGS[*]}).
Cách xử lý: nhờ admin cài các gói trên, hoặc chạy 'su -' rồi chạy lại script bằng root."
  local why="cài gói apt"
  [ "$TSHARK_NONROOT" = "true" ] && why="$why, thêm user vào nhóm wireshark"
  [ "$DO_DOCKER" = "yes" ] && why="$why, cài và bật dịch vụ Docker"
  [ "$DOCKER_GROUP" = "yes" ] && why="$why, thêm user vào nhóm docker"
  [ "$DO_DOCKER" = "yes" ] && [ "$PLATFORM" = "wsl2" ] && [ "$(ps -p 1 -o comm= 2>/dev/null)" != "systemd" ] && why="$why, bật systemd trong /etc/wsl.conf"
  say "Cần quyền sudo cho các việc: $why."
  say "Những việc khác (tải toolchain, giải nén image, chạy thử) chạy bằng user $(id -un), không cần sudo."
  if sudo -n true 2>/dev/null; then
    say "sudo dùng được không cần mật khẩu."
  elif ! id -nG | grep -qw -E 'sudo|admin|wheel'; then
    die "User $(id -un) không thuộc nhóm sudo nên không cài được gói.
Cách xử lý: nhờ admin chạy 'usermod -aG sudo $(id -un)', đăng nhập lại (WSL2: wsl --shutdown), rồi chạy lại script.
Hoặc nhờ admin cài trước các gói: ${APT_PKGS[*]}"
  else
    confirm_or_exit "Script sẽ hỏi mật khẩu sudo của bạn." "y"
    sudo -v || die "Không lấy được quyền sudo (sai mật khẩu hoặc user không thuộc nhóm sudo).
Cách xử lý: nhờ admin chạy 'usermod -aG sudo $(id -un)', đăng nhập lại, rồi chạy lại script."
  fi
  SUDO="sudo"
}

check_platform() {
  step "Kiểm tra hệ điều hành"
  if is_wsl && [ "$PLATFORM" = "linux" ]; then
    warn "Máy này là WSL, nhưng bạn chọn 1 (Linux)."
    if ask_yn "Đổi sang 2 (WSL2)?" "y"; then PLATFORM="wsl2"; fi
  elif ! is_wsl && [ "$PLATFORM" = "wsl2" ]; then
    warn "Không thấy dấu hiệu WSL (không có 'microsoft' trong kernel, không có WSL_DISTRO_NAME), nhưng bạn chọn 2 (WSL2)."
    if ask_yn "Đổi sang 1 (Linux)?" "y"; then PLATFORM="linux"; fi
  fi

  [ -r /etc/os-release ] || die "Không có /etc/os-release, không xác định được bản Linux."
  # shellcheck disable=SC1091
  . /etc/os-release
  command -v apt-get >/dev/null 2>&1 || die "Script chỉ hỗ trợ Ubuntu/Debian (cần apt-get). Máy này: ${PRETTY_NAME:-không rõ}."
  say "Hệ điều hành: ${PRETTY_NAME:-không rõ}, kernel $(uname -r), kiến trúc $(uname -m)."
  if [ "${ID:-}" != "ubuntu" ] || [ "${VERSION_ID:-}" != "24.04" ]; then
    warn "Script mới được thử trên Ubuntu 24.04. Bản khác có thể khác tên gói hoặc phiên bản QEMU."
    confirm_or_exit "Cài trên ${PRETTY_NAME:-bản này}?"
  fi
  if [ "$(uname -m)" != "x86_64" ]; then
    warn "Toolchain OpenWrt chỉ có bản cho máy x86_64; máy này là $(uname -m). Bước toolchain MIPS/MIPSEL sẽ không chạy được."
    confirm_or_exit "Cài phần còn lại?"
  fi
}

check_wsl2() {
  step "Lưu ý riêng cho WSL2"
  if [ -r /proc/version ] && grep -qi "microsoft" /proc/version && ! grep -qi "WSL2" /proc/version && [ ! -d /run/WSL ]; then
    warn "Có vẻ đây là WSL1. QEMU full-system cần WSL2. Kiểm tra trong PowerShell: wsl -l -v (cột VERSION phải là 2); đổi bằng: wsl --set-version <tên-distro> 2"
    confirm_or_exit "Vẫn cài?"
  fi
  case "$EMU_DIR" in
    /mnt/[a-z]/*)
      warn "Repo đang nằm trên ổ Windows ($EMU_DIR). Đọc/ghi root.ext4 qua /mnt/c rất chậm và có thể lỗi quyền file.
Nên clone repo vào thư mục Linux, ví dụ: cd ~ && git clone https://github.com/Mrgintamago/Squad_3_IOT.git"
      confirm_or_exit "Vẫn cài ở đây?"
      ;;
  esac
  if [ ! -e /dev/net/tun ]; then
    warn "Không thấy /dev/net/tun. Cài đặt vẫn xong, nhưng sau này không tạo được card tap0 như CIC; dùng mạng '-netdev user' + filter-dump thay thế."
  fi
  if [ "$(ps -p 1 -o comm= 2>/dev/null)" != "systemd" ]; then
    warn "WSL2 đang chạy không có systemd. Nếu chọn cài Docker Engine, script sẽ bật systemd trong /etc/wsl.conf; cần 'wsl --shutdown' rồi mở lại Ubuntu."
  fi
}

check_linux() {
  step "Lưu ý riêng cho Linux"
  if [ ! -e /dev/net/tun ]; then
    warn "Không thấy /dev/net/tun (module tun chưa nạp?). Cần cho card tap0 như CIC, không cần cho cài đặt. Thử: sudo modprobe tun"
  fi
  say "Không cần KVM: QEMU giả lập ARM/MIPS bằng phần mềm (TCG) dù máy có KVM hay không."
}

check_disk() {
  local free_mb
  free_mb=$(df -Pm "$EMU_DIR" | awk 'NR==2 {print $4}')
  say "Dung lượng trống tại $EMU_DIR: ${free_mb} MB (cần khoảng ${NEED_FREE_MB} MB)."
  if [ "${free_mb:-0}" -lt "$NEED_FREE_MB" ]; then
    warn "Có thể không đủ chỗ."
    confirm_or_exit "Vẫn cài?"
  fi
}

# Docker có sẵn chưa, và là Docker Desktop (Windows) hay Docker Engine cài trong distro.
docker_kind() {
  command -v docker >/dev/null 2>&1 || { echo "none"; return; }
  local os
  os=$(docker info --format '{{.OperatingSystem}}' 2>/dev/null || true)
  case "$os" in
    *"Docker Desktop"*) echo "desktop" ;;
    "") echo "cli-only" ;;      # có lệnh docker nhưng daemon chưa chạy / không có quyền
    *) echo "engine" ;;
  esac
}

ask_docker() {
  say ""
  say "Docker: dùng để chạy nguyên sandbox của CIC (docker compose) hoặc chạy QEMU trong container."
  say "Không bắt buộc cho việc giả lập (QEMU chạy thẳng trong $PLATFORM là đủ)."
  case "$(docker_kind)" in
    desktop) say "Đã có Docker Desktop (WSL integration). Không cài thêm Docker Engine để tránh xung đột."; return ;;
    engine)  say "Đã có Docker Engine: $(docker --version 2>/dev/null)."; return ;;
    cli-only)
      warn "Có lệnh docker nhưng không kết nối được daemon (chưa chạy, hoặc user chưa thuộc nhóm docker). Script không cài đè; kiểm tra: sudo systemctl status docker"
      return ;;
  esac
  if [ "$PLATFORM" = "wsl2" ] && [ -e "/mnt/c/Program Files/Docker/Docker/Docker Desktop.exe" ]; then
    warn "Windows đã cài Docker Desktop nhưng distro này chưa thấy lệnh docker: chưa bật WSL integration.
Nên dùng Docker Desktop: mở Docker Desktop > Settings > Resources > WSL integration > bật distro '${WSL_DISTRO_NAME:-Ubuntu}' > Apply & restart.
Cài thêm Docker Engine trong distro sẽ thành 2 Docker chạy song song, dễ nhầm."
    ask_yn "Vẫn cài Docker Engine trong distro này?" "n" || return 0
  fi
  if [ "$PLATFORM" = "wsl2" ]; then
    say "Cách cài trong WSL2: Docker Engine (gói docker.io của Ubuntu) chạy BÊN TRONG distro WSL2 này, quản lý bằng systemd."
    say "Khác Docker Desktop: Docker Desktop cài trên Windows, có giao diện, dùng chung cho mọi distro; Docker Engine trong WSL2 chỉ dùng trong distro này, không cần cài gì trên Windows."
  fi
  if ask_yn "Cài Docker Engine (docker.io)?" "n"; then
    DO_DOCKER="yes"
    warn "Thành viên nhóm docker có quyền tương đương root trên máy này (chạy container --privileged)."
    if [ "$EUID" -ne 0 ] && ask_yn "Thêm user $(id -un) vào nhóm docker để chạy docker không cần sudo?" "n"; then
      DOCKER_GROUP="yes"
    fi
  fi
}

ask_options() {
  step "Các lựa chọn trước khi cài"
  say "tshark (bắt gói như CIC) mặc định chỉ root bắt gói được."
  if ask_yn "Cho user $(id -un) bắt gói không cần sudo (thêm vào nhóm wireshark, cần đăng nhập lại)?" "n"; then
    TSHARK_NONROOT="true"
  fi
  say "Sau khi cài có thể khởi động thử 4 image CIC (khoảng 2-4 phút)."
  if ask_yn "Khởi động thử 4 image sau khi cài?" "y"; then DO_BOOT_TEST="yes"; fi
  ask_docker
}

show_plan() {
  step "Kế hoạch cài đặt"
  cat <<EOF | tee -a "$LOG_FILE"
Nền tảng          : $PLATFORM
1. Gói apt        : ${APT_PKGS[*]}
2. Image CIC      : kiểm SHA-256 4 file emu/cic_images/*/image.zip, giải nén vào emu/vm/ (~600 MB)
3. Toolchain      : tải OpenWrt $OWRT_VER malta-le và malta-be từ downloads.openwrt.org (~82 MB),
                    kiểm SHA-256, giải nén vào emu/toolchains/ (~500 MB)
4. Chạy thử       : biên dịch 1 chương trình C cho 4 kiến trúc, chạy bằng qemu-user
5. Khởi động thử  : $DO_BOOT_TEST
   Docker Engine  : $DO_DOCKER (thêm vào nhóm docker: $DOCKER_GROUP)
6. Ghi            : emu/env.sh (biến CC_ARM, CC_MIPS, CC_MIPSEL, CC_X86...), log ở emu/setup_env.log
tshark không cần sudo: $TSHARK_NONROOT
EOF
  confirm_or_exit "Bắt đầu cài?" "y"
}

# ---------------------------------------------------------------- cài đặt
install_apt() {
  step "1/6 Cài gói apt"
  local nonroot="$TSHARK_NONROOT"
  echo "wireshark-common wireshark-common/install-setuid boolean $nonroot" | $SUDO debconf-set-selections
  $SUDO env DEBIAN_FRONTEND=noninteractive apt-get update -qq
  $SUDO env DEBIAN_FRONTEND=noninteractive apt-get install -y -q "${APT_PKGS[@]}" >>"$LOG_FILE" 2>&1 \
    || die "apt-get install lỗi, xem $LOG_FILE"
  if [ "$nonroot" = "true" ] && [ "$EUID" -ne 0 ]; then
    $SUDO usermod -aG wireshark "$(id -un)"
    warn "Đã thêm $(id -un) vào nhóm wireshark. Cần đăng nhập lại (WSL2: chạy 'wsl --shutdown' trong PowerShell rồi mở lại) mới có hiệu lực."
  fi
  say "QEMU: $(qemu-system-mipsel --version | head -1)"
}

extract_images() {
  step "2/6 Kiểm tra và giải nén image CIC"
  local a zip got
  for a in "${ARCHS[@]}"; do
    zip="$IMG_SRC/$a/image.zip"
    [ -f "$zip" ] || die "Thiếu $zip. Chạy 'git pull' để lấy emu/cic_images/."
    got=$(sha256sum "$zip" | awk '{print $1}')
    [ "$got" = "${IMG_SHA[$a]}" ] || die "SHA-256 của $zip không khớp (file hỏng hoặc bị sửa). Chạy lại: git checkout -- emu/cic_images"
    if [ -f "$VM_DIR/$a/image/root.ext4" ]; then
      say "$a: đã giải nén từ trước, bỏ qua."
      continue
    fi
    mkdir -p "$VM_DIR/$a"
    unzip -q -o "$zip" -d "$VM_DIR/$a"
    # Bản gốc chỉ đọc: mỗi lần chạy máy ảo phải chép ra bản sao (máy ảo ghi vào đĩa).
    chmod a-w "$VM_DIR/$a/image/root.ext4"
    say "$a: OK -> $VM_DIR/$a/image/"
  done
}

install_toolchains() {
  step "3/6 Toolchain OpenWrt $OWRT_VER cho MIPS/MIPSEL"
  if [ "$(uname -m)" != "x86_64" ]; then warn "Bỏ qua (máy không phải x86_64)."; return; fi
  mkdir -p "$TC_DIR/download"
  local e f got
  for e in le be; do
    f="openwrt-toolchain-$OWRT_VER-malta-${e}_gcc-13.3.0_musl.Linux-x86_64"
    if [ -d "$TC_DIR/$f" ]; then say "malta-$e: đã có, bỏ qua."; continue; fi
    if [ ! -f "$TC_DIR/download/$f.tar.zst" ]; then
      say "Tải $f.tar.zst ..."
      curl -fL --retry 3 --progress-bar -o "$TC_DIR/download/$f.tar.zst.part" "$OWRT_URL/$e/$f.tar.zst" \
        || die "Tải lỗi. Kiểm tra mạng tới downloads.openwrt.org."
      mv "$TC_DIR/download/$f.tar.zst.part" "$TC_DIR/download/$f.tar.zst"
    fi
    got=$(sha256sum "$TC_DIR/download/$f.tar.zst" | awk '{print $1}')
    if [ "$got" != "${TC_SHA[$e]}" ]; then
      rm -f "$TC_DIR/download/$f.tar.zst"
      die "SHA-256 toolchain malta-$e không khớp, đã xoá file tải về. Chạy lại script."
    fi
    tar --zstd -xf "$TC_DIR/download/$f.tar.zst" -C "$TC_DIR"
    say "malta-$e: OK"
  done
}

write_env() {
  local le be
  le=$(ls -d "$TC_DIR"/openwrt-toolchain-*-malta-le_*/toolchain-mipsel_24kc_* 2>/dev/null | head -1 || true)
  be=$(ls -d "$TC_DIR"/openwrt-toolchain-*-malta-be_*/toolchain-mips_24kc_* 2>/dev/null | head -1 || true)
  cat > "$ENV_FILE" <<EOF
# Sinh bởi emu/setup_env.sh. Dùng: source emu/env.sh
export EMU_VM_DIR="$VM_DIR"
# Toolchain OpenWrt cần STAGING_DIR, không có thì in cảnh báo (vẫn biên dịch được).
export STAGING_DIR="$TC_DIR"
export CC_ARM="arm-linux-gnueabihf-gcc"
export CC_X86="i686-linux-gnu-gcc"
export CC_MIPS="${be:+$be/bin/}mips-openwrt-linux-musl-gcc"
export CC_MIPSEL="${le:+$le/bin/}mipsel-openwrt-linux-musl-gcc"
# Chạy thử nhanh bằng qemu-user. MIPS PHẢI có -cpu 24Kc (CPU của image CIC, không FPU).
export RUN_ARM="qemu-arm-static -cpu cortex-a15"
export RUN_X86="qemu-i386-static"
export RUN_MIPS="qemu-mips-static -cpu 24Kc"
export RUN_MIPSEL="qemu-mipsel-static -cpu 24Kc"
EOF
  say "Đã ghi $ENV_FILE"
}

self_test() {
  step "4/6 Chạy thử biên dịch chéo + qemu-user"
  write_env
  # shellcheck disable=SC1090
  . "$ENV_FILE"
  local tmp a cc run out ref ok=0
  tmp=$(mktemp -d)
  cat > "$tmp/t.c" <<'EOF'
#include <stdio.h>
#include <math.h>
int main(void){ /* softmax 7 lớp, giống bước cuối của LightGBM */
  double z[7]={2.5,-1.0,0.3,4.2,-3.3,1.1,0.0}, m=z[0], s=0, p[7]; int i, b=0; unsigned x=1;
  for(i=1;i<7;i++) if(z[i]>m) m=z[i];
  for(i=0;i<7;i++){ p[i]=exp(z[i]-m); s+=p[i]; }
  for(i=0;i<7;i++){ p[i]/=s; if(p[i]>p[b]) b=i; }
  printf("%s argmax=%d p=%.17g\n", *(unsigned char*)&x ? "LE" : "BE", b, p[b]);
  return 0; }
EOF
  ref=$(cc -O2 "$tmp/t.c" -o "$tmp/host" -lm 2>/dev/null && "$tmp/host" | cut -d' ' -f2- || echo "")
  printf '%-7s %-9s %s\n' "Arch" "Size" "Kết quả" | tee -a "$LOG_FILE"
  for a in ARM MIPS MIPSEL X86; do
    cc="CC_$a"; run="RUN_$a"
    if ! command -v "${!cc}" >/dev/null 2>&1; then
      printf '%-7s %-9s %s\n' "$a" "-" "THIẾU trình biên dịch ${!cc}" | tee -a "$LOG_FILE"; ok=1; continue
    fi
    if ! "${!cc}" -static -O2 "$tmp/t.c" -o "$tmp/t_$a" -lm >>"$LOG_FILE" 2>&1; then
      printf '%-7s %-9s %s\n' "$a" "-" "LỖI biên dịch (xem log)" | tee -a "$LOG_FILE"; ok=1; continue
    fi
    # shellcheck disable=SC2086
    out=$(${!run} "$tmp/t_$a" 2>&1 || true)
    printf '%-7s %-9s %s\n' "$a" "$(( $(stat -c %s "$tmp/t_$a") / 1024 )) KB" "$out" | tee -a "$LOG_FILE"
    if [ -n "$ref" ] && [ "$(echo "$out" | cut -d' ' -f2-)" != "$ref" ]; then ok=1; fi
  done
  rm -rf "$tmp"
  if [ "$ok" -eq 0 ]; then
    SELFTEST_RESULT="OK: ARM, MIPS, MIPSEL, x86 cho cùng kết quả softmax với laptop"
    say "Chạy thử OK: 4 kiến trúc cho cùng kết quả với máy chủ."
  else
    SELFTEST_RESULT="CÓ LỖI, xem emu/setup_env.log"
    warn "Có kiến trúc lỗi hoặc kết quả khác máy chủ, xem $LOG_FILE."
  fi
}

# Khởi động image tới dấu nhắc console rồi tắt (chỉ kiểm tra khởi động).
boot_one() {
  local a="$1" dir="$VM_DIR/$1/image" tmp log k r cmd t0 waited=0 pid
  tmp=$(mktemp -d); log="$tmp/console.log"; r="$tmp/root.ext4"
  cp "$dir/root.ext4" "$r"; chmod u+w "$r"
  e2fsck -fy "$r" >/dev/null 2>&1 || true   # 3 image có cờ needs_recovery
  local net="-netdev user,id=n0" out="-display none -monitor none -serial file:$log"
  case "$a" in
    ARM)    k="$dir/zImage"
            cmd="qemu-system-arm -M virt-2.9 -kernel $k -no-reboot $out -device virtio-net-pci $net -device virtio-net-pci,netdev=n0 -drive file=$r,if=virtio,format=raw -append root=/dev/vda" ;;
    MIPS)   cmd="qemu-system-mips -M malta -kernel $dir/vmlinux -hda $r -append root=/dev/sda $out -no-reboot -device pcnet,netdev=n0 $net" ;;
    MIPSEL) cmd="qemu-system-mipsel -m 512 -kernel $dir/vmlinux -hda $r -append root=/dev/sda $out -no-reboot -device pcnet,netdev=n0 $net" ;;
    x86)    cmd="qemu-system-i386 -m 512 -kernel $dir/vmlinux -hda $r -append root=/dev/sda $out -no-reboot -device pcnet,netdev=n0 $net" ;;
  esac
  t0=$(date +%s)
  # shellcheck disable=SC2086
  $cmd >>"$LOG_FILE" 2>&1 &
  pid=$!
  while [ "$waited" -lt 180 ]; do
    if grep -q "Please press Enter to activate this console" "$log" 2>/dev/null; then break; fi
    kill -0 "$pid" 2>/dev/null || break
    sleep 2; waited=$(( $(date +%s) - t0 ))
  done
  kill "$pid" 2>/dev/null || true; wait "$pid" 2>/dev/null || true
  if grep -q "Please press Enter to activate this console" "$log" 2>/dev/null; then
    say "$a: khởi động OK sau ~${waited}s"
    BOOT_RESULT="${BOOT_RESULT:+$BOOT_RESULT, }$a OK (${waited}s)"
  else
    BOOT_RESULT="${BOOT_RESULT:+$BOOT_RESULT, }$a LỖI"
    warn "$a: KHÔNG tới được dấu nhắc console sau ${waited}s. 20 dòng cuối console:"
    tail -20 "$log" 2>/dev/null | tee -a "$LOG_FILE" || true
  fi
  rm -rf "$tmp"
}

boot_test() {
  step "5/6 Khởi động thử 4 image CIC"
  if [ "$DO_BOOT_TEST" != "yes" ]; then say "Bỏ qua theo lựa chọn."; return; fi
  local a
  for a in "${ARCHS[@]}"; do boot_one "$a"; done
}

install_docker() {
  step "Docker Engine (tuỳ chọn)"
  if [ "$DO_DOCKER" != "yes" ]; then say "Bỏ qua."; return; fi
  $SUDO env DEBIAN_FRONTEND=noninteractive apt-get install -y -q docker.io >>"$LOG_FILE" 2>&1 \
    || die "Cài docker.io lỗi, xem $LOG_FILE"
  if [ "$(ps -p 1 -o comm= 2>/dev/null)" = "systemd" ]; then
    $SUDO systemctl enable --now docker >>"$LOG_FILE" 2>&1 || warn "Không bật được dịch vụ docker, thử: sudo systemctl start docker"
  elif [ "$PLATFORM" = "wsl2" ]; then
    if ! grep -qs '^systemd *= *true' /etc/wsl.conf; then
      printf '\n[boot]\nsystemd=true\n' | $SUDO tee -a /etc/wsl.conf >/dev/null
    fi
    warn "Đã bật systemd trong /etc/wsl.conf. Trong PowerShell chạy: wsl --shutdown, mở lại Ubuntu thì Docker tự chạy."
  else
    $SUDO service docker start >>"$LOG_FILE" 2>&1 || warn "Không bật được dịch vụ docker (máy không dùng systemd)."
  fi
  if [ "$DOCKER_GROUP" = "yes" ]; then
    $SUDO usermod -aG docker "$(id -un)"
    warn "Đã thêm $(id -un) vào nhóm docker. Cần đăng nhập lại (WSL2: wsl --shutdown) mới có hiệu lực."
  fi
  say "Docker: $(docker --version 2>/dev/null || echo 'đã cài, mở terminal mới để dùng')"
}

ver() { "$@" 2>/dev/null | head -1 || echo "không có"; }

# Sinh emu/setup_summary.md cho máy này: cài để làm gì, dùng thế nào, đọc kết quả ra sao.
write_summary() {
  local repo commit a os tun_ok
  repo="$(cd "$EMU_DIR/.." && pwd)"
  commit=$(git -C "$repo" rev-parse --short HEAD 2>/dev/null || echo "không rõ")
  os=$(. /etc/os-release && echo "$PRETTY_NAME")
  tun_ok="không"
  [ -r /dev/net/tun ] && [ -w /dev/net/tun ] && tun_ok="có"
  # shellcheck disable=SC1090
  [ -f "$ENV_FILE" ] && . "$ENV_FILE"
  {
    cat <<MD
# Môi trường giả lập OpenWrt (máy biên / thiết bị IoT) trên máy này

Sinh tự động bởi \`emu/setup_env.sh\` lúc $(date '+%Y-%m-%d %H:%M:%S'), repo \`$repo\` (commit \`$commit\`).
File riêng cho máy này, không đưa lên git; chạy lại script thì file được ghi lại.

## 1. Cài để làm gì

4 máy ảo giống hệt máy ảo nhóm CIC dùng để tạo dataset CIC-YNU-IoTMal 2026: cùng hệ điều hành OpenWrt
(của router), cùng 4 loại chip ARM, MIPS, MIPSEL, x86 (ứng với 4 thư mục \`dataset/arm, mips, mipsel, x86\`),
cùng lệnh QEMU, cùng cách nối mạng. Cùng một máy ảo dùng cho 2 vai (xem \`emu/README.md\`):

- **máy biên (router)**, vai chính của đồ án: chạy \`detectord\` (C), nhận dữ liệu từ \`replay_feeder.py\`
  trên laptop qua cổng 9000 (mục 3.5); đo thời gian chạy trên đúng loại chip ARM/MIPS;
- **thiết bị IoT giống CIC**, khi cần thu thêm dữ liệu: ghi hành vi của một chương trình bằng đúng 3 công cụ CIC
  đã dùng: \`strace\` (lệnh gọi hệ điều hành), \`sar\` (CPU, RAM, ổ đĩa, mạng mỗi giây), \`tshark\` (gói tin
  mạng). 3 thứ này là nguồn của \`strace.parquet\`, \`sar.parquet\`, \`pcap.parquet\` trong \`dataset/\`.

## 2. Đã cài gì, kết quả kiểm tra lúc cài

| Thứ | Ở đâu | Kết quả kiểm tra |
|---|---|---|
| QEMU (giả lập máy) | gói hệ thống | $(ver qemu-system-mipsel --version) |
| 4 máy ảo của CIC | \`emu/vm/<ARCH>/image/\` | Khởi động thử: ${BOOT_RESULT:-không chạy} |
| Trình biên dịch cho 4 chip | ARM, x86: gcc Ubuntu; MIPS, MIPSEL: \`emu/toolchains/\` (OpenWrt $OWRT_VER) | ${SELFTEST_RESULT:-chưa chạy} |
| tshark (ghi gói tin) | gói hệ thống | $(ver tshark --version) |
| Docker | gói hệ thống | $(ver docker --version) |
| Quyền mở \`/dev/net/tun\` (cần cho mạng cách A, mục 3.2) | | $tun_ok |

Nền tảng: $PLATFORM$(is_wsl && echo " (distro WSL: ${WSL_DISTRO_NAME:-không rõ})"), $os.

MIPS và MIPSEL phải dùng trình biên dịch riêng trong \`emu/toolchains/\`: chip 24Kc của 2 máy ảo này không có
bộ tính số thực, file biên dịch bằng gcc thường của Ubuntu chạy sẽ báo \`Illegal instruction\`.

## 3. Dùng thế nào

### 3.1 Biên dịch một chương trình C và chạy thử nhanh (không cần bật máy ảo)

\`\`\`bash
cd $repo
source emu/env.sh                                    # mỗi terminal mới chạy 1 lần
\$CC_MIPSEL -static -O2 prog.c -o prog_mipsel -lm      # biên dịch cho chip MIPSEL
\$RUN_MIPSEL ./prog_mipsel                              # chạy thử ngay trên laptop
# Chip khác: \$CC_ARM/\$RUN_ARM, \$CC_MIPS/\$RUN_MIPS, \$CC_X86/\$RUN_X86
\`\`\`

Cách này chỉ để biết file chạy đúng chưa. Muốn đo thời gian hoặc ghi hành vi thì bật máy ảo (3.2).

### 3.2 Bật máy ảo

Mạng giống CIC: máy ảo ra được Internet qua NAT (bên CIC là NAT của container Docker, ở đây là NAT của
laptop), IP trong dải \`192.168.40.0/24\`, DNS \`8.8.8.8\`. Chỉ chạy chương trình lành tính; nếu ai chạy mẫu mã
độc thật thì phải bỏ bước NAT để máy ảo không ra ngoài.

2 cách nối mạng, khác nhau ở cách ghi gói tin:

- **Cách A, giống CIC**: card mạng ảo \`tap0\` + NAT + \`tshark\`. Cần sudo để tạo.
- **Cách B, dự phòng** (không có sudo, hoặc mục 2 ghi "không" ở dòng \`/dev/net/tun\`): mạng NAT có sẵn của QEMU,
  QEMU tự ghi gói tin. Gói tin nhỏ bị đệm lên 60 byte nên kích thước gói lệch nhẹ so với dataset; \`ping\` ra
  ngoài không chạy (TCP/UDP vẫn chạy). Cổng 9000 của laptop được chuyển vào máy ảo cho \`detectord\` (mục 3.5),
  nên mỗi lúc chỉ bật được 1 máy ảo cách B.

Cách A, làm 1 lần sau mỗi lần khởi động lại máy (WSL2: sau mỗi \`wsl --shutdown\`):

\`\`\`bash
sudo ip tuntap add dev tap0 mode tap user \$(id -un)   # card mạng ảo tap0, thuộc user này
sudo ip addr add 192.168.40.1/24 dev tap0              # laptop là 192.168.40.1 (gateway của máy ảo)
sudo ip link set tap0 up
sudo sysctl -w net.ipv4.ip_forward=1                   # cho máy ảo ra Internet qua laptop (NAT)
sudo iptables -t nat -A POSTROUTING -s 192.168.40.0/24 ! -o tap0 -j MASQUERADE
sudo iptables -I FORWARD -i tap0 -j ACCEPT
sudo iptables -I FORWARD -o tap0 -m conntrack --ctstate RELATED,ESTABLISHED -j ACCEPT
# Terminal thứ 2, bật trước khi bật máy ảo, ghi gói tin (như CIC):
sudo tshark -i tap0 -w $RUN_DIR/<ARCH>/network.pcapng
\`\`\`

Gỡ: \`sudo iptables -t nat -D POSTROUTING -s 192.168.40.0/24 ! -o tap0 -j MASQUERADE\`,
\`sudo iptables -D FORWARD -i tap0 -j ACCEPT\`,
\`sudo iptables -D FORWARD -o tap0 -m conntrack --ctstate RELATED,ESTABLISHED -j ACCEPT\`, \`sudo ip link del tap0\`.

Bật máy ảo bằng \`emu/run_vm.sh\`. Máy ảo ghi vào ổ đĩa nên script chạy trên bản sao trong \`emu/run/<ARCH>/\`
(bản gốc trong \`emu/vm/\` để chỉ đọc) và tự sửa cờ "chưa tắt sạch" có sẵn trong 3 image:

\`\`\`bash
bash emu/run_vm.sh MIPSEL prepare        # tạo bản sao ổ đĩa sạch (xoá bản cũ), làm khi muốn về trạng thái ban đầu
bash emu/run_vm.sh MIPSEL tap            # cách A (tạo tap0 trước)
bash emu/run_vm.sh MIPSEL dump           # cách B, gói tin ghi vào emu/run/MIPSEL/network.pcap
bash emu/run_vm.sh MIPSEL tap --print    # chỉ in lệnh QEMU đầy đủ (giống lệnh CIC), không chạy
# Chip khác: ARM, MIPS, x86
\`\`\`

\`tap\`/\`dump\` dùng bản sao đang có (giữ file đã chép vào ở mục 3.4); chưa có thì tự tạo.

### 3.3 Trong máy ảo

\`\`\`sh
# 1. Thấy "Please press Enter to activate this console." thì bấm Enter.
# 2. Chờ ~30 giây cho mạng lên, đặt IP như CIC (ARM: thay br-lan bằng eth1;
#    ARM cách B: eth1 tự nhận 10.0.2.15 qua DHCP nên lệnh ip addr báo "File exists", bỏ qua):
ip addr add 192.168.40.2/24 brd + dev br-lan     # cách B: 10.0.2.15/24
route add default gw 192.168.40.1                 # cách B: 10.0.2.2
echo "nameserver 8.8.8.8" > /etc/resolv.conf
# 3. Ghi hành vi một chương trình, đúng lệnh CIC:
cd /
sar -o /sar.out 1 >/dev/null 2>&1 &               # ghi CPU/RAM/ổ đĩa/mạng mỗi giây
strace -f -tt -T -y -yy -s 2048 -o /strace.log <chương trình>
kill %1                                           # dừng sar
# 4. Đo thời gian chạy:
time <chương trình>
# 5. Tắt máy ảo:
poweroff
\`\`\`

Máy ảo treo: bấm **Ctrl+A** rồi **X**.

### 3.4 Đưa file vào máy ảo, lấy kết quả ra

Làm khi máy ảo đang **tắt**, trên bản sao ổ đĩa (ví dụ MIPSEL):

\`\`\`bash
debugfs -w -R "write prog_mipsel /prog" $RUN_DIR/MIPSEL/root.ext4                 # chép file vào
debugfs -w -R "set_inode_field /prog mode 0100755" $RUN_DIR/MIPSEL/root.ext4      # cho phép chạy
debugfs -R "dump /strace.log strace.log" $RUN_DIR/MIPSEL/root.ext4               # lấy strace.log ra
\`\`\`

Lưu ý: chép file vào xong mới bật máy ảo; chép trong lúc máy ảo đang chạy sẽ hỏng ổ đĩa. Bản sao phải có trước
(\`bash emu/run_vm.sh MIPSEL prepare\`).

### 3.5 Chạy \`detectord\` (vai máy biên)

Máy ảo đóng vai router: \`detectord\` trong máy ảo nghe cổng 9000, \`replay_feeder.py\` trên laptop đóng vai thiết
bị IoT gửi cửa sổ đặc trưng tới (\`docs/200lab/system-design/spec.md\`). Tên file và tham số dưới đây theo spec;
\`detectord\` chưa viết.

\`\`\`bash
source emu/env.sh
\$CC_MIPSEL -static -O2 detectord.c model.c -o detectord_mipsel -lm     # ARM: \$CC_ARM
bash emu/run_vm.sh MIPSEL prepare
debugfs -w -R "write detectord_mipsel /detectord" $RUN_DIR/MIPSEL/root.ext4
debugfs -w -R "set_inode_field /detectord mode 0100755" $RUN_DIR/MIPSEL/root.ext4
bash emu/run_vm.sh MIPSEL dump                                          # hoặc tap
\`\`\`

Trong máy ảo, sau bước 2 của mục 3.3:

\`\`\`sh
# Firewall OpenWrt chặn cổng 9000 từ ngoài vào (đã thử trên image ARM và MIPSEL). Mở riêng cổng này,
# không tắt cả firewall. ARM (OpenWrt 18.06) dùng iptables, các image còn lại dùng nft. Mất khi khởi động lại.
iptables -I INPUT -p tcp --dport 9000 -j ACCEPT 2>/dev/null || nft insert rule inet fw4 input tcp dport 9000 accept
/detectord &
\`\`\`

Feeder trên laptop kết nối tới: cách A \`192.168.40.2:9000\`, cách B \`127.0.0.1:9000\`.

Lưu ý cách B: kết nối tới \`127.0.0.1:9000\` **luôn báo thành công** (QEMU nhận kết nối thay máy ảo), kể cả khi
firewall chặn hoặc \`detectord\` chưa chạy; khi đó kết nối bị đóng ngay mà không có trả lời. Phải gửi một khung và
nhận được kết quả mới chắc chắn thông.

## 4. Đọc kết quả

### 4.1 Kết quả kiểm tra lúc cài (mục 2)

- "OK: ARM, MIPS, MIPSEL, x86 cho cùng kết quả": một chương trình thử tính softmax 7 lớp (bước cuối của
  LightGBM) được biên dịch cho 4 chip, chạy ra **cùng số** với laptop đến 17 chữ số. Nghĩa là biên dịch và tính
  số thực trên cả 4 chip đều đúng. Nếu ghi "CÓ LỖI" thì xem \`emu/setup_env.log\`.
- "ARM OK (8s)": máy ảo khởi động tới dấu nhắc trong 8 giây. "LỖI": không khởi động được, log có 20 dòng cuối.

### 4.2 \`time <chương trình>\` (thời gian chạy)

\`\`\`
real  0m 0.04s    <- thời gian thật từ lúc bắt đầu đến lúc xong
user  0m 0.00s    <- thời gian CPU chạy code của chương trình
sys   0m 0.01s    <- thời gian CPU chạy trong nhân hệ điều hành cho chương trình
\`\`\`

QEMU giả lập chip bằng phần mềm nên số này **không phải** thời gian trên thiết bị thật (có thể chậm hoặc nhanh
hơn vài lần). Chỉ dùng để so sánh trên cùng máy, cùng máy ảo (ví dụ chương trình A với chương trình B). Ghi
kèm CPU laptop và phiên bản QEMU khi báo cáo.

### 4.3 \`strace.log\` (lệnh gọi hệ điều hành)

\`\`\`
869   04:57:39.235474 execve("/bin/sh", ["sh", "-c", "..."], ...) = 0 <0.008037>
│     │               │                                           │   └ -T: lệnh mất bao lâu (giây)
│     │               │                                           └ kết quả trả về (-1 kèm mã lỗi nếu lỗi)
│     │               └ tên lệnh gọi hệ điều hành (syscall) và tham số
│     └ -tt: giờ, chính xác tới micro giây
└ -f: số tiến trình (theo cả tiến trình con)
\`\`\`

\`-y -yy\` in kèm đường dẫn file và địa chỉ socket thay cho số. Đếm số lần gọi mỗi syscall:

\`\`\`bash
awk '{print \$3}' strace.log | cut -d'(' -f1 | sort | uniq -c | sort -rn | head
\`\`\`

Trong \`dataset/<arch>/strace.parquet\`, mỗi dòng là một cửa sổ 20 syscall liên tiếp, cột \`Call_<tên>\` là số lần
gọi syscall đó trong cửa sổ (ví dụ \`Call_send\`, cột quan trọng nhất cho Mirai theo SHAP).

### 4.4 \`sar.out\` (tài nguyên mỗi giây)

File nhị phân, đọc **trong máy ảo** (sysstat của máy ảo là 12.7.5, laptop có thể khác phiên bản nên không đọc được):

| Lệnh | Xem gì | Cột chính |
|---|---|---|
| \`sar -f /sar.out\` | CPU | \`%user\` chương trình, \`%system\` nhân hệ điều hành, \`%iowait\` chờ ổ đĩa, \`%idle\` rảnh |
| \`sar -r -f /sar.out\` | RAM | \`kbmemfree\` còn trống, \`kbmemused\`, \`%memused\` đã dùng (KB) |
| \`sar -d -f /sar.out\` | Ổ đĩa | \`tps\` số lần đọc/ghi mỗi giây, \`rkB/s\` \`wkB/s\` tốc độ đọc/ghi, \`aqu-sz\` số yêu cầu đang xếp hàng, \`await\` thời gian chờ (ms) |
| \`sar -n DEV -f /sar.out\` | Mạng | \`rxpck/s\` \`txpck/s\` gói nhận/gửi mỗi giây, \`rxkB/s\` \`txkB/s\` |

Cột \`sar_*\` trong \`dataset/<arch>/sar.parquet\` lấy từ các con số này (ví dụ \`sar_disk_0_.avgqu-sz_mean\` là trung
bình \`aqu-sz\` của ổ đĩa đầu tiên; sysstat bản cũ gọi cột này là \`avgqu-sz\`).

### 4.5 \`network.pcapng\` / \`network.pcap\` (gói tin mạng)

\`\`\`bash
tshark -r $RUN_DIR/MIPSEL/network.pcapng                  # mỗi dòng 1 gói
#   4  0.316  192.168.40.2 → 192.168.40.1  ICMP  98  Echo (ping) request
#   │  │      │               │             │     │   └ mô tả
#   │  │      │               │             │     └ độ dài gói (byte)
#   │  │      │               │             └ giao thức
#   │  │      └ máy gửi → máy nhận
#   │  └ giây tính từ gói đầu tiên
#   └ số thứ tự gói
tshark -r $RUN_DIR/MIPSEL/network.pcapng -q -z io,phs     # tỷ lệ các giao thức
tshark -r $RUN_DIR/MIPSEL/network.pcapng -q -z conv,tcp   # thống kê từng kết nối TCP
\`\`\`

Cột \`pcap_*\` trong \`dataset/<arch>/pcap.parquet\` (cờ TCP, giao thức như Telnet, kích thước gói...) tính từ các gói này.

## 5. Thư mục

| Đường dẫn (trong repo) | Chứa gì |
|---|---|
| \`emu/cic_images/\` | Image gốc của CIC (có trên git, không sửa) |
| \`emu/vm/<ARCH>/image/\` | Image đã giải nén, bản gốc chỉ đọc |
| \`emu/run/<ARCH>/\` | Bản sao ổ đĩa và file gói tin của các lần chạy (xoá thoải mái) |
| \`emu/toolchains/\` | Trình biên dịch cho MIPS/MIPSEL |
| \`emu/env.sh\` | Biến \`CC_*\`, \`RUN_*\` |
| \`emu/run_vm.sh\` | Bật máy ảo trên bản sao ổ đĩa (mục 3.2) |
| \`emu/setup_env.log\` | Log chi tiết lần cài (gửi file này khi báo lỗi) |
| \`emu/README.md\` | Ngữ cảnh và việc cần làm; chi tiết kỹ thuật ở \`docs/research_notes/Phát hiện mã độc IoT bằng C/iot_emulation_kiem_chung.md\` |

## 6. Chạy lại, cài lại, khởi động lại

| Việc | Lệnh |
|---|---|
| Chạy lại script cài (bước đã xong được bỏ qua) | \`bash emu/setup_env.sh\` |
| Cài lại image / toolchain từ đầu | \`rm -rf emu/vm\` / \`rm -rf emu/toolchains\` rồi chạy lại script |
| Xoá dữ liệu các lần chạy | \`rm -rf emu/run\` |
MD
    if [ "$PLATFORM" = "wsl2" ]; then
      cat <<MD
| Khởi động lại WSL2 | Trong **PowerShell** trên Windows: \`wsl --shutdown\`, rồi mở lại Ubuntu |
| Mở đúng distro | PowerShell: \`wsl -d ${WSL_DISTRO_NAME:-Ubuntu-24.04}\` |
MD
    else
      echo "| Áp dụng nhóm mới (wireshark, docker) | Đăng xuất rồi đăng nhập lại |"
    fi
    cat <<MD
| Bật / tắt Docker | \`sudo systemctl start docker\` / \`sudo systemctl stop docker\` (không có systemd: \`sudo service docker start\`) |
MD
  } > "$SUMMARY_FILE"
}

summary() {
  step "6/6 Xong"
  write_summary
  cat <<EOF | tee -a "$LOG_FILE"
- Hướng dẫn cho máy này  : $SUMMARY_FILE   (thư mục, lệnh chạy lại, khởi động máy ảo)
- Biến môi trường        : source $ENV_FILE
- Log cài đặt            : $LOG_FILE
EOF
  if [ "$PLATFORM" = "wsl2" ]; then
    say "- WSL2: repo và image nên ở thư mục Linux (~), không ở /mnt/c."
  fi
}

main() {
  : > "$LOG_FILE"
  say "setup_env.sh $(date '+%Y-%m-%d %H:%M:%S')"
  case "${1:-}" in
    "") choose_platform ;;
    --platform)
      case "${2:-}" in
        linux|wsl2) PLATFORM="$2"; say "Nền tảng chọn sẵn: $PLATFORM" ;;
        *) die "--platform chỉ nhận linux hoặc wsl2." ;;
      esac ;;
    *) die "Tham số không hợp lệ: $1. Dùng: bash emu/setup_env.sh [--platform linux|wsl2]" ;;
  esac
  check_platform
  if [ "$PLATFORM" = "wsl2" ]; then check_wsl2; else check_linux; fi
  check_disk
  ask_options
  check_privileges
  show_plan
  install_apt
  extract_images
  install_toolchains
  self_test
  boot_test
  install_docker
  summary
}

main "$@"
