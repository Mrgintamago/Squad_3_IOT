#!/usr/bin/env bash
# Cài môi trường giả lập giống CIC cho Linux và WSL2 (Ubuntu/Debian): QEMU + image OpenWrt của CIC
# (chọn máy ảo cần cài) + gói Python của OpenWrt để chạy mô hình ML trong máy ảo (thiết bị biên).
# Hướng dẫn: emu/edge_openwrt/README.md; chi tiết kỹ thuật: docs/research_notes/Phát hiện mã độc IoT bằng C/iot_emulation_kiem_chung.md.
#
# Chạy:  bash emu/edge_openwrt/setup_env.sh                    (chạy bằng user thường, script tự xin sudo khi cần)
#        bash emu/edge_openwrt/setup_env.sh --platform wsl2    (bỏ qua menu chọn nền tảng)
#        bash emu/edge_openwrt/setup_env.sh --archs MIPS,x86   (bỏ qua câu hỏi chọn máy ảo; dùng để cài thêm máy ảo sau)
set -euo pipefail

EMU_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
IMG_SRC="$(cd "$EMU_DIR/.." && pwd)/cic_images"   # emu/cic_images: image.zip của CIC (có trên git)
VM_DIR="$EMU_DIR/vm"            # image đã giải nén (không lên git)
PKG_DIR="$EMU_DIR/pkgs"          # gói Python cho từng máy ảo (không lên git)
RUN_DIR="$EMU_DIR/run"            # bản sao root.ext4 + pcap mỗi lần chạy máy ảo (không lên git)
SUMMARY_FILE="$EMU_DIR/setup_summary.md"  # hướng dẫn riêng cho máy này, sinh sau khi cài
LOG_FILE="$EMU_DIR/setup_env.log"
NEED_FREE_MB=0                    # tính theo máy ảo đã chọn, ở check_disk

declare -A IMG_SHA=(
  [ARM]="1775e3285b3975dd6fe12ab17047fb2270b65a0876037028e3975917d66d7095"
  [MIPS]="0aa4928e2c35dcf986443cfe58bd48525f0a68fde8d2366ebdf7d6eaaa6733a6"
  [MIPSEL]="56de03fbea56754bb692746a4b584afd52dec2731f061d88cfa30bafa4f9674b"
  [x86]="cea13867521ba8dd2ab916c1c9434f7d25a9ac33fac8a687dd15eaddbffa0055"
)
ARCHS=(ARM MIPS MIPSEL x86)
# Cả 4 đều là OpenWrt của CIC, chỉ khác chip. Đồ án cần 1 thiết bị biên chạy mô hình ML: ARM (theo Tâm: 1 thiết
# bị biên ARM, không có phần cứng thật thì dùng QEMU). MIPSEL, MIPS, x86 là mở rộng để so sánh nhiều chip.
declare -A ARCH_DEFAULT=([ARM]=y [MIPSEL]=n [MIPS]=n [x86]=n)
declare -A ARCH_NOTE=(
  [ARM]="thiết bị biên chính, OpenWrt 18.06.1, Python 3.6"
  [MIPSEL]="mở rộng, tuỳ chọn: so sánh chip, Python 3.11 (đã chạy thử)"
  [MIPS]="mở rộng, tuỳ chọn: MIPS big-endian, Python chưa chạy thử"
  [x86]="mở rộng, tuỳ chọn: so sánh với chip PC, Python chưa chạy thử"
)
declare -A ARCH_MB=([ARM]=270 [MIPS]=135 [MIPSEL]=135 [x86]=130)   # image giải nén + gói Python
SEL_ARCHS=()                      # máy ảo cài lần này: hỏi ở ask_archs, hoặc --archs

