#!/usr/bin/env bash
# Cài môi trường giả lập giống CIC cho Linux và WSL2 (Ubuntu/Debian):
# QEMU + trình biên dịch chéo 4 kiến trúc + toolchain OpenWrt cho MIPS/MIPSEL
# + giải nén image CIC từ emu/cic_images/. Chi tiết và lý do: emu/README.md.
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
# thì QEMU báo "failed to find romfile" (xem emu/README.md, Q5).
APT_PKGS=(
  qemu-system-arm qemu-system-mips qemu-system-x86 qemu-utils qemu-user-static
  gcc-arm-linux-gnueabihf gcc-i686-linux-gnu
  tshark iproute2 e2fsprogs file unzip zstd curl ca-certificates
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
  say "Sau khi cài có thể khởi động thử 4 image CIC (khoảng 2-4 phút, máy ảo bị chặn Internet)."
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

# Khởi động image tới dấu nhắc console rồi tắt. Mạng user + restrict=on: không ra Internet.
boot_one() {
  local a="$1" dir="$VM_DIR/$1/image" tmp log k r cmd t0 waited=0 pid
  tmp=$(mktemp -d); log="$tmp/console.log"; r="$tmp/root.ext4"
  cp "$dir/root.ext4" "$r"; chmod u+w "$r"
  e2fsck -fy "$r" >/dev/null 2>&1 || true   # 3 image có cờ needs_recovery
  local net="-netdev user,id=n0,restrict=on" out="-display none -monitor none -serial file:$log"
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

# Lệnh QEMU cho chạy tay (console trong terminal). Giống boot_one nhưng -nographic.
# $2 = tap: card tap0 + tshark như CIC; dump: -netdev user + filter-dump (dự phòng).
vm_cmd() {
  local a="$1" d="$VM_DIR/$1/image" r="$RUN_DIR/$1/root.ext4" net
  if [ "$2" = "tap" ]; then
    net="-netdev tap,id=n0,ifname=tap0,script=no,downscript=no"
  else
    net="-netdev user,id=n0,restrict=on -object filter-dump,id=d0,netdev=n0,file=$RUN_DIR/$1/network.pcap"
  fi
  case "$a" in
    ARM)    echo "qemu-system-arm -M virt-2.9 -kernel $d/zImage -no-reboot -nographic -device virtio-net-pci $net -device virtio-net-pci,netdev=n0 -drive file=$r,if=virtio,format=raw -append \"root=/dev/vda\"" ;;
    MIPS)   echo "qemu-system-mips -M malta -kernel $d/vmlinux -hda $r -append \"root=/dev/sda\" -nographic -no-reboot -device pcnet,netdev=n0 $net" ;;
    MIPSEL) echo "qemu-system-mipsel -m 512 -kernel $d/vmlinux -hda $r -append \"root=/dev/sda\" -nographic -no-reboot -device pcnet,netdev=n0 $net" ;;
    x86)    echo "qemu-system-i386 -m 512 -kernel $d/vmlinux -hda $r -append \"root=/dev/sda\" -nographic -no-reboot -device pcnet,netdev=n0 $net" ;;
  esac
}

ver() { "$@" 2>/dev/null | head -1 || echo "không có"; }

# Sinh emu/setup_summary.md: môi trường này để làm gì (theo docs/req.png), từng thứ đã cài là gì,
# thư mục nào chứa gì, lệnh chạy lại / khởi động máy ảo / cài lại cho máy này.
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
# Môi trường giả lập thiết bị IoT trên máy này

