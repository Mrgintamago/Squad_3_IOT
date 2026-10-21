# shellcheck shell=bash disable=SC2034
# Hàm và hằng số dùng chung cho script trong Ubuntu (setup/, net/). Nạp bằng: . "$SBX_REPO/emu/sandbox/setup/lib.sh"
# Không chạy trực tiếp file này.

SBX_SETUP_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SBX_DIR="$(cd "$SBX_SETUP_DIR/.." && pwd)"          # emu/sandbox
SBX_REPO="$(cd "$SBX_DIR/../.." && pwd)"           # gốc repo
SBX_IMG_DIR="$SBX_REPO/emu/cic_images"

# 4 chip: tên ngắn (netns, lệnh) → tên trong ARCH_CONFIGS của CIC, subnet thứ mấy (192.168.<n>.0/24)
SBX_CHIPS=(arm mips mipsel x86)
declare -A SBX_ARCH=([arm]=ARM [mips]=MIPS [mipsel]=MIPSEL [x86]=x86)
declare -A SBX_NET=([arm]=60 [mips]=61 [mipsel]=62 [x86]=63)
# SHA-256 của image.zip, trùng file CIC (commit 0ce8796)
declare -A SBX_IMG_SHA=(
  [ARM]="1775e3285b3975dd6fe12ab17047fb2270b65a0876037028e3975917d66d7095"
  [MIPS]="0aa4928e2c35dcf986443cfe58bd48525f0a68fde8d2366ebdf7d6eaaa6733a6"
  [MIPSEL]="56de03fbea56754bb692746a4b584afd52dec2731f061d88cfa30bafa4f9674b"
  [x86]="cea13867521ba8dd2ab916c1c9434f7d25a9ac33fac8a687dd15eaddbffa0055"
)
SBX_WORKER_PORT=8011                         # cổng server.py, như README mục 3
SBX_WORKER_BASE_URL="/api/v1/sandbox-worker"

sbx_is_chip() { [ -n "${SBX_ARCH[$1]:-}" ]; }