# Gói Python của OpenWrt cho từng máy ảo: python3-light và thư viện image chưa có. Không có numpy/lightgbm,
# nên mô hình phải xuất sang Python thuần (chỉ dùng thư viện chuẩn). ARM là OpenWrt 18.06.1, cài bằng opkg.
# 3 image kia là bản SNAPSHOT dùng apk và kho SNAPSHOT đã đổi, nên lấy gói OpenWrt 24.10.8 (cùng musl 1.2.5
# với image) và giải nén thẳng vào máy ảo. Đã chạy thử ARM và MIPSEL: chấm mô hình LightGBM 100 cây khớp
# kết quả trên laptop.
declare -A PY_FEED=(
  [ARM]="https://downloads.openwrt.org/releases/18.06.1/packages/arm_cortex-a15_neon-vfpv4"
  [MIPS]="https://downloads.openwrt.org/releases/24.10.8/packages/mips_24kc"
  [MIPSEL]="https://downloads.openwrt.org/releases/24.10.8/packages/mipsel_24kc"
  [x86]="https://downloads.openwrt.org/releases/24.10.8/packages/i386_pentium4"
)
declare -A PY_PKGS=(
  [ARM]="packages/python3-light_3.6.12-2_arm_cortex-a15_neon-vfpv4.ipk bc98f74bb57ea1e97dd6506adeda0d4b5a3d1ab07de7d927a33b010ed7d787c1
packages/python3-base_3.6.12-2_arm_cortex-a15_neon-vfpv4.ipk 5873529b62bfd320560dc58f341eedf366b5af639d5f24d9e9b01c1424700cfd
packages/libffi_3.2.1-3_arm_cortex-a15_neon-vfpv4.ipk 6cf08599ccc0574d35f22355446aa8b1d4c78960d14a9a6c82a50fea470218a4
base/libbz2_1.0.6-5_arm_cortex-a15_neon-vfpv4.ipk 7b50797562caf55689d4fa3f1c52412d7cb4e89c6615479491c410ff7c121102
base/zlib_1.2.11-2_arm_cortex-a15_neon-vfpv4.ipk 2ca84ccd9073b4d7bb0ffa3c455b786cbf13970c238048c5e4849e848a3884dc"
  [MIPS]="packages/python3-light_3.11.16-r1_mips_24kc.ipk 3328fa6cd19d3392a36aa673d41809b256d5c7765ecb63750d46b70353beb3fb
packages/python3-base_3.11.16-r1_mips_24kc.ipk 74fae7ee6ca317f5c54a2b007bf2458a7669ec21c6c1b4459e4fe317df1a94e4
packages/libpython3-3.11_3.11.16-r1_mips_24kc.ipk 9ca93626a03f4acd84a230a26af51c64d49c023a777d5b87a2023ba60b0d0ce4
base/libbz2-1.0_1.0.8-r1_mips_24kc.ipk 755f639915f14551fab69d10825a071e66aeef6e36440ee467422efa8f9b438e"
  [MIPSEL]="packages/python3-light_3.11.16-r1_mipsel_24kc.ipk fa5e0d30faee012d2e0b26164ddc100d508f4d028ac224ca676cd9489b214b06
packages/python3-base_3.11.16-r1_mipsel_24kc.ipk b4fadf583fdf516afe25a200483df0911e6e3616521820017396d767cdb62293
packages/libpython3-3.11_3.11.16-r1_mipsel_24kc.ipk 286b1f206d74b28cb263a02e793ea19361af8cbb04fecb7bcb9f4b056d4c9ff2
base/libbz2-1.0_1.0.8-r1_mipsel_24kc.ipk b75141b3d017386081b7c2e6367675c144987276dae2c200ee5372f1fea8d61d"
  [x86]="packages/python3-light_3.11.16-r1_i386_pentium4.ipk 06aecd32fdc0d52454ce31a3a03e266aaa70368e8a04337e5a976017a0cef971
packages/python3-base_3.11.16-r1_i386_pentium4.ipk 0a9e45e2419c6816c6576ce5733b240705ecda4b83de7f6a9e1277f9bcb55ba9
packages/libpython3-3.11_3.11.16-r1_i386_pentium4.ipk 78eedb6a9ca5836600e1752d3c9fac71a169c4859713f7eececac87bd52b5b90
base/libbz2-1.0_1.0.8-r1_i386_pentium4.ipk 040381eff6b78057c86ba3d92009f6cca370be59b411e8b1b0ba80bc08c0e257"
)

# Ubuntu 24.04 đã thử. Cài QEMU KÈM gói khuyến nghị: thiếu seabios/ipxe-qemu
# thì QEMU báo "failed to find romfile" (xem docs/research_notes/Phát hiện mã độc IoT bằng C/iot_emulation_kiem_chung.md, Q5).
APT_BASE=(qemu-utils tshark iproute2 iptables e2fsprogs openssh-client file unzip curl ca-certificates)
APT_PKGS=()                       # APT_BASE + QEMU của máy ảo đã chọn (set_apt_pkgs)

SUDO=""
PLATFORM=""       # linux | wsl2
TSHARK_NONROOT="false"
DO_BOOT_TEST="no"
DO_DOCKER="no"          # cài Docker Engine (gói docker.io của Ubuntu)
DOCKER_GROUP="no"       # thêm user vào nhóm docker
PY_RESULT=""            # ghi vào setup_summary.md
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
      warn "Script đang chạy bằng sudo. File giải nén (vm/, pkgs/) sẽ thuộc root, user $SUDO_USER sau này sửa/xoá phải dùng sudo. Nên thoát rồi chạy lại KHÔNG có sudo: bash emu/edge_openwrt/setup_env.sh"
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
  say "Những việc khác (giải nén image, tải gói Python cho máy ảo, khởi động thử) chạy bằng user $(id -un), không cần sudo."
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
    warn "Không thấy /dev/net/tun. Cài đặt vẫn xong, nhưng sau này không tạo được card tap0 như CIC; chỉ ảnh hưởng phần thu dữ liệu giống CIC; chạy mô hình trên thiết bị biên dùng mạng QEMU, không cần tap0."
  fi
  if [ "$(ps -p 1 -o comm= 2>/dev/null)" != "systemd" ]; then
    warn "WSL2 đang chạy không có systemd. Nếu chọn cài Docker Engine, script sẽ bật systemd trong /etc/wsl.conf; cần 'wsl --shutdown' rồi mở lại Ubuntu."
  fi
}