Sinh tự động bởi \`emu/setup_env.sh\` lúc $(date '+%Y-%m-%d %H:%M:%S'). File riêng cho máy này, không đưa lên git;
chạy lại script thì file được ghi lại. Repo: \`$repo\` (commit \`$commit\`).

## 1. Môi trường này dùng vào việc gì

Đề tài (\`docs/req.png\`): *Nghiên cứu phát hiện mã độc IoT bằng học máy kết hợp AI giải thích được*.

| Yêu cầu trong req | Repo làm ở đâu |
|---|---|
| Chọn, tiền xử lý dataset; phân tích, chọn đặc trưng | \`dataset/\`, \`src/data_loader.py\`, \`src/preprocess.py\` |
| So sánh mô hình; đánh giá Accuracy, Precision, Recall, F1 | \`src/train_tree_models.py\`, \`src/train_lstm.py\`, \`src/evaluate.py\` |
| Giải thích bằng SHAP/LIME | \`src/shap_explain.py\` |
| Mô hình phát hiện mã độc (ít nhất 1 loại) **đáp ứng thời gian thực** | Phần học máy chạy trên máy tính bình thường. **Thư mục \`emu/\` (môi trường này)** chuẩn bị chỗ chạy thử trên loại thiết bị IoT |

Thiết bị IoT thật (router, camera) dùng chip ARM hoặc MIPS, yếu hơn laptop nhiều. Muốn biết mô hình có kịp
"thời gian thực" trên loại chip đó không thì phải chạy thử trên chip đó. Môi trường này cho 4 máy ảo **giống
hệt** máy ảo mà nhóm CIC dùng để tạo dataset (cùng hệ điều hành, cùng loại chip giả lập). Hiện repo **chưa có**
chương trình phát hiện chạy trong máy ảo; đây là phần chuẩn bị để làm việc đó.

## 2. Từng thứ đã cài là gì, vì sao cần

| Thứ | Là gì (nói đơn giản) | Vì sao cần |
|---|---|---|
| **QEMU** | Phần mềm giả lập máy tính. Giả được chip ARM, MIPS ngay trên laptop | Không cần mua router/camera thật |
| **4 image của CIC** | "Ổ cứng + nhân hệ điều hành" của 4 máy ảo, chạy OpenWrt (hệ điều hành của router) | Đúng bản CIC dùng, nên giống nơi sinh ra dataset |
| **4 kiến trúc** ARM, MIPS, MIPSEL, x86 | 4 loại chip | \`dataset/\` cũng chia 4 thư mục \`arm/ mips/ mipsel/ x86/\`: mã độc được biên dịch riêng cho từng loại chip. Mỗi máy ảo ứng với 1 thư mục dataset |
| **Trình biên dịch chéo** (\`CC_*\`) | Biên dịch chương trình C trên laptop ra file chạy được trên chip ARM/MIPS | Laptop là x86, không chạy thẳng file của chip khác |
| **Toolchain OpenWrt** (MIPS, MIPSEL) | Trình biên dịch chéo riêng của OpenWrt | Chip 24Kc trong 2 máy ảo này không có bộ tính số thực; gcc thường của Ubuntu sinh file bị lỗi \`Illegal instruction\` |
| **qemu-user** (\`RUN_*\`) | Chạy thử 1 file ARM/MIPS ngay trên laptop, không cần bật máy ảo | Nhanh, để kiểm tra file biên dịch đúng chưa. Không thay được máy ảo vì không có \`strace\`/\`sar\` |
| **strace, sar** (có sẵn trong máy ảo) | strace ghi các lệnh chương trình gọi hệ điều hành; sar ghi CPU, RAM, ổ đĩa mỗi giây | CIC dùng đúng 2 công cụ này để tạo \`strace.parquet\`, \`sar.parquet\` |
| **tshark** | Ghi gói tin mạng ra file \`.pcapng\` | CIC dùng để tạo \`pcap.parquet\` |
| **Docker** (nếu chọn cài) | Chạy chương trình trong container | Không bắt buộc. Dùng khi muốn chạy nguyên sandbox của CIC |

## 3. Kết quả kiểm tra lúc cài

| Mục | Kết quả |
|---|---|
| Nền tảng | $PLATFORM$(is_wsl && echo " (distro WSL: ${WSL_DISTRO_NAME:-không rõ})"), $os, kernel $(uname -r) |
| Biên dịch chéo + chạy thử 4 chip | ${SELFTEST_RESULT:-chưa chạy} |
| Khởi động thử 4 máy ảo | ${BOOT_RESULT:-không chạy} |
| QEMU | $(ver qemu-system-mipsel --version) |
| gcc ARM / x86 | $(ver arm-linux-gnueabihf-gcc --version) / $(ver i686-linux-gnu-gcc --version) |
| Toolchain MIPS/MIPSEL | OpenWrt $OWRT_VER, $(ver "${CC_MIPSEL:-none}" --version) |
| tshark | $(ver tshark --version) |
| Docker | $(ver docker --version) |
| User mở được \`/dev/net/tun\` (cần cho cách A, mục 5) | $tun_ok |

## 4. Thư mục và file

| Đường dẫn | Chứa gì | Ghi chú |
|---|---|---|
| \`emu/cic_images/<ARCH>/image.zip\` | Image gốc của CIC, có trên git | Không sửa |
| \`emu/vm/<ARCH>/image/\` | Image đã giải nén: nhân (\`zImage\`/\`vmlinux\`) + ổ đĩa \`root.ext4\` | Ổ đĩa để chỉ đọc. Máy ảo ghi vào ổ đĩa khi chạy, nên luôn chạy trên bản sao |
| \`emu/run/<ARCH>/\` | Bản sao ổ đĩa + file gói tin của mỗi lần chạy | Xoá thoải mái, lần sau chép lại |
| \`emu/toolchains/\` | Toolchain OpenWrt (tải về, ~500 MB) | Thư mục \`download/\` bên trong xoá được |
| \`emu/env.sh\` | Đường dẫn trình biên dịch (\`CC_*\`) và lệnh chạy thử (\`RUN_*\`) | \`source emu/env.sh\` trước khi dùng |
| \`emu/setup_env.log\` | Log chi tiết lần cài gần nhất | Gửi file này khi báo lỗi |
| \`emu/setup_summary.md\` | File này | |
| \`emu/README.md\` | Ghi chép kỹ thuật: image CIC, lệnh QEMU gốc, so sánh các cách | |

Các đường dẫn trên tính từ thư mục repo \`$repo\`.

## 5. Lệnh thường dùng

### 5.1 Biên dịch một chương trình C và chạy thử nhanh (không cần bật máy ảo)

\`\`\`bash
cd $repo
source emu/env.sh        # mỗi terminal mới chạy 1 lần
\$CC_MIPSEL -static -O2 prog.c -o prog_mipsel -lm      # biên dịch cho chip MIPSEL
\$RUN_MIPSEL ./prog_mipsel                              # chạy thử bằng qemu-user
# Tương tự với ARM, MIPS, X86: \$CC_ARM / \$RUN_ARM, \$CC_MIPS / \$RUN_MIPS, \$CC_X86 / \$RUN_X86
\`\`\`

### 5.2 Bật máy ảo

Máy ảo không được ra Internet ở cả 2 cách. Chọn cách ghi gói tin mạng:

- **Cách A, giống CIC**: card mạng ảo \`tap0\` + \`tshark\`. File gói tin giống cách CIC tạo dataset. Cần sudo để tạo \`tap0\`.
- **Cách B, dự phòng**: QEMU tự ghi gói tin (\`filter-dump\`). Không cần sudo, không cần \`tap0\`, nhưng gói tin nhỏ
  bị đệm lên 60 byte nên số liệu kích thước gói lệch nhẹ so với dataset.

Cách A, làm 1 lần sau mỗi lần khởi động lại máy (WSL2: sau mỗi \`wsl --shutdown\`):

\`\`\`bash
sudo ip tuntap add dev tap0 mode tap user \$(id -un)   # tạo card mạng ảo tap0 cho user này
sudo ip addr add 192.168.40.1/24 dev tap0              # dải 192.168.40.0/24 như CIC
sudo ip link set tap0 up
# Terminal thứ 2, bật trước khi bật máy ảo, ghi gói tin vào file:
sudo tshark -i tap0 -w $RUN_DIR/<ARCH>/network.pcapng
# Xoá tap0 khi không dùng: sudo ip link del tap0
\`\`\`

\`tap0\` chỉ nối máy ảo với laptop, không nối ra mạng thật. (CIC thì nối ra mạng thật và mặc định cho
máy ảo ra Internet; ở đây cố ý chặn để an toàn.) Nếu mục 3 ghi "không" ở dòng \`/dev/net/tun\` thì
QEMU cách A phải chạy bằng \`sudo\`.

Lệnh bật từng máy ảo: dòng 1 tạo bản sao ổ đĩa sạch, dòng sau là cách A hoặc cách B (chạy 1 trong 2).

MD
    for a in "${ARCHS[@]}"; do
      cat <<MD
#### $a

\`\`\`bash
mkdir -p $RUN_DIR/$a && cp $VM_DIR/$a/image/root.ext4 $RUN_DIR/$a/ && chmod u+w $RUN_DIR/$a/root.ext4 && e2fsck -fy $RUN_DIR/$a/root.ext4
# Cách A:
$(vm_cmd "$a" tap)
# Cách B:
$(vm_cmd "$a" dump)
\`\`\`

MD
    done
    cat <<MD
\`e2fsck\` sửa cờ "ổ đĩa chưa tắt sạch" có sẵn trong 3 image của CIC; không có bước này thì file chép vào ổ đĩa có thể bị mất.

### 5.3 Trong máy ảo

\`\`\`sh
# 1. Thấy dòng "Please press Enter to activate this console." thì bấm Enter.
# 2. Chờ ~30 giây cho mạng lên, rồi đặt địa chỉ IP (ARM: thay br-lan bằng eth1):
ip addr add 192.168.40.2/24 brd + dev br-lan     # cách B: 10.0.2.15/24
route add default gw 192.168.40.1                 # cách B: 10.0.2.2
# 3. Ghi hành vi một chương trình đúng như CIC (chỉ chạy chương trình lành tính):
cd / && sar -o sar.out 1 >/dev/null 2>&1 &
strace -f -tt -T -y -yy -s 2048 -o /strace.log <chương trình>
# 4. Tắt máy ảo:
poweroff
\`\`\`

Máy ảo treo: bấm **Ctrl+A** rồi bấm **X** để thoát.

### 5.4 Đưa file vào máy ảo, lấy kết quả ra

Làm khi máy ảo đang **tắt**, trên bản sao ổ đĩa (ví dụ MIPSEL):

\`\`\`bash
debugfs -w -R "write prog_mipsel /prog" $RUN_DIR/MIPSEL/root.ext4                 # chép file vào (sau e2fsck)
debugfs -w -R "set_inode_field /prog mode 0100755" $RUN_DIR/MIPSEL/root.ext4      # cho phép chạy
debugfs -R "dump /strace.log strace.log" $RUN_DIR/MIPSEL/root.ext4               # lấy log ra sau khi tắt
tshark -r $RUN_DIR/MIPSEL/network.pcapng                                          # xem gói tin (cách B: network.pcap)
\`\`\`

## 6. Chạy lại, cài lại, khởi động lại

| Việc | Lệnh |
|---|---|
| Chạy lại script cài (bước đã xong được bỏ qua) | \`bash emu/setup_env.sh\` |
| Cài lại image từ đầu | \`rm -rf emu/vm\` rồi chạy lại script |
| Cài lại toolchain từ đầu | \`rm -rf emu/toolchains\` rồi chạy lại script |
| Xoá dữ liệu các lần chạy máy ảo | \`rm -rf emu/run\` |
MD
    if [ "$PLATFORM" = "wsl2" ]; then
      cat <<MD
| Khởi động lại WSL2 (sau khi thêm nhóm, bật systemd) | Trong **PowerShell** trên Windows: \`wsl --shutdown\`, rồi mở lại Ubuntu |
| Mở đúng distro | PowerShell: \`wsl -d ${WSL_DISTRO_NAME:-Ubuntu-24.04}\` |
| Mở thư mục repo bằng Explorer | Trong Ubuntu: \`explorer.exe .\` |
MD
    else
      echo "| Áp dụng nhóm mới (wireshark, docker) | Đăng xuất rồi đăng nhập lại |"
    fi
    cat <<MD
| Bật / tắt / xem Docker (máy có systemd) | \`sudo systemctl start docker\` / \`sudo systemctl stop docker\` / \`sudo systemctl status docker\` |
| Bật Docker khi không có systemd | \`sudo service docker start\` |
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