# Máy (slot): mỗi chip có SLOTS_PER_CHIP máy IoT chạy song song, như CIC nhân bản block sandbox-worker-N
# (docker-compose.yml). Máy 1 mang tên chip (arm), máy k là <chip>-k (arm-2). Mỗi máy: 1 netns, 1 tap0, 1 worker,
# 1 subnet 192.168.<SBX_NET + 4(k-1)>.0/24 (máy 1 giữ nguyên 60–63; k tối đa SBX_MAX_SLOTS → tới 192.168.99).
SBX_MAX_SLOTS=10
sbx_slot_chip() { echo "${1%%-*}"; }
sbx_slot_idx()  { case "$1" in *-*) echo "${1##*-}" ;; *) echo 1 ;; esac; }
sbx_slot_name() { if [ "$2" = 1 ]; then echo "$1"; else echo "$1-$2"; fi; }
sbx_is_slot() {
  local c k; c="$(sbx_slot_chip "$1")"; k="$(sbx_slot_idx "$1")"
  sbx_is_chip "$c" && [[ "$k" =~ ^[1-9][0-9]?$ ]] && [ "$k" -le "$SBX_MAX_SLOTS" ] && [ "$(sbx_slot_name "$c" "$k")" = "$1" ]
}
sbx_slots() {   # sbx_slots [chip...]: các máy đang dùng (theo SLOTS_PER_CHIP) của các chip, mặc định cả 4 chip
  local c k cs=("$@")
  [ ${#cs[@]} -gt 0 ] || cs=("${SBX_CHIPS[@]}")
  for c in "${cs[@]}"; do for ((k = 1; k <= ${SLOTS_PER_CHIP:-1}; k++)); do sbx_slot_name "$c" "$k"; done; done
}
sbx_subnet() { local c k; c="$(sbx_slot_chip "$1")"; k="$(sbx_slot_idx "$1")"; echo $((SBX_NET[$c] + 4 * (k - 1))); }

sbx_ns()      { echo "sbx-$1"; }             # netns của máy: tap0 + br0 + worker
sbx_gns()     { echo "sbxg-$1"; }            # netns gateway .1 (mạng giả INetSim chạy ở đây khi bật)
sbx_hveth()   { echo "sbx-$1-h"; }           # đầu veth phía Ubuntu của bản cũ (gateway .1 trên Ubuntu), chỉ để xoá
sbx_gw()      { echo "192.168.$(sbx_subnet "$1").1"; }
sbx_wip()     { echo "192.168.$(sbx_subnet "$1").2"; }   # IP worker (br0 trong netns)
sbx_vmip()    { echo "192.168.$(sbx_subnet "$1").3"; }   # IP máy IoT = IP worker + 1

# ---------------------------------------------------------------- người dùng và thư mục chạy
# Script có thể chạy bằng user thường (tự xin sudo) hoặc bằng sudo; SBX_USER luôn là user thật.
# Chạy bằng root không qua sudo (systemd, `sudo -i`): lấy user từ /etc/iot-sandbox.conf do `install` ghi.
SBX_ETC_CONF=/etc/iot-sandbox.conf
SBX_USER="${SBX_USER:-${SUDO_USER:-$(id -un)}}"
if [ "$SBX_USER" = "root" ] && [ -z "${SBX_OWNER:-}" ] && [ -r "$SBX_ETC_CONF" ]; then
  SBX_OWNER="$(sed -n 's/^SBX_OWNER=//p' "$SBX_ETC_CONF" | tr -d '"')"
fi
[ "$SBX_USER" = "root" ] && [ -n "${SBX_OWNER:-}" ] && SBX_USER="$SBX_OWNER"
SBX_HOME="$(getent passwd "$SBX_USER" | cut -d: -f6)"
# Thư mục dữ liệu: mặc định ~/sandbox_var. Đổi lúc cài: SBX_VAR=/đường/dẫn bash sandbox_env.sh (ghi vào
# /etc/iot-sandbox.conf để dịch vụ và lệnh sandbox dùng chung).
if [ -z "${SBX_VAR:-}" ] && [ -r "$SBX_ETC_CONF" ] \
   && [ "$(sed -n 's/^SBX_OWNER=//p' "$SBX_ETC_CONF" | tr -d '"')" = "$SBX_USER" ]; then
  SBX_VAR="$(sed -n 's/^SBX_VAR=//p' "$SBX_ETC_CONF" | tr -d '"')"
fi
SBX_VAR="${SBX_VAR:-$SBX_HOME/sandbox_var}"
SBX_CONF="$SBX_VAR/sandbox.conf"
SBX_VENV="$SBX_VAR/venv"
SBX_LOG_DIR="$SBX_VAR/logs"
SBX_LOG="${SBX_LOG:-}"                       # đặt bởi sbx_log_open

# sbx_mkdir <thư mục...>: tạo thư mục (kể cả thư mục cha trong ~/sandbox_var) thuộc user thật, kể cả khi chạy bằng root
sbx_mkdir() {
  local d p
  for d in "$@"; do
    if [ "$(id -u)" -ne 0 ]; then mkdir -p "$d" || return 1; continue; fi
    # chown đúng các thư mục vừa tạo (kể cả thư mục dữ liệu đặt ngoài ~, vd /data/sandbox_var)
    local new=() p="$d"
    while [ ! -d "$p" ]; do new+=("$p"); p="$(dirname "$p")"; done
    mkdir -p "$d" || return 1
    [ ${#new[@]} -eq 0 ] || chown "$SBX_USER:" "${new[@]}"
  done
}

# ---------------------------------------------------------------- in và nhật ký
sbx_log_open() {   # sbx_log_open <tên>: ghi nhật ký vào ~/sandbox_var/logs/<tên>_<ngày>.log
  local name="$1"
  if sbx_mkdir "$SBX_LOG_DIR" 2>/dev/null && [ -w "$SBX_LOG_DIR" ]; then
    SBX_LOG="$SBX_LOG_DIR/${name}_$(date +%Y%m%d).log"
    [ "$(id -u)" -eq 0 ] && touch "$SBX_LOG" && chown "$SBX_USER:" "$SBX_LOG"
  else
    SBX_LOG="/tmp/sandbox_${name}_$(id -u).log"
  fi
  printf '\n######## %s  %s %s\n' "$(date '+%F %T')" "$name" "${SBX_ARGS:-}" >> "$SBX_LOG"
}
_sbx_log() { [ -n "$SBX_LOG" ] && printf '%s %s\n' "$(date '+%T')" "$*" >> "$SBX_LOG"; return 0; }

if [ -t 1 ]; then
  C_OK=$'\e[32m' C_BAD=$'\e[31m' C_WARN=$'\e[33m' C_DIM=$'\e[2m' C_B=$'\e[1m' C_0=$'\e[0m'
else
  C_OK="" C_BAD="" C_WARN="" C_DIM="" C_B="" C_0=""
fi
say()  { printf '%s\n' "$*"; _sbx_log "$*"; }
step() { printf '\n%s==== %s ====%s\n' "$C_B" "$*" "$C_0"; _sbx_log "==== $*"; }
ok()   { printf '  %s[ĐẠT]%s %s\n' "$C_OK" "$C_0" "$*"; _sbx_log "[ĐẠT] $*"; }
bad()  { printf '  %s[HỎNG]%s %s\n' "$C_BAD" "$C_0" "$*"; _sbx_log "[HỎNG] $*"; }
warn() { printf '  %s[LƯU Ý]%s %s\n' "$C_WARN" "$C_0" "$*"; _sbx_log "[LƯU Ý] $*"; }
info() { printf '  %s%s%s\n' "$C_DIM" "$*" "$C_0"; _sbx_log "$*"; }
die()  { printf '\n%s[LỖI]%s %s\n' "$C_BAD" "$C_0" "$*" >&2; _sbx_log "[LỖI] $*"; exit 1; }

# ask_yn "câu hỏi" [y|n] → 0 nếu có. SBX_YES=1 (cờ -y) thì tự trả lời có; không có bàn phím thì lấy mặc định.
ask_yn() {
  local q="$1" def="${2:-n}" hint ans
  [ "$def" = "y" ] && hint="[Y/n]" || hint="[y/N]"
  if [ "${SBX_YES:-0}" = "1" ]; then printf '%s %s y (tự động, cờ -y)\n' "$q" "$hint"; _sbx_log "HỎI: $q → y (-y)"; return 0; fi
  if [ ! -t 0 ]; then printf '%s %s %s (không có bàn phím, lấy mặc định)\n' "$q" "$hint" "$def"; [ "$def" = "y" ]; return; fi
  while true; do
    read -r -p "$q $hint " ans || return 1
    ans="${ans:-$def}"
    case "${ans,,}" in
      y|yes|c|co|có) _sbx_log "HỎI: $q → y"; return 0 ;;
      n|no|k|khong|không) _sbx_log "HỎI: $q → n"; return 1 ;;
      *) echo "Gõ y (có) hoặc n (không)." ;;
    esac
  done
}

# run <lệnh...>: in đúng lệnh trước khi chạy, ghi nhật ký cả lệnh lẫn kết quả.
run() {
  printf '  %s$ %s%s\n' "$C_DIM" "$*" "$C_0"
  _sbx_log "\$ $*"
  local rc=0
  if [ -n "$SBX_LOG" ]; then "$@" >> "$SBX_LOG" 2>&1 || rc=$?; else "$@" || rc=$?; fi
  [ $rc -ne 0 ] && _sbx_log "  → mã thoát $rc"
  return $rc
}
# srun: như run nhưng chạy bằng root (sudo nếu cần)
SUDO=""
[ "$(id -u)" -ne 0 ] && SUDO="sudo"
srun() { run $SUDO "$@"; }

# ---------------------------------------------------------------- cấu hình
# sandbox.conf (trong ~/sandbox_var/, ngoài repo) ghi đè giá trị mặc định ở đây.
sbx_conf_defaults() {
  HOSTONLY_IFACE="${HOSTONLY_IFACE:-}"
  HOSTONLY_IP="${HOSTONLY_IP:-}"          # dạng 192.168.56.10/24
  MAX_PARALLEL="${MAX_PARALLEL:-4}"
  SLOTS_PER_CHIP="${SLOTS_PER_CHIP:-3}"
  if ! [[ "$SLOTS_PER_CHIP" =~ ^[0-9]+$ ]] || [ "$SLOTS_PER_CHIP" -lt 1 ] || [ "$SLOTS_PER_CHIP" -gt "$SBX_MAX_SLOTS" ]; then
    die "SLOTS_PER_CHIP=\"$SLOTS_PER_CHIP\" trong $SBX_CONF phải là số từ 1 tới $SBX_MAX_SLOTS"
  fi
  ANALYSIS_DURATION="${ANALYSIS_DURATION:-30}"
  POST_ANALYSIS_WAIT="${POST_ANALYSIS_WAIT:-30}"
  SAMPLE_RUN_APPROVED="${SAMPLE_RUN_APPROVED:-no}"
  SAMPLE_ZIP_PASSWORD="${SAMPLE_ZIP_PASSWORD:-infected}"
  SAMPLE_INBOX="${SAMPLE_INBOX:-}"
  RT_DIRTY_CENTISECS="${RT_DIRTY_CENTISECS:-}"
  if [ -n "$RT_DIRTY_CENTISECS" ] && ! [[ "$RT_DIRTY_CENTISECS" =~ ^[1-9][0-9]*$ ]]; then
    die "RT_DIRTY_CENTISECS=\"$RT_DIRTY_CENTISECS\" trong $SBX_CONF phải để trống hoặc là số > 0 (vd 100)"
  fi
  RT_SYSLOG="${RT_SYSLOG:-}"
  RT_HEC_URL="${RT_HEC_URL:-}"
  RT_HEC_TOKEN="${RT_HEC_TOKEN:-}"
}
# Máy nhận realtime (Wazuh/Splunk, VM riêng): host trong RT_SYSLOG (host:port[/tcp]) hoặc RT_HEC_URL. Rỗng nếu không có.
sbx_siem_host() {
  local h=""
  if [ -n "${RT_SYSLOG:-}" ]; then h="${RT_SYSLOG%%:*}"
  elif [ -n "${RT_HEC_URL:-}" ]; then h="${RT_HEC_URL#*://}"; h="${h%%[:/]*}"; fi
  echo "$h"
}
sbx_conf_load() {
  # shellcheck disable=SC1090
  [ -r "$SBX_CONF" ] && . "$SBX_CONF"
  sbx_conf_defaults
}
# sbx_conf_set KHÓA GIÁ_TRỊ: sửa hoặc thêm 1 dòng trong sandbox.conf
sbx_conf_set() {
  local k="$1" v="$2"
  [ -f "$SBX_CONF" ] || return 1
  if grep -q "^$k=" "$SBX_CONF"; then
    sed -i "s|^$k=.*|$k=\"$v\"|" "$SBX_CONF"
  else
    printf '%s="%s"\n' "$k" "$v" >> "$SBX_CONF"
  fi
}

# Bảng RAM (đo thật / ước lượng), dùng chung với lab.sh và lab.ps1
sbx_ram_load() {
  # shellcheck disable=SC1091
  . "$SBX_SETUP_DIR/ram_profile.conf"
}