check_linux() {
  step "Lưu ý riêng cho Linux"
  if [ ! -e /dev/net/tun ]; then
    warn "Không thấy /dev/net/tun (module tun chưa nạp?). Chỉ cần cho card tap0 khi thu dữ liệu giống CIC, không cần cho cài đặt và chạy mô hình. Thử: sudo modprobe tun"
  fi
  say "Không cần KVM: QEMU giả lập ARM/MIPS bằng phần mềm (TCG) dù máy có KVM hay không."
}

check_disk() {
  local free_mb a
  NEED_FREE_MB=300   # gói apt + dư
  for a in "${SEL_ARCHS[@]}"; do NEED_FREE_MB=$(( NEED_FREE_MB + ARCH_MB[$a] )); done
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

# Gói apt theo máy ảo đã chọn (QEMU của chip đó).
set_apt_pkgs() {
  local a
  APT_PKGS=("${APT_BASE[@]}")
  for a in "${SEL_ARCHS[@]}"; do
    case "$a" in
      ARM) APT_PKGS+=(qemu-system-arm) ;;
      MIPS|MIPSEL) [[ " ${APT_PKGS[*]} " == *" qemu-system-mips "* ]] || APT_PKGS+=(qemu-system-mips) ;;
      x86) APT_PKGS+=(qemu-system-x86) ;;
    esac
  done
}

ask_archs() {
  step "Chọn máy ảo"
  say "Cả 4 máy ảo đều là OpenWrt (hệ điều hành router) của CIC, chỉ khác chip. Đồ án chỉ cần 1 máy làm"
  say "thiết bị biên chạy mô hình ML (Python); laptop đóng vai thiết bị IoT (replay_feeder.py) và máy chủ."
  local a
  for a in "${ARCHS[@]}"; do printf '  %-7s ~%3s MB  %s\n' "$a" "${ARCH_MB[$a]}" "${ARCH_NOTE[$a]}" | tee -a "$LOG_FILE"; done
  say "MIPSEL, MIPS, x86 chỉ cài khi muốn thêm (so sánh nhiều chip, thu thêm dữ liệu giống CIC)."
  say "Cài thêm sau được: bash emu/edge_openwrt/setup_env.sh --archs MIPSEL"
  while true; do
    SEL_ARCHS=()
    for a in "${ARCHS[@]}"; do
      if ask_yn "Cài máy ảo $a?" "${ARCH_DEFAULT[$a]}"; then SEL_ARCHS+=("$a"); fi
    done
    [ "${#SEL_ARCHS[@]}" -gt 0 ] && break
    warn "Cần ít nhất 1 máy ảo làm thiết bị biên (nên chọn ARM)."
  done
  say "Máy ảo sẽ cài: ${SEL_ARCHS[*]}"
}

# --archs ARM,MIPSEL -> SEL_ARCHS
parse_archs() {
  local a item
  local -a items
  SEL_ARCHS=()
  IFS=',' read -r -a items <<< "$1"
  for item in "${items[@]}"; do
    for a in "${ARCHS[@]}"; do
      if [ "${item,,}" = "${a,,}" ]; then SEL_ARCHS+=("$a"); continue 2; fi
    done
    die "--archs chỉ nhận ARM, MIPS, MIPSEL, x86 (cách nhau bằng dấu phẩy), không nhận: $item"
  done
  [ "${#SEL_ARCHS[@]}" -gt 0 ] || die "--archs cần ít nhất 1 máy ảo."
  say "Máy ảo chọn sẵn: ${SEL_ARCHS[*]}"
}

ask_options() {
  [ "${#SEL_ARCHS[@]}" -gt 0 ] || ask_archs
  set_apt_pkgs
  step "Các lựa chọn trước khi cài"
  say "tshark (bắt gói như CIC, chỉ cần khi thu dữ liệu giống CIC) mặc định chỉ root bắt gói được."
  if ask_yn "Cho user $(id -un) bắt gói không cần sudo (thêm vào nhóm wireshark, cần đăng nhập lại)?" "n"; then
    TSHARK_NONROOT="true"
  fi
  say "Sau khi cài có thể khởi động thử ${#SEL_ARCHS[@]} máy ảo vừa chọn (mỗi máy khoảng 10 giây - 2 phút)."
  if ask_yn "Khởi động thử máy ảo sau khi cài?" "y"; then DO_BOOT_TEST="yes"; fi
  ask_docker
}

show_plan() {
  step "Kế hoạch cài đặt"
  cat <<EOF | tee -a "$LOG_FILE"
Nền tảng          : $PLATFORM
Máy ảo            : ${SEL_ARCHS[*]} (cần khoảng $NEED_FREE_MB MB)
1. Gói apt        : ${APT_PKGS[*]}
2. Image CIC      : kiểm SHA-256 và giải nén emu/cic_images/<máy ảo>/image.zip vào emu/edge_openwrt/vm/
3. Python         : tải gói python3-light của OpenWrt cho từng máy ảo (~3-5 MB mỗi máy), kiểm SHA-256,
                    để vào emu/edge_openwrt/pkgs/ (run_vm.sh chép vào máy ảo)
4. Khởi động thử  : $DO_BOOT_TEST
   Docker Engine  : $DO_DOCKER (thêm vào nhóm docker: $DOCKER_GROUP)
5. Ghi            : emu/edge_openwrt/setup_summary.md (hướng dẫn cho máy này), log ở emu/edge_openwrt/setup_env.log
tshark không cần sudo: $TSHARK_NONROOT
EOF
  confirm_or_exit "Bắt đầu cài?" "y"
}

# ---------------------------------------------------------------- cài đặt
install_apt() {
  step "1/5 Cài gói apt"
  local nonroot="$TSHARK_NONROOT"
  echo "wireshark-common wireshark-common/install-setuid boolean $nonroot" | $SUDO debconf-set-selections
  $SUDO env DEBIAN_FRONTEND=noninteractive apt-get update -qq
  $SUDO env DEBIAN_FRONTEND=noninteractive apt-get install -y -q "${APT_PKGS[@]}" >>"$LOG_FILE" 2>&1 \
    || die "apt-get install lỗi, xem $LOG_FILE"
  if [ "$nonroot" = "true" ] && [ "$EUID" -ne 0 ]; then
    $SUDO usermod -aG wireshark "$(id -un)"
    warn "Đã thêm $(id -un) vào nhóm wireshark. Cần đăng nhập lại (WSL2: chạy 'wsl --shutdown' trong PowerShell rồi mở lại) mới có hiệu lực."
  fi
  say "QEMU: $(qemu-img --version | head -1)"
}

extract_images() {
  step "2/5 Kiểm tra và giải nén image CIC"
  local a zip got
  for a in "${SEL_ARCHS[@]}"; do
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

# Tải gói Python của OpenWrt cho từng máy ảo vào emu/edge_openwrt/pkgs/<ARCH>/, kèm install.sh để chạy trong máy ảo.
# ARM: giữ nguyên .ipk, cài bằng opkg. Máy ảo dùng apk: giải nén sẵn thành python.tgz, trong máy ảo chỉ cần tar.
install_python_pkgs() {
  step "3/5 Gói Python của OpenWrt cho máy ảo"
  local a dir path sha f got tmp done_list=""
  for a in "${SEL_ARCHS[@]}"; do
    dir="$PKG_DIR/$a"
    if [ -f "$dir/.ok" ]; then
      say "$a: đã có, bỏ qua."; done_list="$done_list $a"; continue
    fi
    rm -rf "$dir"; mkdir -p "$dir"
    while read -r path sha; do
      [ -n "$path" ] || continue
      f="$dir/${path##*/}"
      curl -fsSL --retry 3 -o "$f" "${PY_FEED[$a]}/$path" \
        || die "Tải lỗi: ${PY_FEED[$a]}/$path. Kiểm tra mạng tới downloads.openwrt.org."
      got=$(sha256sum "$f" | awk '{print $1}')
      [ "$got" = "$sha" ] || die "SHA-256 của ${path##*/} không khớp (file hỏng hoặc kho gói đã đổi). Chạy lại script."
    done <<< "${PY_PKGS[$a]}"
    if [ "$a" != "ARM" ]; then
      tmp=$(mktemp -d); mkdir -p "$tmp/root"
      for f in "$dir"/*.ipk; do
        tar -xzf "$f" -C "$tmp" ./data.tar.gz
        tar -xzf "$tmp/data.tar.gz" -C "$tmp/root"
      done
      tar -czf "$dir/python.tgz" -C "$tmp/root" .
      rm -rf "$tmp" "$dir"/*.ipk
    fi
    cat > "$dir/install.sh" <<'EOF'
#!/bin/sh
# Chạy TRONG máy ảo: sh /root/py/install.sh. Cài Python của OpenWrt từ gói đã chép sẵn (không cần Internet).
cd "$(dirname "$0")" || exit 1
if [ -f python.tgz ]; then tar -xzf python.tgz -C / ; else opkg install ./*.ipk ; fi
python3 --version
EOF
    touch "$dir/.ok"
    say "$a: OK -> $dir/"
    done_list="$done_list $a"
  done
  PY_RESULT="đã tải cho${done_list}"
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
  step "4/5 Khởi động thử máy ảo"
  if [ "$DO_BOOT_TEST" != "yes" ]; then say "Bỏ qua theo lựa chọn."; return; fi
  local a
  for a in "${SEL_ARCHS[@]}"; do boot_one "$a"; done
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

# Sinh emu/edge_openwrt/setup_summary.md cho máy này: cài để làm gì, dùng thế nào, đọc kết quả ra sao.
write_summary() {
  local repo commit a os tun_ok installed=""
  repo="$(cd "$EMU_DIR/../.." && pwd)"
  commit=$(git -C "$repo" rev-parse --short HEAD 2>/dev/null || echo "không rõ")
  os=$(. /etc/os-release && echo "$PRETTY_NAME")
  tun_ok="không"
  [ -r /dev/net/tun ] && [ -w /dev/net/tun ] && tun_ok="có"
  for a in "${ARCHS[@]}"; do [ -f "$VM_DIR/$a/image/root.ext4" ] && installed="$installed $a"; done
  {
    cat <<MD
# Môi trường giả lập thiết bị biên (OpenWrt) trên máy này

Sinh tự động bởi \`emu/edge_openwrt/setup_env.sh\` lúc $(date '+%Y-%m-%d %H:%M:%S'), repo \`$repo\` (commit \`$commit\`).
File riêng cho máy này, không đưa lên git; chạy lại script thì file được ghi lại.

## 1. Tổng quan

Mô hình ML chạy trên thiết bị biên được ảo hóa: máy ảo OpenWrt (hệ điều hành router) trên QEMU, dùng đúng image
CIC đã dùng để tạo dataset CIC-YNU-IoTMal 2026. Laptop đóng vai thiết bị IoT: \`replay_feeder.py\` phát lại các
cửa sổ đặc trưng từ \`dataset/*.parquet\` qua cổng 9000, thiết bị biên chấm điểm và trả kết quả về.
Máy này đã cài: **${installed:+${installed# }}${installed:-chưa có}**.

Mô hình chạy bằng Python của OpenWrt (ARM: 3.6; MIPS, MIPSEL, x86: 3.11), không dùng C/C++/C#. Python này chỉ
có thư viện chuẩn, không có numpy hay lightgbm, nên mô hình LightGBM phải xuất sang mã Python thuần (ví dụ
\`m2cgen.export_to_python\`). Thiết bị biên chính là ARM; MIPSEL, MIPS, x86 là mở rộng. Đã chạy thử Python trên
ARM và MIPSEL; MIPS và x86 chưa chạy thử.

Môi trường giống lúc tạo dataset ở: image OpenWrt gốc của CIC (kiểm tra SHA-256), lệnh QEMU của CIC, và dữ liệu
đưa vào thiết bị biên lấy trực tiếp từ parquet. Muốn thu thêm dữ liệu theo đúng cách CIC thì xem mục 4.

## 2. Đã cài gì

| Thứ | Ở đâu | Kết quả |
|---|---|---|
| QEMU (giả lập máy) | gói hệ thống | $(ver qemu-img --version) |
| Máy ảo của CIC | \`emu/edge_openwrt/vm/<ARCH>/image/\` | Đã cài:${installed:- chưa có}. Khởi động thử: ${BOOT_RESULT:-không chạy} |
| Python cho máy ảo | \`emu/edge_openwrt/pkgs/<ARCH>/\` (gói của OpenWrt) | ${PY_RESULT:-chưa tải} |
| tshark (chỉ cần cho mục 4) | gói hệ thống | $(ver tshark --version) |
| Docker | gói hệ thống | $(ver docker --version) |
| Quyền mở \`/dev/net/tun\` (chỉ cần cho mục 4) | | $tun_ok |

Nền tảng: $PLATFORM$(is_wsl && echo " (distro WSL: ${WSL_DISTRO_NAME:-không rõ})"), $os.

"ARM OK (8s)" nghĩa là máy ảo khởi động tới dấu nhắc trong 8 giây; "LỖI" thì xem 20 dòng cuối trong
\`emu/edge_openwrt/setup_env.log\`. Cài thêm máy ảo: \`bash emu/edge_openwrt/setup_env.sh --archs MIPSEL\`.

## 3. Chạy mô hình trên thiết bị biên

### 3.1 Chuẩn bị ổ đĩa máy ảo (1 lần)

Máy ảo ghi vào ổ đĩa, nên luôn chạy trên bản sao trong \`emu/edge_openwrt/run/<ARCH>/\`; bản gốc trong \`emu/edge_openwrt/vm/\` để chỉ đọc.

\`\`\`bash
cd $repo
bash emu/edge_openwrt/run_vm.sh ARM prepare-edge      # máy ảo phải tắt. Máy ảo khác: thay ARM bằng MIPSEL, MIPS, x86
\`\`\`

\`prepare-edge\` tạo bản sao mới và thêm vào: gói Python ở \`/root/py/\`, luật firewall mở cổng 22 (SSH) và 9000
(detector), \`/root/edge-ctl.sh\` để chạy/dừng \`detector.py\`, và \`/etc/rc.local\` để mỗi lần bật máy ảo tự đặt
IP, tự cài Python (lần đầu) và tự chạy \`/root/edge/detector.py\` nếu đã có. Chạy lại \`prepare-edge\` là về
trạng thái sạch (mất các file đã chép vào).

### 3.2 Bật, chép code, chạy lại, tắt

\`\`\`bash
bash emu/edge_openwrt/run_vm.sh ARM up                                    # bật chạy nền, chờ sẵn sàng (~45 giây)
bash emu/edge_openwrt/run_vm.sh ARM push edge/detector.py edge/model.py   # chép vào /root/edge/ (vài giây, không cần tắt máy)
bash emu/edge_openwrt/run_vm.sh ARM restart                               # chạy lại detector.py, chờ cổng 9000 mở
bash emu/edge_openwrt/run_vm.sh ARM ssh                                   # vào máy ảo; hoặc: ssh 'lệnh'
bash emu/edge_openwrt/run_vm.sh ARM down                                  # tắt máy ảo
\`\`\`

Vòng thử ý tưởng: sửa code → \`push\` → \`restart\` → chạy feeder trên laptop. Lần \`up\` sau, \`detector.py\` đã
chép vào sẽ tự chạy. Console máy ảo (cả dòng \`detector.py\` in ra) ghi vào \`$RUN_DIR/ARM/console.log\`:
xem trực tiếp bằng \`tail -f $RUN_DIR/ARM/console.log\`.

Mạng có sẵn của QEMU, không cần sudo. Trên laptop chỉ mở \`127.0.0.1:9000\` (detector) và \`127.0.0.1:2222\`
(SSH vào máy ảo, root không mật khẩu), nên mỗi lúc chỉ bật được 1 máy ảo. Muốn console ngay trong terminal
(như CIC) thì dùng \`bash emu/edge_openwrt/run_vm.sh ARM qemu\` thay cho \`up\`, thoát bằng \`poweroff\` hoặc Ctrl+A rồi X.
Xem lệnh QEMU đầy đủ: \`bash emu/edge_openwrt/run_vm.sh ARM qemu --print\`.

Trên laptop, \`replay_feeder.py\` kết nối tới \`127.0.0.1:9000\`. Kết nối này luôn báo thành công vì QEMU nhận
kết nối thay máy ảo, kể cả khi \`detector.py\` chưa chạy (khi đó kết nối bị đóng ngay, không có trả lời). Phải
gửi một khung và nhận được kết quả mới chắc chắn thông; \`restart\` chỉ báo xong khi cổng 9000 đã mở.

### 3.3 Thời gian đo

Mọi số đo (độ trễ, RAM, thời gian nạp mô hình) đi về laptop qua cổng 9000 và ghi ở \`outputs/results/demo/\`,
không cần lấy file ra khỏi máy ảo. QEMU giả lập chip bằng phần mềm, nên thời gian đo trong máy ảo **không phải**
thời gian trên thiết bị thật. Chỉ dùng để so sánh trên cùng laptop, cùng máy ảo, và ghi kèm CPU laptop, phiên
bản QEMU khi báo cáo.

## 4. Thu dữ liệu giống CIC (dùng nếu muốn thu thêm dữ liệu)

Đề tài không bắt buộc phần này. Phần này dựng lại đúng cách CIC đã ghi dataset: chạy một chương trình trong máy
ảo và ghi hành vi bằng \`strace\` (lệnh gọi hệ điều hành), \`sar\` (CPU, RAM, ổ đĩa, mạng mỗi giây) và \`tshark\`
(gói tin mạng), là nguồn của \`strace.parquet\`, \`sar.parquet\`, \`pcap.parquet\`. Để dữ liệu đối chiếu được
với dataset, phải dùng bản sao từ \`prepare\` (nguyên trạng image CIC, không có Python) và mạng tap.

Chỉ chạy chương trình lành tính. Nếu chạy mẫu mã độc thật thì bỏ bước NAT để máy ảo không ra được Internet.

### 4.1 Tạo mạng tap (giống CIC)

Card mạng ảo \`tap0\` trên laptop, laptop làm router cho máy ảo ra Internet (NAT), \`tshark\` ghi gói tin trên
\`tap0\`. Cần sudo, làm 1 lần sau mỗi lần khởi động lại máy (WSL2: sau mỗi \`wsl --shutdown\`):

\`\`\`bash
sudo ip tuntap add dev tap0 mode tap user \$(id -un)   # card mạng ảo tap0, thuộc user này
sudo ip addr add 192.168.40.1/24 dev tap0              # laptop là 192.168.40.1 (gateway của máy ảo)
sudo ip link set tap0 up
sudo sysctl -w net.ipv4.ip_forward=1                   # cho máy ảo ra Internet qua laptop (NAT)
sudo iptables -t nat -A POSTROUTING -s 192.168.40.0/24 ! -o tap0 -j MASQUERADE
sudo iptables -I FORWARD -i tap0 -j ACCEPT
sudo iptables -I FORWARD -o tap0 -m conntrack --ctstate RELATED,ESTABLISHED -j ACCEPT
\`\`\`

Gỡ: \`sudo iptables -t nat -D POSTROUTING -s 192.168.40.0/24 ! -o tap0 -j MASQUERADE\`,
\`sudo iptables -D FORWARD -i tap0 -j ACCEPT\`,
\`sudo iptables -D FORWARD -o tap0 -m conntrack --ctstate RELATED,ESTABLISHED -j ACCEPT\`, \`sudo ip link del tap0\`.

### 4.2 Chép chương trình vào và bật máy ảo

\`\`\`bash
bash emu/edge_openwrt/run_vm.sh ARM prepare                                                    # bản sao nguyên trạng
debugfs -w -R "write prog_arm /prog" $RUN_DIR/ARM/root.ext4                       # chép chương trình vào
debugfs -w -R "set_inode_field /prog mode 0100755" $RUN_DIR/ARM/root.ext4         # cho phép chạy
# Terminal thứ 2, bật trước khi bật máy ảo, ghi gói tin như CIC:
sudo tshark -i tap0 -w $RUN_DIR/ARM/network.pcapng
# Terminal thứ nhất:
bash emu/edge_openwrt/run_vm.sh ARM tap
\`\`\`

\`bash emu/edge_openwrt/run_vm.sh ARM tap --print\` in lệnh QEMU đầy đủ, trùng với lệnh CIC dùng.

### 4.3 Ghi hành vi trong máy ảo

\`\`\`sh
# 1. Thấy "Please press Enter to activate this console." thì bấm Enter, chờ khoảng 30 giây cho mạng lên.
# 2. Đặt IP như CIC (máy ảo khác ARM: thay eth1 bằng br-lan):
ip addr add 192.168.40.2/24 brd + dev eth1
route add default gw 192.168.40.1
echo "nameserver 8.8.8.8" > /etc/resolv.conf
# 3. Ghi hành vi, đúng lệnh CIC:
cd /
sar -o /sar.out 1 >/dev/null 2>&1 &               # ghi CPU/RAM/ổ đĩa/mạng mỗi giây
strace -f -tt -T -y -yy -s 2048 -o /strace.log /prog
kill %1                                           # dừng sar
# 4. Tắt máy ảo:
poweroff
\`\`\`

Lấy kết quả ra sau khi máy ảo tắt:

\`\`\`bash
debugfs -R "dump /strace.log strace.log" $RUN_DIR/ARM/root.ext4
debugfs -R "dump /sar.out sar.out" $RUN_DIR/ARM/root.ext4
\`\`\`

### 4.4 Đọc \`strace.log\` (lệnh gọi hệ điều hành)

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

### 4.5 Đọc \`sar.out\` (tài nguyên mỗi giây)

File nhị phân, đọc **trong máy ảo** (sysstat của máy ảo là 12.7.5, laptop có thể khác phiên bản nên không đọc được):

| Lệnh | Xem gì | Cột chính |
|---|---|---|
| \`sar -f /sar.out\` | CPU | \`%user\` chương trình, \`%system\` nhân hệ điều hành, \`%iowait\` chờ ổ đĩa, \`%idle\` rảnh |
| \`sar -r -f /sar.out\` | RAM | \`kbmemfree\` còn trống, \`kbmemused\`, \`%memused\` đã dùng (KB) |
| \`sar -d -f /sar.out\` | Ổ đĩa | \`tps\` số lần đọc/ghi mỗi giây, \`rkB/s\` \`wkB/s\` tốc độ đọc/ghi, \`aqu-sz\` số yêu cầu đang xếp hàng, \`await\` thời gian chờ (ms) |
| \`sar -n DEV -f /sar.out\` | Mạng | \`rxpck/s\` \`txpck/s\` gói nhận/gửi mỗi giây, \`rxkB/s\` \`txkB/s\` |

Cột \`sar_*\` trong \`dataset/<arch>/sar.parquet\` lấy từ các con số này (ví dụ \`sar_disk_0_.avgqu-sz_mean\` là trung
bình \`aqu-sz\` của ổ đĩa đầu tiên; sysstat bản cũ gọi cột này là \`avgqu-sz\`).

### 4.6 Đọc \`network.pcapng\` (gói tin mạng)

\`\`\`bash
tshark -r $RUN_DIR/ARM/network.pcapng                  # mỗi dòng 1 gói
#   4  0.316  192.168.40.2 → 192.168.40.1  ICMP  98  Echo (ping) request
#   │  │      │               │             │     │   └ mô tả
#   │  │      │               │             │     └ độ dài gói (byte)
#   │  │      │               │             └ giao thức
#   │  │      └ máy gửi → máy nhận
#   │  └ giây tính từ gói đầu tiên
#   └ số thứ tự gói
tshark -r $RUN_DIR/ARM/network.pcapng -q -z io,phs     # tỷ lệ các giao thức
tshark -r $RUN_DIR/ARM/network.pcapng -q -z conv,tcp   # thống kê từng kết nối TCP
\`\`\`

Cột \`pcap_*\` trong \`dataset/<arch>/pcap.parquet\` (cờ TCP, giao thức như Telnet, kích thước gói...) tính từ các gói này.

## 5. Thư mục

| Đường dẫn (trong repo) | Chứa gì |
|---|---|
| \`emu/cic_images/\` | Image gốc của CIC (có trên git, không sửa) |
| \`emu/edge_openwrt/vm/<ARCH>/image/\` | Image đã giải nén, bản gốc chỉ đọc |
| \`emu/edge_openwrt/pkgs/<ARCH>/\` | Gói Python của OpenWrt cho máy ảo và \`install.sh\` |
| \`emu/edge_openwrt/run/<ARCH>/\` | Bản sao ổ đĩa và file gói tin của các lần chạy (xoá thoải mái) |
| \`emu/edge_openwrt/run_vm.sh\` | Tạo bản sao ổ đĩa và bật máy ảo |
| \`emu/edge_openwrt/setup_env.log\` | Log chi tiết lần cài (gửi file này khi báo lỗi) |
| \`emu/edge_openwrt/README.md\` | Ngữ cảnh và việc cần làm; chi tiết kỹ thuật ở \`docs/research_notes/Phát hiện mã độc IoT bằng C/iot_emulation_kiem_chung.md\` |

## 6. Chạy lại, cài lại, khởi động lại

| Việc | Lệnh |
|---|---|
| Chạy lại script cài (bước đã xong được bỏ qua) | \`bash emu/edge_openwrt/setup_env.sh\` |
| Cài thêm máy ảo | \`bash emu/edge_openwrt/setup_env.sh --archs MIPS,x86\` |
| Cài lại image / gói Python từ đầu | \`rm -rf emu/edge_openwrt/vm\` / \`rm -rf emu/edge_openwrt/pkgs\` rồi chạy lại script |
| Xoá dữ liệu các lần chạy | \`rm -rf emu/edge_openwrt/run\` |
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
  step "5/5 Xong"
  write_summary
  cat <<EOF | tee -a "$LOG_FILE"
- Hướng dẫn cho máy này  : $SUMMARY_FILE   (thư mục, lệnh chạy lại, khởi động máy ảo)
- Log cài đặt            : $LOG_FILE
EOF
  if [ "$PLATFORM" = "wsl2" ]; then
    say "- WSL2: repo và image nên ở thư mục Linux (~), không ở /mnt/c."
  fi
}

main() {
  : > "$LOG_FILE"
  say "setup_env.sh $(date '+%Y-%m-%d %H:%M:%S')"
  while [ $# -gt 0 ]; do
    case "$1" in
      --platform)
        case "${2:-}" in
          linux|wsl2) PLATFORM="$2"; say "Nền tảng chọn sẵn: $PLATFORM" ;;
          *) die "--platform chỉ nhận linux hoặc wsl2." ;;
        esac
        shift 2 ;;
      --archs) parse_archs "${2:-}"; shift 2 ;;
      *) die "Tham số không hợp lệ: $1. Dùng: bash emu/edge_openwrt/setup_env.sh [--platform linux|wsl2] [--archs ARM,MIPSEL,MIPS,x86]" ;;
    esac
  done
  [ -n "$PLATFORM" ] || choose_platform
  check_platform
  if [ "$PLATFORM" = "wsl2" ]; then check_wsl2; else check_linux; fi
  ask_options
  check_disk
  check_privileges
  show_plan
  install_apt
  extract_images
  install_python_pkgs
  boot_test
  install_docker
  summary
}

main "$@"
